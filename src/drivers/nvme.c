#include "drivers/nvme.h"
#include "drivers/drives.h"
#include "drivers/pci.h"
#include "drivers/timer.h"
#include "arch/x86_64/paging.h"
#include "lib/lib.h"
#include <stdbool.h>

#define PAGE                4096

/* PCI class of an NVMe controller: mass storage, non-volatile memory, NVMe. */
#define CLASS_STORAGE       0x01
#define SUBCLASS_NVM        0x08
#define PROG_IF_NVME        0x02

/* Controller registers (offsets into BAR 0). */
#define REG_CAP             0x00    /* capabilities (64-bit) */
#define REG_CC              0x14    /* configuration */
#define REG_CSTS            0x1C    /* status */
#define REG_AQA             0x24    /* admin queue sizes */
#define REG_ASQ             0x28    /* admin submission queue address (64-bit) */
#define REG_ACQ             0x30    /* admin completion queue address (64-bit) */
#define REG_DOORBELLS       0x1000
#define REGISTERS_SIZE      0x10000 /* mapped: registers plus plenty of doorbells */

#define CC_ENABLE           0x00000001
#define CC_IOSQES_64        0x00060000  /* submission entries are 2^6 bytes */
#define CC_IOCQES_16        0x00400000  /* completion entries are 2^4 bytes */
#define CSTS_READY          0x1
#define CSTS_FATAL          0x2

/* Command opcodes. */
#define ADMIN_CREATE_SQ     0x01
#define ADMIN_CREATE_CQ     0x05
#define ADMIN_IDENTIFY      0x06
#define IO_READ             0x02

/* Identify CNS values (what to identify). */
#define IDENTIFY_NAMESPACE  0x00
#define IDENTIFY_CONTROLLER 0x01
#define IDENTIFY_NS_LIST    0x02

#define QUEUE_ENTRIES       32      /* per queue, if the controller allows that many */
#define BOUNCE_PAGES        2       /* largest transfer: two pages, so PRP1 + PRP2 */
#define COMMAND_TIMEOUT     (2 * TIMER_HZ)

#define MAX_CONTROLLERS     4
#define MAX_NAMESPACES      4       /* per controller */

/* A submission queue entry: one command. */
typedef struct {
    uint32_t cdw0;          /* opcode (bits 0-7), command ID (bits 16-31) */
    uint32_t nsid;          /* namespace */
    uint64_t reserved;
    uint64_t mptr;
    uint64_t prp1, prp2;    /* data: physical addresses of up to two pages */
    uint32_t cdw10, cdw11, cdw12, cdw13, cdw14, cdw15;
} command_t;

/* A completion queue entry: the result of one command. */
typedef struct {
    uint32_t result;
    uint32_t reserved;
    uint16_t sq_head, sq_id;
    uint16_t command_id;
    uint16_t status;        /* bit 0: phase tag; bits 1-15: status (0 = success) */
} completion_t;

typedef struct {
    command_t                   *sq;    /* submission queue (through the window) */
    volatile const completion_t *cq;    /* completion queue: written by the device */
    volatile uint32_t           *sq_doorbell, *cq_doorbell;
    uint16_t                     size, sq_tail, cq_head, next_id;
    uint16_t                     phase; /* phase tag of new completions: 1, then 0, ... */
} queue_t;

typedef struct {
    volatile uint8_t *regs;
    queue_t           admin, io;
    uint64_t          bounce;           /* physical address of BOUNCE_PAGES pages */
    uint64_t          ready_timeout;    /* ticks to wait for enable / disable */
    char              model[DRIVE_MODEL_MAX + 1];
} controller_t;

typedef struct {
    drive_t       drive;
    controller_t *controller;
    uint32_t      nsid;
} namespace_t;

static controller_t controllers[MAX_CONTROLLERS];
static namespace_t  namespaces[MAX_CONTROLLERS * MAX_NAMESPACES];
static size_t       namespace_count;

/**
 * Reads a 32-bit controller register.
 *
 * @param c       the controller
 * @param offset  register offset
 * @return        the register's value
 */
static uint32_t read32(const controller_t *c, uint32_t offset) {
    return *(volatile const uint32_t *)(c->regs + offset);
}

/**
 * Reads a 64-bit controller register.
 *
 * @param c       the controller
 * @param offset  register offset
 * @return        the register's value
 */
static uint64_t read64(const controller_t *c, uint32_t offset) {
    return *(volatile const uint64_t *)(c->regs + offset);
}

