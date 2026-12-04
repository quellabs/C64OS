#include "drivers/nvme.h"
#include "drivers/drives.h"
#include "drivers/pci.h"
#include "drivers/timer.h"
#include "arch/x86_64/paging.h"
#include "lib/lib.h"
#include <stdbool.h>

#define PAGE 4096

/* PCI class of an NVMe controller: mass storage, non-volatile memory, NVMe. */
#define CLASS_STORAGE 0x01
#define SUBCLASS_NVM  0x08
#define PROG_IF_NVME  0x02

/* Controller registers (offsets into BAR 0). */
#define REG_CAP        0x00 /* capabilities (64-bit) */
#define REG_CC         0x14 /* configuration */
#define REG_CSTS       0x1C /* status */
#define REG_AQA        0x24 /* admin queue sizes */
#define REG_ASQ        0x28 /* admin submission queue address (64-bit) */
#define REG_ACQ        0x30 /* admin completion queue address (64-bit) */
#define REG_DOORBELLS  0x1000
#define REGISTERS_SIZE 0x10000 /* mapped: registers plus plenty of doorbells */

#define CC_ENABLE    0x00000001
#define CC_IOSQES_64 0x00060000 /* submission entries are 2^6 bytes */
#define CC_IOCQES_16 0x00400000 /* completion entries are 2^4 bytes */
#define CSTS_READY   0x1
#define CSTS_FATAL   0x2

/* Command opcodes. */
#define ADMIN_CREATE_SQ 0x01
#define ADMIN_CREATE_CQ 0x05
#define ADMIN_IDENTIFY  0x06
#define IO_FLUSH        0x00
#define IO_WRITE        0x01
#define IO_READ         0x02

/* Identify CNS values (what to identify). */
#define IDENTIFY_NAMESPACE  0x00
#define IDENTIFY_CONTROLLER 0x01
#define IDENTIFY_NS_LIST    0x02

#define QUEUE_ENTRIES   32 /* per queue, if the controller allows that many */
#define BOUNCE_PAGES    2  /* largest transfer: two pages, so PRP1 + PRP2 */
#define COMMAND_TIMEOUT (2 * TIMER_HZ)

#define MAX_CONTROLLERS 4
#define MAX_NAMESPACES  4 /* per controller */

/* A submission queue entry: one command. */
typedef struct {
    uint32_t cdw0; /* opcode (bits 0-7), command ID (bits 16-31) */
    uint32_t nsid; /* namespace */
    uint64_t reserved;
    uint64_t mptr;
    uint64_t prp1, prp2; /* data: physical addresses of up to two pages */
    uint32_t cdw10, cdw11, cdw12, cdw13, cdw14, cdw15;
} command_t;

/* A completion queue entry: the result of one command. */
typedef struct {
    uint32_t result;
    uint32_t reserved;
    uint16_t sq_head, sq_id;
    uint16_t command_id;
    uint16_t status; /* bit 0: phase tag; bits 1-15: status (0 = success) */
} completion_t;

typedef struct {
    command_t                   *sq; /* submission queue (through the window) */
    volatile const completion_t *cq; /* completion queue: written by the device */
    volatile uint32_t           *sq_doorbell, *cq_doorbell;
    uint16_t                     size, sq_tail, cq_head, next_id;
    uint16_t                     phase; /* phase tag of new completions: 1, then 0, ... */
} queue_t;

