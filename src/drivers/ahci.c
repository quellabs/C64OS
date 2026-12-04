#include "drivers/ahci.h"
#include "drivers/drives.h"
#include "drivers/pci.h"
#include "drivers/timer.h"
#include "arch/x86_64/paging.h"
#include "lib/lib.h"
#include <stdbool.h>

#define PAGE 4096

/* PCI class of an AHCI controller: mass storage, SATA, AHCI 1.0. */
#define CLASS_STORAGE 0x01
#define SUBCLASS_SATA 0x06
#define PROG_IF_AHCI  0x01

/* Controller (HBA) registers, offsets into BAR 5 (AHCI 1.3.1, section 3.1). */
#define REG_CAP        0x00 /* capabilities */
#define REG_GHC        0x04 /* global control */
#define REG_PI         0x0C /* ports implemented: one bit per port */
#define REG_CAP2       0x24 /* more capabilities */
#define REG_BOHC       0x28 /* firmware/OS handoff */
#define REG_PORTS      0x100
#define PORT_REGS_SIZE 0x80
#define MAX_PORTS      32
#define REGISTERS_SIZE (REG_PORTS + MAX_PORTS * PORT_REGS_SIZE)

#define CAP_SSS  (1U << 27) /* staggered spin-up: ports wait for PxCMD.SUD */
#define CAP_S64A (1U << 31) /* 64-bit addresses */
#define GHC_AE   (1U << 31) /* AHCI mode (rather than legacy IDE) */
#define CAP2_BOH 0x01       /* the firmware/OS handoff is supported */
#define BOHC_BOS 0x01       /* the firmware owns the controller */
#define BOHC_OOS 0x02       /* the OS wants it */
#define BOHC_BB  0x10       /* the firmware is busy cleaning up */

/* Port registers, offsets into the port's block (section 3.3). */
#define PX_CLB  0x00 /* command list address (low, then high at 0x04) */
#define PX_FB   0x08 /* received FIS area address (low, then high at 0x0C) */
#define PX_IS   0x10 /* interrupt status: bits are cleared by writing 1 */
#define PX_IE   0x14 /* interrupt enable */
#define PX_CMD  0x18 /* command and status */
#define PX_TFD  0x20 /* task file: the drive's status and error registers */
#define PX_SIG  0x24 /* signature: what kind of device is attached */
#define PX_SSTS 0x28 /* SATA link status */
#define PX_SERR 0x30 /* SATA errors: bits are cleared by writing 1 */
#define PX_CI   0x38 /* commands issued: one bit per command slot */

#define CMD_ST      0x0001     /* start processing the command list */
#define CMD_SUD     0x0002     /* spin up the device */
#define CMD_FRE     0x0010     /* receive FISes */
#define CMD_FR      0x4000     /* FIS receive is running */
#define CMD_CR      0x8000     /* the command list is running */
#define IS_TFES     (1U << 30) /* task file error: the command failed */
#define TFD_ERR     0x01
#define TFD_DRQ     0x08
#define TFD_BSY     0x80
#define SSTS_DET    0x0F /* device detection bits... */
#define DET_PRESENT 0x03 /* ...device present, link up */
#define SIG_ATA     0x00000101

/* ATA commands (ACS-3) and the Register Host to Device FIS (SATA 3.x, 10.5.5). */
#define ATA_IDENTIFY        0xEC
#define ATA_READ_DMA_EXT    0x25
#define ATA_WRITE_DMA_EXT   0x35
#define ATA_FLUSH_CACHE_EXT 0xEA
#define FIS_H2D             0x27
#define FIS_COMMAND         0x80 /* byte 1: this FIS carries a command */
#define FIS_DWORDS          5
#define HEADER_WRITE        0x40 /* command header W bit: the data goes to the device */
#define DEVICE_LBA          0x40

#define BOUNCE_PAGES    16 /* largest transfer: 64 KiB, in one PRD entry */
#define STOP_TIMEOUT    (TIMER_HZ / 2)
#define SPIN_UP_TIMEOUT TIMER_HZ
#define COMMAND_TIMEOUT (10 * TIMER_HZ) /* a sleeping hard disk takes seconds */

#define MAX_CONTROLLERS 4
#define MAX_DRIVES      16 /* over all controllers */

/* A command header in the command list (section 4.2.2). */
typedef struct {
    uint16_t flags; /* CFL (bits 0-4): command FIS length in dwords; W (bit 6): write */
    uint16_t prdtl; /* number of PRD entries */
    uint32_t prdbc; /* bytes transferred: written by the controller */
    uint64_t ctba;  /* command table address, 128-byte aligned */
    uint32_t reserved[4];
} command_header_t;