/**
 * Writes a 32-bit controller register.
 *
 * @param c       the controller
 * @param offset  register offset
 * @param value   the value to write
 */
static void write32(const controller_t *c, uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(c->regs + offset) = value;
}

/**
 * Writes a 64-bit controller register.
 *
 * @param c       the controller
 * @param offset  register offset
 * @param value   the value to write
 */
static void write64(const controller_t *c, uint32_t offset, uint64_t value) {
    *(volatile uint64_t *)(c->regs + offset) = value;
}

/**
 * Waits until the controller's ready bit has the given value.
 *
 * @param c      the controller
 * @param ready  the value to wait for
 * @return       false on a timeout or a fatal controller error
 */
static bool wait_ready(const controller_t *c, bool ready) {
    uint64_t deadline = timer_ticks() + c->ready_timeout;
    for (;;) {
        uint32_t status = read32(c, REG_CSTS);
        if (status & CSTS_FATAL) {
            return false;
        }
        if (((status & CSTS_READY) != 0) == ready) {
            return true;
        }
        if (timer_ticks() > deadline) {
            return false;
        }
        __asm__ volatile("pause");
    }
}

/**
 * Sets up a queue pair's bookkeeping. The queue memory must be zeroed.
 *
 * @param c       the controller
 * @param q       the queue pair
 * @param id      queue ID: 0 for the admin queues, 1 for the I/O queues
 * @param sq      physical address of the submission queue (one page)
 * @param cq      physical address of the completion queue (one page)
 * @param size    entries per queue
 * @param stride  doorbell stride in bytes
 */
static void queue_setup(const controller_t *c, queue_t *q, uint16_t id, uint64_t sq,
                        uint64_t cq, uint16_t size, uint32_t stride) {
    q->sq          = phys_to_virt(sq);
    q->cq          = phys_to_virt(cq);
    q->sq_doorbell = (volatile uint32_t *)(c->regs + REG_DOORBELLS + (2 * id) * stride);
    q->cq_doorbell = (volatile uint32_t *)(c->regs + REG_DOORBELLS + (2 * id + 1) * stride);
    q->size        = size;
    q->sq_tail     = 0;
    q->cq_head     = 0;
    q->next_id     = 0;
    q->phase       = 1;
}

/**
 * Submits a command and waits for its completion.
 *
 * @param q       the queue pair to use
 * @param cmd     the command; its command ID is filled in here
 * @param result  receives the command-specific result, or NULL
 * @return        false if the command failed or timed out
 */
static bool run_command(queue_t *q, command_t *cmd, uint32_t *result) {
    uint16_t id = q->next_id++;
    cmd->cdw0 = (cmd->cdw0 & 0xFFFF) | (uint32_t)id << 16;
    q->sq[q->sq_tail] = *cmd;
    q->sq_tail = (uint16_t)((q->sq_tail + 1) % q->size);
    __asm__ volatile("" ::: "memory");     /* the entry is written before the doorbell */
    *q->sq_doorbell = q->sq_tail;

    uint64_t deadline = timer_ticks() + COMMAND_TIMEOUT;
    for (;;) {
        volatile const completion_t *e = &q->cq[q->cq_head];
        uint16_t status = e->status;
        if ((status & 1) == q->phase) {
            uint16_t done_id = e->command_id;
            uint32_t value   = e->result;
            q->cq_head = (uint16_t)((q->cq_head + 1) % q->size);
            if (q->cq_head == 0) {
                q->phase ^= 1;
            }
            *q->cq_doorbell = q->cq_head;
            if (done_id == id) {
                if (result) {
                    *result = value;
                }
                return (status >> 1) == 0;
            }
            continue;                       /* a late completion of an older command */
        }
        if (timer_ticks() > deadline) {
            return false;
        }
        __asm__ volatile("pause");
    }
}

/**
 * Runs an Identify command; the 4 KiB result lands in the bounce buffer.
 *
 * @param c     the controller
 * @param cns   what to identify (IDENTIFY_*)
 * @param nsid  the namespace, for IDENTIFY_NAMESPACE (else 0)
 * @return      the result, or NULL if the command failed
 */
static const uint8_t *identify(controller_t *c, uint32_t cns, uint32_t nsid) {
    command_t cmd = { .cdw0 = ADMIN_IDENTIFY, .nsid = nsid, .prp1 = c->bounce, .cdw10 = cns };
    if (!run_command(&c->admin, &cmd, NULL)) {
        return NULL;
    }
    return phys_to_virt(c->bounce);
}