typedef struct {
    volatile uint8_t *regs;
    queue_t           admin, io;
    uint64_t          bounce;        /* physical address of BOUNCE_PAGES pages */
    uint64_t          ready_timeout; /* ticks to wait for enable / disable */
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
static void queue_setup(const controller_t *c, queue_t *q, uint16_t id, uint64_t sq, uint64_t cq,
                        uint16_t size, uint32_t stride) {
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
 * Puts a command in a submission queue and rings its doorbell.
 *
 * @param q    the queue pair
 * @param cmd  the command; its command ID is filled in here
 * @return     the command ID, to find its completion by
 */
static uint16_t submit(queue_t *q, command_t *cmd) {
    uint16_t id = q->next_id++;
    cmd->cdw0   = (cmd->cdw0 & 0xFFFF) | (uint32_t)id << 16;

    q->sq[q->sq_tail] = *cmd;
    q->sq_tail        = (uint16_t)((q->sq_tail + 1) % q->size);
    __asm__ volatile("" ::: "memory"); /* the entry is written before the doorbell */
    *q->sq_doorbell = q->sq_tail;
    return id;
}

/**
 * Takes the next completion from a completion queue, if the device has
 * written one: its phase tag then matches the one expected. The phase
 * expected flips each time the queue wraps around.
 *
 * @param q      the queue pair
 * @param entry  receives a copy of the completion
 * @return       false if there is no new completion yet
 */
static bool take_completion(queue_t *q, completion_t *entry) {
    volatile const completion_t *e = &q->cq[q->cq_head];
    if ((e->status & 1) != q->phase) {
        return false;
    }

    entry->status     = e->status;
    entry->command_id = e->command_id;
    entry->result     = e->result;

    /* Tell the device the entry may be reused. */
    q->cq_head = (uint16_t)((q->cq_head + 1) % q->size);
    if (q->cq_head == 0) {
        q->phase ^= 1;
    }
    *q->cq_doorbell = q->cq_head;
    return true;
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
    uint16_t id       = submit(q, cmd);
    uint64_t deadline = timer_ticks() + COMMAND_TIMEOUT;

    /* Completions of older commands that timed out may still turn up:
     * skip them until ours comes. */
    while (timer_ticks() <= deadline) {
        completion_t done;
        if (!take_completion(q, &done)) {
            __asm__ volatile("pause");
            continue;
        }
        if (done.command_id == id) {
            if (result) {
                *result = done.result;
            }
            return (done.status >> 1) == 0;
        }
    }
    return false;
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
 * Moves sectors between a namespace and the bounce buffer with one read
 * or write command (a drive_chunk_t).
 *
 * @param drive  the namespace's drive
 * @param lba    first sector
 * @param n      number of sectors: at most the bounce buffer's worth
 * @param write  true to write the bounce buffer, false to read into it
 * @return       false on a device error
 */
static bool chunk(const drive_t *drive, uint64_t lba, uint32_t n, bool write) {
    const namespace_t *ns    = drive->driver_data;
    controller_t      *c     = ns->controller;
    uint32_t           bytes = n * drive->sector_size;
    command_t          cmd   = {
        .cdw0  = write ? IO_WRITE : IO_READ,
        .nsid  = ns->nsid,
        .prp1  = c->bounce,
        .prp2  = bytes > PAGE ? c->bounce + PAGE : 0,
        .cdw10 = (uint32_t)lba,
        .cdw11 = (uint32_t)(lba >> 32),
        .cdw12 = n - 1, /* number of sectors, minus one */
    };
    return run_command(&c->io, &cmd, NULL);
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
    return drive_bounce_transfer(drive, lba, count, buffer, NULL,
                                 phys_to_virt(ns->controller->bounce), BOUNCE_PAGES * PAGE, chunk);
}

/**
 * Writes sectors to a namespace (the drive_t write function).
 *
 * @param drive   the namespace's drive
 * @param lba     first sector
 * @param count   number of sectors
 * @param buffer  holds the data
 * @return        false on a device error
 */
static bool namespace_write(const drive_t *drive, uint64_t lba, uint32_t count,
                            const void *buffer) {
    const namespace_t *ns = drive->driver_data;
    return drive_bounce_transfer(drive, lba, count, NULL, buffer,
                                 phys_to_virt(ns->controller->bounce), BOUNCE_PAGES * PAGE, chunk);
}

/**
 * Makes a namespace store what is in the controller's write cache (the
 * drive_t flush function): the Flush command (NVMe base spec, 7.1).
 *
 * @param drive  the namespace's drive
 * @return       false on a device error
 */
static bool namespace_flush(const drive_t *drive) {
    const namespace_t *ns  = drive->driver_data;
    command_t          cmd = { .cdw0 = IO_FLUSH, .nsid = ns->nsid };
    return run_command(&ns->controller->io, &cmd, NULL);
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
 * Maps a controller's registers and reads what its capabilities register
 * says about queues and timeouts.
 *
 * @param c       the controller to fill in
 * @param d       its PCI device
 * @param size    receives the entries per queue to use
 * @param stride  receives the doorbell stride in bytes
 * @return        false if it cannot be used
 */
static bool map_controller(controller_t *c, const pci_device_t *d, uint16_t *size,
                           uint32_t *stride) {
    uint64_t bar = pci_bar_address(d, 0);
    if (!bar) {
        return false;
    }
    pci_enable_device(d);
    c->regs = paging_map_mmio(bar, REGISTERS_SIZE);
    if (!c->regs) {
        return false;
    }

    /* CAP: MQES (bits 0-15) is the largest queue minus one, DSTRD (32-35)
     * the doorbell stride, TO (24-31) the ready timeout in 500 ms units,
     * MPSMIN (48-51) the smallest page size, which must be 4 KiB. */
    uint64_t cap     = read64(c, REG_CAP);
    uint64_t largest = (cap & 0xFFFF) + 1;
    *size            = (uint16_t)(largest < QUEUE_ENTRIES ? largest : QUEUE_ENTRIES);
    *stride          = 4U << ((cap >> 32) & 0xF);
    c->ready_timeout = ((cap >> 24) & 0xFF) * TIMER_HZ / 2 + TIMER_HZ;
    return ((cap >> 48) & 0xF) == 0;
}

/**
 * Stops a controller (the firmware may have used it), gives it fresh admin
 * queues and starts it again.
 *
 * @param c       the controller
 * @param size    entries per queue
 * @param stride  doorbell stride in bytes
 * @param alloc   the page allocator
 * @return        false if it did not come back ready
 */
static bool reset_controller(controller_t *c, uint16_t size, uint32_t stride,
                             nvme_page_alloc_t alloc) {
    write32(c, REG_CC, read32(c, REG_CC) & ~CC_ENABLE);
    if (!wait_ready(c, false)) {
        return false;
    }

    /* The admin queues' sizes and addresses go in registers. */
    uint64_t sq = zeroed_pages(alloc, 1), cq = zeroed_pages(alloc, 1);
    if (!sq || !cq) {
        return false;
    }
    queue_setup(c, &c->admin, 0, sq, cq, size, stride);
    write32(c, REG_AQA, (uint32_t)(size - 1) << 16 | (uint32_t)(size - 1));
    write64(c, REG_ASQ, sq);
    write64(c, REG_ACQ, cq);

    write32(c, REG_CC, CC_ENABLE | CC_IOSQES_64 | CC_IOCQES_16);
    return wait_ready(c, true);
}

/**
 * Creates the I/O queue pair (ID 1): the completion queue first, as the
 * submission queue refers to it.
 *
 * @param c       a controller with working admin queues
 * @param size    entries per queue
 * @param stride  doorbell stride in bytes
 * @param alloc   the page allocator
 * @return        false if the controller refused
 */
static bool create_io_queues(controller_t *c, uint16_t size, uint32_t stride,
                             nvme_page_alloc_t alloc) {
    uint64_t sq = zeroed_pages(alloc, 1), cq = zeroed_pages(alloc, 1);
    if (!sq || !cq) {
        return false;
    }

    /* CDW10: size minus one, queue ID. CDW11: physically contiguous, and
     * for the submission queue, the completion queue it uses. */
    uint32_t  cdw10     = (uint32_t)(size - 1) << 16 | 1;
    command_t create_cq = { .cdw0 = ADMIN_CREATE_CQ, .prp1 = cq, .cdw10 = cdw10, .cdw11 = 1 };
    command_t create_sq = {
        .cdw0 = ADMIN_CREATE_SQ, .prp1 = sq, .cdw10 = cdw10, .cdw11 = 1U << 16 | 1
    };
    if (!run_command(&c->admin, &create_cq, NULL) || !run_command(&c->admin, &create_sq, NULL)) {
        return false;
    }
    queue_setup(c, &c->io, 1, sq, cq, size, stride);
    return true;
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
    uint16_t size;
    uint32_t stride;
    if (!map_controller(c, d, &size, &stride)) {
        return false;
    }

    /* The bounce buffer takes all transfers, Identify data included. */
    c->bounce = zeroed_pages(alloc, BOUNCE_PAGES);
    if (!c->bounce || !reset_controller(c, size, stride, alloc)) {
        return false;
    }

    /* The model name is at offset 24 of the controller's Identify data. */
    const uint8_t *info = identify(c, IDENTIFY_CONTROLLER, 0);
    if (!info) {
        return false;
    }
    copy_trimmed(c->model, info + 24, DRIVE_MODEL_MAX);
    return create_io_queues(c, size, stride, alloc);
}

/**
 * Lists a controller's active namespaces.
 *
 * @param c    a started controller
 * @param ids  receives the namespace IDs (MAX_NAMESPACES of them at most)
 * @return     how many there are
 */
static size_t list_namespaces(controller_t *c, uint32_t ids[MAX_NAMESPACES]) {
    const uint8_t *list = identify(c, IDENTIFY_NS_LIST, 0);
    if (!list) {
        return 0;
    }

    /* A list of 32-bit IDs, ended by a 0. */
    size_t found = 0;
    for (; found < MAX_NAMESPACES; found++) {
        memcpy(&ids[found], list + 4 * found, 4);
        if (ids[found] == 0) {
            break;
        }
    }
    return found;
}

/**
 * Adds one namespace to the drive list, if its sector size is supported.
 *
 * @param c     a started controller
 * @param nsid  the namespace's ID
 */
static void add_namespace(controller_t *c, uint32_t nsid) {
    const uint8_t *info = identify(c, IDENTIFY_NAMESPACE, nsid);
    if (!info) {
        return;
    }

    /* NSZE is the size in sectors; the format in use, LBAF[FLBAS], gives
     * LBADS: log2 of the sector size. Skip empty namespaces and sector
     * sizes outside 512 bytes to DRIVE_SECTOR_MAX. */
    uint64_t sectors;
    uint32_t format;
    memcpy(&sectors, info, 8);
    memcpy(&format, info + 128 + 4 * (info[26] & 0xF), 4);
    uint32_t shift = (format >> 16) & 0xFF;
    if (sectors == 0 || shift < 9 || shift > 12) {
        return;
    }

    namespace_t *ns        = &namespaces[namespace_count++];
    ns->controller         = c;
    ns->nsid               = nsid;
    ns->drive.type         = "NVME";
    ns->drive.sector_size  = 1U << shift;
    ns->drive.sector_count = sectors;
    ns->drive.read         = namespace_read;
    ns->drive.write        = namespace_write;
    ns->drive.flush        = namespace_flush;
    ns->drive.driver_data  = ns;
    memcpy(ns->drive.model, c->model, sizeof ns->drive.model);
    drives_add(&ns->drive);
}

/**
 * Adds a controller's active namespaces to the drive list.
 *
 * @param c  a started controller
 */
static void add_namespaces(controller_t *c) {
    uint32_t ids[MAX_NAMESPACES];
    size_t   found = list_namespaces(c, ids);
    for (size_t i = 0; i < found && namespace_count < MAX_CONTROLLERS * MAX_NAMESPACES; i++) {
        add_namespace(c, ids[i]);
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
    pci_device_t found[MAX_CONTROLLERS];
    size_t       count =
        pci_find_class(CLASS_STORAGE, SUBCLASS_NVM, PROG_IF_NVME, found, MAX_CONTROLLERS);

    int started = 0;
    for (size_t i = 0; i < count; i++) {
        controller_t *c = &controllers[started];
        if (controller_start(c, &found[i], alloc)) {
            add_namespaces(c);
            started++;
        }
    }
    return started;
}