/* A physical region descriptor: one piece of the data buffer (section 4.2.3.3). */
typedef struct {
    uint64_t dba; /* data address */
    uint32_t reserved;
    uint32_t dbc; /* byte count minus one (bits 0-21), must be odd: the count is even */
} prd_t;

/* A command table: the command FIS, then the PRD table (section 4.2.3). */
typedef struct {
    uint8_t cfis[64];
    uint8_t acmd[16]; /* ATAPI command: unused */
    uint8_t reserved[48];
    prd_t   prd[1];
} command_table_t;

/* The port's page: command list (1 KiB-aligned), received FISes (256-byte
 * aligned), and the command table of slot 0 (128-byte aligned). */
#define PAGE_LIST  0x000
#define PAGE_FIS   0x400
#define PAGE_TABLE 0x500

typedef struct {
    drive_t                    drive;
    volatile uint8_t          *regs;   /* the port's registers */
    volatile command_header_t *list;   /* command list: only slot 0 is used */
    volatile command_table_t  *table;  /* slot 0's command table */
    uint64_t                   page;   /* physical address of the port's page */
    uint64_t                   bounce; /* physical address of BOUNCE_PAGES pages */
} port_t;

static port_t ports[MAX_DRIVES];
static size_t port_count;

/**
 * Reads a 32-bit register.
 *
 * @param regs    the register block (controller or port)
 * @param offset  register offset
 * @return        the register's value
 */
static uint32_t read32(volatile const uint8_t *regs, uint32_t offset) {
    return *(volatile const uint32_t *)(regs + offset);
}

/**
 * Writes a 32-bit register.
 *
 * @param regs    the register block (controller or port)
 * @param offset  register offset
 * @param value   the value to write
 */
static void write32(volatile uint8_t *regs, uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(regs + offset) = value;
}

/**
 * Waits until the given bits of a register are all clear.
 *
 * @param regs     the register block
 * @param offset   register offset
 * @param mask     the bits to wait for
 * @param timeout  ticks to wait at most
 * @return         false on a timeout
 */
static bool wait_clear(volatile const uint8_t *regs, uint32_t offset, uint32_t mask,
                       uint64_t timeout) {
    uint64_t deadline = timer_ticks() + timeout;
    while (read32(regs, offset) & mask) {
        if (timer_ticks() > deadline) {
            return false;
        }
        __asm__ volatile("pause");
    }
    return true;
}

/**
 * Takes the controller over from the firmware, if it supports the handoff:
 * ask for it, then wait for the firmware to let go and finish what it was
 * doing (section 10.6.3).
 *
 * @param hba  the controller's registers
 */
static void take_ownership(volatile uint8_t *hba) {
    if (!(read32(hba, REG_CAP2) & CAP2_BOH)) {
        return;
    }
    write32(hba, REG_BOHC, read32(hba, REG_BOHC) | BOHC_OOS);
    wait_clear(hba, REG_BOHC, BOHC_BOS, 2 * TIMER_HZ);
    wait_clear(hba, REG_BOHC, BOHC_BB, 2 * TIMER_HZ);
}

/**
 * Stops a port's command list and FIS receive engines, as must be done
 * before their addresses change (section 10.1.2).
 *
 * @param p  the port
 * @return   false if the port did not stop
 */
static bool port_stop(const port_t *p) {
    write32(p->regs, PX_CMD, read32(p->regs, PX_CMD) & ~CMD_ST);
    if (!wait_clear(p->regs, PX_CMD, CMD_CR, STOP_TIMEOUT)) {
        return false;
    }
    write32(p->regs, PX_CMD, read32(p->regs, PX_CMD) & ~CMD_FRE);
    return wait_clear(p->regs, PX_CMD, CMD_FR, STOP_TIMEOUT);
}

/**
 * Clears a port's errors and starts it: FIS receive, then, once the drive
 * is no longer busy, the command list (section 10.3.1).
 *
 * @param p  the port, stopped
 * @return   false if the drive stayed busy
 */
static bool port_start(const port_t *p) {
    write32(p->regs, PX_SERR, 0xFFFFFFFF);
    write32(p->regs, PX_IS, 0xFFFFFFFF);
    write32(p->regs, PX_CMD, read32(p->regs, PX_CMD) | CMD_FRE);
    if (!wait_clear(p->regs, PX_TFD, TFD_BSY | TFD_DRQ, COMMAND_TIMEOUT)) {
        return false;
    }
    write32(p->regs, PX_CMD, read32(p->regs, PX_CMD) | CMD_ST);
    return true;
}