/**
 * Copies a space-padded ASCII field from Identify data, trimming the padding.
 *
 * @param out  receives the text, NUL-terminated (len + 1 bytes)
 * @param in   the field
 * @param len  the field's length
 */
static void copy_trimmed(char *out, const uint8_t *in, size_t len) {
    while (len > 0 && (in[len - 1] == ' ' || in[len - 1] == '\0')) {
        len--;
    }
    memcpy(out, in, len);
    out[len] = '\0';
}

/**
 * Reads sectors from a namespace (the drive_t read function).
 *
 * @param drive   the namespace's drive
 * @param lba     first sector
 * @param count   number of sectors
 * @param buffer  receives the data
 * @return        false on a device error
 */
static bool namespace_read(const drive_t *drive, uint64_t lba, uint32_t count, void *buffer) {
    const namespace_t *ns = drive->driver_data;
    controller_t *c = ns->controller;
    uint32_t per_command = BOUNCE_PAGES * PAGE / drive->sector_size;
    uint8_t *out = buffer;

    while (count > 0) {
        uint32_t n     = count < per_command ? count : per_command;
        uint32_t bytes = n * drive->sector_size;
        command_t cmd = {
            .cdw0  = IO_READ,
            .nsid  = ns->nsid,
            .prp1  = c->bounce,
            .prp2  = bytes > PAGE ? c->bounce + PAGE : 0,
            .cdw10 = (uint32_t)lba,
            .cdw11 = (uint32_t)(lba >> 32),
            .cdw12 = n - 1,                 /* number of sectors, minus one */
        };
        if (!run_command(&c->io, &cmd, NULL)) {
            return false;
        }
        memcpy(out, phys_to_virt(c->bounce), bytes);
        out   += bytes;
        lba   += n;
        count -= n;
    }
    return true;
}

/**
 * Allocates zeroed pages for the driver.
 *
 * @param alloc  the page allocator
 * @param count  number of contiguous pages
 * @return       physical address of the first page, or 0 if memory ran out
 */
static uint64_t zeroed_pages(nvme_page_alloc_t alloc, uint64_t count) {
    uint64_t pages = alloc(count);
    if (pages) {
        memset(phys_to_virt(pages), 0, count * PAGE);
    }
    return pages;
}

/**
 * Resets and starts a controller: admin queues, enable, Identify, and one
 * I/O queue pair.
 *
 * @param c      the controller to fill in
 * @param d      its PCI device
 * @param alloc  the page allocator
 * @return       false if the controller could not be started
 */
static bool controller_start(controller_t *c, const pci_device_t *d, nvme_page_alloc_t alloc) {
    uint64_t bar = pci_bar_address(d, 0);
    if (!bar) {
        return false;
    }
    pci_enable_device(d);
    c->regs = paging_map_mmio(bar, REGISTERS_SIZE);
    if (!c->regs) {
        return false;
    }

    uint64_t cap    = read64(c, REG_CAP);
    uint16_t size   = (uint16_t)((cap & 0xFFFF) + 1 < QUEUE_ENTRIES ? (cap & 0xFFFF) + 1
                                                                    : QUEUE_ENTRIES);
    uint32_t stride = 4U << ((cap >> 32) & 0xF);
    c->ready_timeout = ((cap >> 24) & 0xFF) * TIMER_HZ / 2 + TIMER_HZ;  /* CAP.TO: 500 ms units */
    if ((cap >> 48) & 0xF) {
        return false;                       /* does not support 4 KiB pages */
    }

    /* Stop the controller (the firmware may have used it), then set up the
     * admin queues and start it again. */
    write32(c, REG_CC, read32(c, REG_CC) & ~CC_ENABLE);
    if (!wait_ready(c, false)) {
        return false;
    }
    uint64_t admin_sq = zeroed_pages(alloc, 1), admin_cq = zeroed_pages(alloc, 1);
    uint64_t io_sq    = zeroed_pages(alloc, 1), io_cq    = zeroed_pages(alloc, 1);
    c->bounce = zeroed_pages(alloc, BOUNCE_PAGES);
    if (!admin_sq || !admin_cq || !io_sq || !io_cq || !c->bounce) {
        return false;
    }
    queue_setup(c, &c->admin, 0, admin_sq, admin_cq, size, stride);
    write32(c, REG_AQA, (uint32_t)(size - 1) << 16 | (uint32_t)(size - 1));
    write64(c, REG_ASQ, admin_sq);
    write64(c, REG_ACQ, admin_cq);
    write32(c, REG_CC, CC_ENABLE | CC_IOSQES_64 | CC_IOCQES_16);
    if (!wait_ready(c, true)) {
        return false;
    }

    const uint8_t *info = identify(c, IDENTIFY_CONTROLLER, 0);
    if (!info) {
        return false;
    }
    copy_trimmed(c->model, info + 24, DRIVE_MODEL_MAX);

    /* One I/O queue pair (ID 1): the completion queue first, as the
     * submission queue refers to it. */
    command_t create_cq = { .cdw0 = ADMIN_CREATE_CQ, .prp1 = io_cq,
                            .cdw10 = (uint32_t)(size - 1) << 16 | 1, .cdw11 = 1 };
    command_t create_sq = { .cdw0 = ADMIN_CREATE_SQ, .prp1 = io_sq,
                            .cdw10 = (uint32_t)(size - 1) << 16 | 1, .cdw11 = 1U << 16 | 1 };
    if (!run_command(&c->admin, &create_cq, NULL) || !run_command(&c->admin, &create_sq, NULL)) {
        return false;
    }
    queue_setup(c, &c->io, 1, io_sq, io_cq, size, stride);
    return true;
}