/**
 * Writes a Register Host to Device FIS carrying an ATA command: command in
 * byte 2, LBA in bytes 4-6 and 8-10, sector count in bytes 12-13.
 *
 * @param fis      the command table's command FIS area
 * @param command  the ATA command
 * @param lba      first sector (LBA48)
 * @param count    number of sectors (for the command's count field)
 */
static void build_fis(volatile uint8_t *fis, uint8_t command, uint64_t lba, uint16_t count) {
    for (size_t i = 0; i < 4 * FIS_DWORDS; i++) {
        fis[i] = 0;
    }
    fis[0] = FIS_H2D;
    fis[1] = FIS_COMMAND;
    fis[2] = command;
    fis[7] = DEVICE_LBA;

    for (size_t i = 0; i < 3; i++) {
        fis[4 + i] = (uint8_t)(lba >> (8 * i));
        fis[8 + i] = (uint8_t)(lba >> (24 + 8 * i));
    }
    fis[12] = (uint8_t)count;
    fis[13] = (uint8_t)(count >> 8);
}

/**
 * Fills in slot 0's command table and header for a command whose data, if
 * any, is in the bounce buffer.
 *
 * @param p        the port
 * @param command  the ATA command
 * @param lba      first sector (LBA48)
 * @param count    number of sectors (for the command's count field)
 * @param bytes    bytes to transfer: 0, or even and at most the bounce buffer
 * @param write    true if the data goes to the device
 */
static void build_command(port_t *p, uint8_t command, uint64_t lba, uint16_t count, uint32_t bytes,
                          bool write) {
    build_fis(p->table->cfis, command, lba, count);

    /* One PRD entry covers the bounce buffer, which is contiguous. */
    p->table->prd[0].dba = p->bounce;
    p->table->prd[0].dbc = bytes - 1;

    p->list[0].flags = FIS_DWORDS | (write ? HEADER_WRITE : 0);
    p->list[0].prdtl = bytes ? 1 : 0;
    p->list[0].prdbc = 0;
    p->list[0].ctba  = p->page + PAGE_TABLE;
}

/**
 * Issues slot 0's command and waits for it to finish. After an error the
 * port is restarted, which is how AHCI clears it (section 6.2.2.1).
 *
 * @param p  the port, with the command built
 * @return   false if the command failed or timed out
 */
static bool run_command(port_t *p) {
    write32(p->regs, PX_IS, 0xFFFFFFFF);
    __asm__ volatile("" ::: "memory"); /* the command is written before it is issued */
    write32(p->regs, PX_CI, 1);

    /* Done when the controller clears the slot's bit; a task file error
     * ends it early. */
    uint64_t deadline = timer_ticks() + COMMAND_TIMEOUT;
    bool     failed   = false;
    while (read32(p->regs, PX_CI) & 1) {
        if ((read32(p->regs, PX_IS) & IS_TFES) || timer_ticks() > deadline) {
            failed = true;
            break;
        }
        __asm__ volatile("pause");
    }
    if (!failed && !(read32(p->regs, PX_TFD) & TFD_ERR)) {
        return true;
    }

    port_stop(p);
    port_start(p);
    return false;
}

/**
 * Moves sectors between a SATA drive and the bounce buffer with one READ
 * or WRITE DMA EXT (a drive_chunk_t).
 *
 * @param drive  the port's drive
 * @param lba    first sector
 * @param n      number of sectors: at most the bounce buffer's worth
 * @param write  true to write the bounce buffer, false to read into it
 * @return       false on a device error
 */
static bool chunk(const drive_t *drive, uint64_t lba, uint32_t n, bool write) {
    port_t *p = drive->driver_data;
    build_command(p, write ? ATA_WRITE_DMA_EXT : ATA_READ_DMA_EXT, lba, (uint16_t)n,
                  n * drive->sector_size, write);
    return run_command(p);
}

/**
 * Reads sectors from a SATA drive (the drive_t read function).
 *
 * @param drive   the port's drive
 * @param lba     first sector
 * @param count   number of sectors
 * @param buffer  receives the data
 * @return        false on a device error
 */
static bool port_read(const drive_t *drive, uint64_t lba, uint32_t count, void *buffer) {
    const port_t *p = drive->driver_data;
    return drive_bounce_transfer(drive, lba, count, buffer, NULL, phys_to_virt(p->bounce),
                                 BOUNCE_PAGES * PAGE, chunk);
}

/**
 * Writes sectors to a SATA drive (the drive_t write function).
 *
 * @param drive   the port's drive
 * @param lba     first sector
 * @param count   number of sectors
 * @param buffer  holds the data
 * @return        false on a device error
 */
static bool port_write(const drive_t *drive, uint64_t lba, uint32_t count, const void *buffer) {
    const port_t *p = drive->driver_data;
    return drive_bounce_transfer(drive, lba, count, NULL, buffer, phys_to_virt(p->bounce),
                                 BOUNCE_PAGES * PAGE, chunk);
}

/**
 * Makes a SATA drive store what is in its write cache (the drive_t flush
 * function): FLUSH CACHE EXT (ACS-3, 7.11), which has no data.
 *
 * @param drive  the port's drive
 * @return       false on a device error
 */
static bool port_flush(const drive_t *drive) {
    port_t *p = drive->driver_data;
    build_command(p, ATA_FLUSH_CACHE_EXT, 0, 0, 0, false);
    return run_command(p);
}

/**
 * Copies a text field from IDENTIFY DEVICE data: ATA strings hold two
 * characters per word, the first in the high byte (ACS-3, 3.4.9). Trailing
 * spaces are trimmed.
 *
 * @param out    receives the text, NUL-terminated (2 * words + 1 bytes)
 * @param in     the field
 * @param words  the field's length in words
 */
static void copy_ata_string(char *out, const uint8_t *in, size_t words) {
    size_t len = 2 * words;
    for (size_t i = 0; i < len; i += 2) {
        out[i]     = (char)in[i + 1];
        out[i + 1] = (char)in[i];
    }
    while (len > 0 && (out[len - 1] == ' ' || out[len - 1] == '\0')) {
        len--;
    }
    out[len] = '\0';
}

/**
 * Reads a word of IDENTIFY DEVICE data.
 *
 * @param info   the data
 * @param index  word number
 * @return       the word
 */
static uint16_t identify_word(const uint8_t *info, size_t index) {
    return (uint16_t)(info[2 * index] | info[2 * index + 1] << 8);
}

/**
 * The logical sector size from IDENTIFY DEVICE data: 512 bytes, unless
 * word 106 is valid (bit 14 set, bit 15 clear) and bit 12 says words
 * 117-118 give it, in words.
 *
 * @param info  the data
 * @return      bytes per sector
 */
static uint32_t identify_sector_size(const uint8_t *info) {
    uint16_t w106 = identify_word(info, 106);
    if ((w106 & 0xC000) != 0x4000 || !(w106 & 0x1000)) {
        return 512;
    }
    return 2 * (identify_word(info, 117) | (uint32_t)identify_word(info, 118) << 16);
}

/**
 * Asks the drive who it is and, if it is a usable disk, fills in the
 * port's drive_t from the answer.
 *
 * @param p  the started port
 * @return   false if IDENTIFY failed or the disk cannot be used
 */
static bool identify(port_t *p) {
    build_command(p, ATA_IDENTIFY, 0, 0, 512, false);
    if (!run_command(p)) {
        return false;
    }
    const uint8_t *info = phys_to_virt(p->bounce);

    /* READ DMA EXT needs 48-bit addressing (word 83 bit 10); the size in
     * sectors is then words 100-103. */
    uint64_t sectors;
    memcpy(&sectors, info + 2 * 100, 8);
    uint32_t sector_size = identify_sector_size(info);
    if (!(identify_word(info, 83) & 0x0400) || sectors == 0 || sector_size < 512
        || sector_size > DRIVE_SECTOR_MAX || (sector_size & (sector_size - 1))) {
        return false;
    }

    /* The model name is words 27-46. */
    p->drive.type         = "SATA";
    p->drive.sector_size  = sector_size;
    p->drive.sector_count = sectors;
    p->drive.read         = port_read;
    p->drive.write        = port_write;
    p->drive.flush        = port_flush;
    p->drive.driver_data  = p;
    copy_ata_string(p->drive.model, info + 2 * 27, DRIVE_MODEL_MAX / 2);
    return true;
}

/**
 * Checks that a port has an ATA disk on it with the link up, spinning it
 * up first if the controller staggers spin-up and the firmware left it
 * down.
 *
 * @param regs  the port's registers
 * @param sss   whether the controller staggers spin-up
 * @return      true if there is a disk to talk to
 */
static bool disk_present(volatile uint8_t *regs, bool sss) {
    if (sss && !(read32(regs, PX_CMD) & CMD_SUD)) {
        write32(regs, PX_CMD, read32(regs, PX_CMD) | CMD_SUD);
        uint64_t deadline = timer_ticks() + SPIN_UP_TIMEOUT;
        while ((read32(regs, PX_SSTS) & SSTS_DET) != DET_PRESENT && timer_ticks() <= deadline) {
            __asm__ volatile("pause");
        }
    }
    return (read32(regs, PX_SSTS) & SSTS_DET) == DET_PRESENT && read32(regs, PX_SIG) == SIG_ATA;
}