/**
 * Adds a controller's active namespaces to the drive list.
 *
 * @param c  a started controller
 */
static void add_namespaces(controller_t *c) {
    const uint8_t *list = identify(c, IDENTIFY_NS_LIST, 0);
    if (!list) {
        return;
    }
    uint32_t ids[MAX_NAMESPACES];
    size_t   found = 0;
    for (size_t i = 0; i < MAX_NAMESPACES; i++) {
        memcpy(&ids[i], list + 4 * i, 4);
        if (ids[i] == 0) {
            break;
        }
        found++;
    }

    for (size_t i = 0; i < found && namespace_count < MAX_CONTROLLERS * MAX_NAMESPACES; i++) {
        const uint8_t *info = identify(c, IDENTIFY_NAMESPACE, ids[i]);
        if (!info) {
            continue;
        }
        uint64_t sectors;
        uint32_t format;
        memcpy(&sectors, info, 8);                          /* NSZE */
        memcpy(&format, info + 128 + 4 * (info[26] & 0xF), 4);  /* LBAF[FLBAS] */
        uint32_t shift = (format >> 16) & 0xFF;             /* LBADS: log2(sector size) */
        if (sectors == 0 || shift < 9 || shift > 12) {
            continue;                       /* empty, or a sector size we can't bounce */
        }

        namespace_t *ns = &namespaces[namespace_count++];
        ns->controller         = c;
        ns->nsid               = ids[i];
        ns->drive.type         = "NVME";
        ns->drive.sector_size  = 1U << shift;
        ns->drive.sector_count = sectors;
        ns->drive.read         = namespace_read;
        ns->drive.driver_data  = ns;
        memcpy(ns->drive.model, c->model, sizeof ns->drive.model);
        drives_add(&ns->drive);
    }
}

typedef struct {
    size_t       count;
    pci_device_t list[MAX_CONTROLLERS];
} found_t;

/**
 * Remembers each NVMe controller pci_enumerate finds (callback).
 *
 * @param d        a PCI device
 * @param context  the controllers found so far (found_t *)
 */
static void collect_controller(const pci_device_t *d, void *context) {
    found_t *found = context;
    if (d->class_code == CLASS_STORAGE && d->subclass == SUBCLASS_NVM
        && d->prog_if == PROG_IF_NVME && found->count < MAX_CONTROLLERS) {
        found->list[found->count++] = *d;
    }
}

/**
 * Finds and starts every NVMe controller and adds its namespaces to the
 * drive list. Needs the timer running (for timeouts).
 *
 * @param alloc  supplies pages for queues and buffers
 * @return       number of controllers started
 */
int nvme_init(nvme_page_alloc_t alloc) {
    found_t found = { 0 };
    pci_enumerate(collect_controller, &found);

    int started = 0;
    for (size_t i = 0; i < found.count; i++) {
        controller_t *c = &controllers[started];
        if (controller_start(c, &found.list[i], alloc)) {
            add_namespaces(c);
            started++;
        }
    }
    return started;
}