/**
 * Allocates zeroed pages for the driver.
 *
 * @param alloc  the page allocator
 * @param count  number of contiguous pages
 * @return       physical address of the first page, or 0 if memory ran out
 */
static uint64_t zeroed_pages(ahci_page_alloc_t alloc, uint64_t count) {
    uint64_t pages = alloc(count);
    if (pages) {
        memset(phys_to_virt(pages), 0, count * PAGE);
    }
    return pages;
}

/**
 * Gives a stopped port its memory: the command list, received FIS area and
 * command table in one page, and the bounce buffer.
 *
 * @param p      the port
 * @param s64a   whether the controller takes 64-bit addresses
 * @param alloc  the page allocator
 * @return       false if memory ran out or lies out of the controller's reach
 */
static bool port_memory(port_t *p, bool s64a, ahci_page_alloc_t alloc) {
    p->page   = zeroed_pages(alloc, 1);
    p->bounce = zeroed_pages(alloc, BOUNCE_PAGES);
    if (!p->page || !p->bounce) {
        return false;
    }
    if (!s64a && (p->page >> 32 || (p->bounce + BOUNCE_PAGES * PAGE - 1) >> 32)) {
        return false;
    }

    p->list  = phys_to_virt(p->page + PAGE_LIST);
    p->table = phys_to_virt(p->page + PAGE_TABLE);
    write32(p->regs, PX_CLB, (uint32_t)(p->page + PAGE_LIST));
    write32(p->regs, PX_CLB + 4, (uint32_t)((p->page + PAGE_LIST) >> 32));
    write32(p->regs, PX_FB, (uint32_t)(p->page + PAGE_FIS));
    write32(p->regs, PX_FB + 4, (uint32_t)((p->page + PAGE_FIS) >> 32));
    return true;
}

/**
 * Sets up one port and, if a usable disk is on it, adds it to the drive
 * list.
 *
 * @param hba    the controller's registers
 * @param index  the port number
 * @param cap    the controller's capabilities register
 * @param alloc  the page allocator
 */
static void add_port(volatile uint8_t *hba, uint32_t index, uint32_t cap, ahci_page_alloc_t alloc) {
    port_t *p = &ports[port_count];
    p->regs   = hba + REG_PORTS + index * PORT_REGS_SIZE;
    if (!disk_present(p->regs, cap & CAP_SSS)) {
        return;
    }

    /* The firmware may have left the port running on its own memory. */
    write32(p->regs, PX_IE, 0);
    if (!port_stop(p) || !port_memory(p, cap & CAP_S64A, alloc) || !port_start(p)) {
        return;
    }
    if (identify(p) && drives_add(&p->drive)) {
        port_count++;
    }
}

/**
 * Starts a controller: maps its registers, takes it from the firmware,
 * switches it to AHCI mode and sets up each implemented port.
 *
 * @param d      its PCI device
 * @param alloc  the page allocator
 * @return       false if the controller could not be used
 */
static bool controller_start(const pci_device_t *d, ahci_page_alloc_t alloc) {
    uint64_t bar = pci_bar_address(d, 5); /* ABAR */
    if (!bar) {
        return false;
    }
    pci_enable_device(d);
    volatile uint8_t *hba = paging_map_mmio(bar, REGISTERS_SIZE);
    if (!hba) {
        return false;
    }

    take_ownership(hba);
    write32(hba, REG_GHC, read32(hba, REG_GHC) | GHC_AE);

    uint32_t cap         = read32(hba, REG_CAP);
    uint32_t implemented = read32(hba, REG_PI);
    for (uint32_t i = 0; i < MAX_PORTS && port_count < MAX_DRIVES; i++) {
        if (implemented & (1U << i)) {
            add_port(hba, i, cap, alloc);
        }
    }
    return true;
}

/**
 * Finds and starts every AHCI controller and adds the disks on its ports
 * to the drive list. Needs the timer running (for timeouts).
 *
 * @param alloc  supplies pages for command lists and buffers
 * @return       number of controllers started
 */
int ahci_init(ahci_page_alloc_t alloc) {
    pci_device_t found[MAX_CONTROLLERS];
    size_t       count =
        pci_find_class(CLASS_STORAGE, SUBCLASS_SATA, PROG_IF_AHCI, found, MAX_CONTROLLERS);

    int started = 0;
    for (size_t i = 0; i < count; i++) {
        if (controller_start(&found[i], alloc)) {
            started++;
        }
    }
    return started;
}
