/*
 * xHCI extension (XHCI.KXT): USB host controllers of the eXtensible Host
 * Controller Interface (the USB 3 controller of every modern PC; it runs
 * USB 1 and 2 devices too).
 *
 * Takes each controller it is offered over from the firmware, resets it,
 * and finds the devices on its root ports: resets each port that has one,
 * gives the device a slot and an address, and adds it to the KERNAL's
 * devices (api->usb_add), which offers it to the class extensions. Their
 * requests come back here (begin_io): control and bulk transfers, opening
 * endpoints, and the hub extension's CMD_USB_ATTACH for the devices behind a
 * hub, which are set up with their route and, if they need one, a hub's
 * TT. Everything is polled, without interrupts: during setup one command
 * or transfer at a time, afterwards on every timer tick, which replies to
 * the request waiting on an interrupt endpoint (a keyboard's) with each
 * report that comes in.
 */
#include "shared/kxt.h"
#include "arch/x86_64/cpu.h"
#include "lib/lib.h"

#define PAGE           4096
#define REGISTERS_SIZE 0x10000 /* mapped: all register blocks of the controllers seen */

/* PCI class of an xHCI controller: serial bus, USB, xHCI. */
#define CLASS_SERIAL_BUS 0x0C
#define SUBCLASS_USB     0x03
#define PROG_IF_XHCI     0x30

/* Capability registers (xHCI spec 5.3). */
#define CAP_LENGTH 0x00 /* byte: where the operational registers start */
#define CAP_HCS1   0x04 /* slots (bits 0-7), ports (24-31) */
#define CAP_HCS2   0x08 /* scratchpad buffers (bits 21-25 high, 27-31 low) */
#define CAP_HCC1   0x10 /* 64-bit addressing (bit 0), 64-byte contexts (bit 2), xECP (16-31) */
#define CAP_DBOFF  0x14
#define CAP_RTSOFF 0x18

/* Operational registers (5.4). */
#define OP_USBCMD   0x00
#define OP_USBSTS   0x04
#define OP_PAGESIZE 0x08
#define OP_CRCR     0x18
#define OP_DCBAAP   0x30
#define OP_CONFIG   0x38
#define OP_PORTSC   0x400 /* port n at OP_PORTSC + 0x10 * (n - 1) */

#define CMD_RUN       0x1
#define CMD_RESET     0x2
#define STS_HALTED    0x1
#define STS_NOT_READY 0x800

/* PORTSC bits (5.4.8). The change bits (17-23) are cleared by writing 1, and
 * so is the enabled bit (1): writes keep only the power bit from a read. */
#define PORT_CONNECTED    0x1
#define PORT_ENABLED      0x2
#define PORT_RESET        0x10
#define PORT_POWER        0x200
#define PORT_CHANGES      0xFE0000
#define PORT_RESET_CHANGE 0x200000
#define PORT_SPEED(v)     (((v) >> 10) & 0xF)

/* Interrupter 0 in the runtime registers (5.5.2). */
#define RT_ERSTSZ 0x28
#define RT_ERSTBA 0x30
#define RT_ERDP   0x38
#define ERDP_BUSY 0x8 /* event handler busy: written as 1 to clear it */

/* The USB legacy support capability, for taking over from the firmware (7.1). */
#define XCAP_LEGACY       1
#define LEGACY_BIOS_OWNED 0x00010000
#define LEGACY_OS_OWNED   0x01000000

/* TRB types (6.4.6) and control bits. */
#define TRB_NORMAL           1
#define TRB_SETUP            2
#define TRB_DATA             3
#define TRB_STATUS           4
#define TRB_LINK             6
#define TRB_ENABLE_SLOT      9
#define TRB_ADDRESS_DEVICE   11
#define TRB_CONFIGURE_EP     12
#define TRB_EVALUATE_CONTEXT 13
#define TRB_RESET_ENDPOINT   14
#define TRB_STOP_ENDPOINT    15
#define TRB_SET_DEQUEUE      16
#define TRB_TRANSFER_EVENT   32
#define TRB_COMMAND_EVENT    33
#define TRB_TYPE(t)          ((uint32_t)(t) << 10)
#define TRB_GET_TYPE(c)      (((c) >> 10) & 0x3F)
#define TRB_CYCLE            0x1
#define TRB_TOGGLE           0x2     /* link TRB: flip the cycle bit when following it */
#define TRB_CHAIN            0x10    /* the next TRB belongs to the same transfer */
#define TRB_ISP              0x4     /* an event on a short packet too */
#define TRB_IOC              0x20    /* an event when this TRB completes */
#define TRB_IDT              0x40    /* the data is in the TRB itself (setup packets) */
#define TRB_DIR_IN           0x10000 /* data and status stages: device to host */
#define TRB_SETUP_IN         0x30000 /* setup stage: an IN data stage follows */
#define TRB_SLOT(s)          ((uint32_t)(s) << 24)
#define TRB_GET_SLOT(c)      ((c) >> 24)
#define TRB_GET_ENDPOINT(c)  (((c) >> 16) & 0x1F)

#define CC_SUCCESS      1
#define CC_STALL        6
#define CC_SHORT_PACKET 13

#define RING_TRBS       (PAGE / 16) /* one page per ring */
#define MAX_CONTROLLERS 4
#define MAX_DEVICES     32
#define MAX_SLOTS       32
#define EP_CONTROL      1                  /* the control endpoint's device context index */
#define EP_INTERRUPT_IN 7                  /* endpoint type in an endpoint context (table 6-9) */
#define INTR_TRBS       8                  /* transfers kept queued on an interrupt endpoint */
#define INTR_SIZE_MAX   (PAGE / INTR_TRBS) /* bytes per interrupt transfer */
#define TIMEOUT         KXT_TICKS_HZ       /* 1 s for anything the controller does */
#define BULK_TIMEOUT    (5 * KXT_TICKS_HZ) /* for a bulk transfer: a stick may be slow */
#define BULK_PAGES      (USB_BULK_MAX / PAGE)
#define EP_BULK_OUT     2 /* endpoint types in an endpoint context (table 6-9) */
#define EP_BULK_IN      6
#define SETTLE          (KXT_TICKS_HZ / 4) /* after starting, for ports to see their devices */
#define RESET_RECOVERY \
    (KXT_TICKS_HZ / 30 + 1) /* after a port reset: 10 ms at least (USB 2.0, 7.1.7.5) */

/* A transfer request block: what rings hold (4.11). */
typedef struct {
    uint64_t param;
    uint32_t status;
    uint32_t control;
} trb_t;

/* A ring of TRBs in one page: a producer ring ends in a link TRB back to
 * its start. The cycle bit marks which TRBs are new (4.9). */
typedef struct {
    volatile trb_t *trbs;
    uint64_t        phys;
    uint32_t        index; /* the next TRB to write, or to read */
    uint32_t        cycle; /* the cycle bit of new TRBs */
} ring_t;

typedef struct usbdev usbdev_t;

typedef struct {
    volatile uint8_t  *cap, *op, *rt;
    volatile uint32_t *doorbells;
    uint32_t           ports, slots, context_size;
    uint64_t          *dcbaa; /* device context base addresses, by slot */
    ring_t             commands, events;
    uint64_t           buffer;                 /* one page for control transfer data */
    device_t          *device;                 /* its PCI device */
    uint8_t            number;                 /* from 1 */
    usbdev_t          *by_slot[MAX_SLOTS + 1]; /* the devices, for their events */
    volatile uint32_t  busy; /* commands or control transfers running: polling waits */
} controller_t;

/* An open interrupt IN endpoint: INTR_TRBS transfers stay queued on its
 * ring, each into its own slice of one buffer page; each one that
 * completes answers the request waiting for it, if any, and is queued
 * again. */
typedef struct {
    uint32_t      dci; /* its device context index; 0: none open */
    ring_t        ring;
    uint64_t      buffer;
    uint32_t      size;    /* bytes per transfer */
    io_request_t *waiting; /* a CMD_USB_INTERRUPT_IN waiting for a report */
} interrupt_t;

/* An open bulk endpoint: its context index and its ring. */
typedef struct {
    uint32_t dci; /* 0: none open */
    ring_t   ring;
} bulk_t;

/* A device: where it is plugged in, its slot, its contexts, its control
 * endpoint's ring, and the interrupt endpoint a class extension opened, if
 * any. A full- or low-speed device behind a high-speed hub is reached
 * through that hub's transaction translator (TT), which the controller
 * must be told about (4.5.2). */
struct usbdev {
    controller_t *c;
    uint32_t      root_port; /* from 1 */
    uint32_t      route;     /* hub ports on the way, 4 bits each (8.9) */
    uint32_t      tier;      /* hubs on the way */
    uint32_t      speed;     /* USB_SPEED_* */
    uint32_t      tt_slot;   /* the high-speed hub whose TT it goes through; 0: none */
    uint32_t      tt_port;   /* the port of that hub it is behind */
    uint32_t      slot;
    uint8_t      *input; /* input context */
    uint64_t      input_phys;
    ring_t        ep0;
    interrupt_t   intr;
    bulk_t        bulk_in, bulk_out;
    uint64_t      bulk_buffer; /* BULK_PAGES contiguous pages, once bulk endpoints are open */
};

static const kxt_api_t *api;
static controller_t     controllers[MAX_CONTROLLERS];
static int              controller_count;
static usbdev_t         devices[MAX_DEVICES];
static size_t           device_count;

static void handle_event(controller_t *c, const trb_t *e);

/**
 * Reads a 32-bit register.
 *
 * @param base    the register block
 * @param offset  the register's offset in it
 * @return        its value
 */
static uint32_t rd(volatile uint8_t *base, uint32_t offset) {
    return *(volatile uint32_t *)(base + offset);
}

/**
 * Writes a 32-bit register.
 *
 * @param base    the register block
 * @param offset  the register's offset in it
 * @param value   what to write
 */
static void wr(volatile uint8_t *base, uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(base + offset) = value;
}

/**
 * Writes a 64-bit register as two 32-bit halves, low half first, which
 * every controller accepts (5.1).
 *
 * @param base    the register block
 * @param offset  the register's offset in it
 * @param value   what to write
 */
static void wr64(volatile uint8_t *base, uint32_t offset, uint64_t value) {
    wr(base, offset, (uint32_t)value);
    wr(base, offset + 4, (uint32_t)(value >> 32));
}

/**
 * Waits until bits of a register have a value.
 *
 * @param base    the register block
 * @param offset  the register's offset in it
 * @param mask    the bits to look at
 * @param value   the value they must have
 * @param ticks   how long to wait at most
 * @return        false on a timeout
 */
static bool wait_bits(volatile uint8_t *base, uint32_t offset, uint32_t mask, uint32_t value,
                      uint64_t ticks) {
    uint64_t deadline = api->ticks() + ticks;
    while ((rd(base, offset) & mask) != value) {
        if (api->ticks() > deadline) {
            return false;
        }
        __asm__ volatile("pause");
    }
    return true;
}

/**
 * Waits a number of timer ticks.
 *
 * @param ticks  how many
 */
static void delay(uint64_t ticks) {
    uint64_t end = api->ticks() + ticks;
    while (api->ticks() < end) {
        __asm__ volatile("pause");
    }
}

/**
 * Sets up a ring in a fresh page. A producer ring (commands, transfers)
 * gets a link TRB at the end, back to the start, that flips the cycle bit.
 *
 * @param r       the ring
 * @param linked  true for a producer ring
 * @return        false if memory ran out
 */
static bool ring_init(ring_t *r, bool linked) {
    r->phys = api->page_alloc(1);
    if (!r->phys) {
        return false;
    }
    r->trbs  = api->phys_to_virt(r->phys);
    r->index = 0;
    r->cycle = 1;
    if (linked) {
        r->trbs[RING_TRBS - 1].param   = r->phys;
        r->trbs[RING_TRBS - 1].control = TRB_TYPE(TRB_LINK) | TRB_TOGGLE;
    }
    return true;
}

/**
 * Puts a TRB on a producer ring, handing it to the controller by writing
 * its cycle bit last. At the link TRB the ring goes round.
 *
 * @param r        the ring
 * @param param    the TRB's parameter
 * @param status   its status field
 * @param control  its control field, without the cycle bit
 * @return         the TRB's physical address, as events refer to it
 */
static uint64_t ring_push(ring_t *r, uint64_t param, uint32_t status, uint32_t control) {
    volatile trb_t *t    = &r->trbs[r->index];
    uint64_t        phys = r->phys + r->index * sizeof(trb_t);

    t->param  = param;
    t->status = status;
    __asm__ volatile("" ::: "memory");
    t->control = control | r->cycle;

    /* Hand over the link TRB too, and go on at the start with the other cycle. */
    if (++r->index == RING_TRBS - 1) {
        r->trbs[r->index].control =
            TRB_TYPE(TRB_LINK) | TRB_TOGGLE | (control & TRB_CHAIN) | r->cycle;
        r->index = 0;
        r->cycle ^= 1;
    }
    return phys;
}

/**
 * Takes the next event from the event ring, if there is one, and tells the
 * controller how far the ring has been read.
 *
 * @param c    the controller
 * @param out  receives the event
 * @return     false if there is no new event
 */
static bool next_event(controller_t *c, trb_t *out) {
    ring_t               *r = &c->events;
    const volatile trb_t *t = &r->trbs[r->index];
    if ((t->control & TRB_CYCLE) != r->cycle) {
        return false;
    }
    out->param   = t->param;
    out->status  = t->status;
    out->control = t->control;

    /* The event ring has no link TRB: it wraps by itself (4.9.4). */
    if (++r->index == RING_TRBS) {
        r->index = 0;
        r->cycle ^= 1;
    }
    wr64(c->rt, RT_ERDP, (r->phys + r->index * sizeof(trb_t)) | ERDP_BUSY);
    return true;
}

/**
 * Waits for an event of one type about one TRB, passing over the others
 * (port status changes, for example).
 *
 * @param c     the controller
 * @param type  TRB_COMMAND_EVENT or TRB_TRANSFER_EVENT
 * @param trb   the physical address of the TRB the event must be about
 * @param out   receives the event
 * @return      false on a timeout
 */
static bool wait_event(controller_t *c, uint32_t type, uint64_t trb, trb_t *out) {
    uint64_t deadline = api->ticks() + TIMEOUT;
    while (api->ticks() <= deadline) {
        if (!next_event(c, out)) {
            __asm__ volatile("pause");
        } else if (TRB_GET_TYPE(out->control) == type && out->param == trb) {
            return true;
        } else {
            handle_event(c, out);
        }
    }
    return false;
}

/**
 * Runs a command on the command ring and waits for it to complete.
 *
 * @param c        the controller
 * @param param    the command TRB's parameter
 * @param control  its control field: type and slot
 * @param slot     receives the slot the completion names (may be NULL)
 * @return         false if it failed or timed out
 */
static bool run_command(controller_t *c, uint64_t param, uint32_t control, uint32_t *slot) {
    uint64_t trb    = ring_push(&c->commands, param, 0, control);
    c->doorbells[0] = 0; /* doorbell 0, target 0: the command ring */

    trb_t event;
    if (!wait_event(c, TRB_COMMAND_EVENT, trb, &event) || event.status >> 24 != CC_SUCCESS) {
        return false;
    }
    if (slot) {
        *slot = event.control >> 24;
    }
    return true;
}

/**
 * Waits for the transfer event that ends a transfer on a device: the one
 * about its last TRB, or the first one reporting a failure.
 *
 * @param c     the controller
 * @param slot  the device's slot
 * @param last  physical address of the transfer's last TRB (the one with IOC)
 * @return      false if a stage failed or it timed out
 */
static bool wait_transfer(controller_t *c, uint32_t slot, uint64_t last) {
    uint64_t deadline = api->ticks() + TIMEOUT;
    trb_t    event;

    while (api->ticks() <= deadline) {
        if (!next_event(c, &event)) {
            __asm__ volatile("pause");
            continue;
        }

        /* Events about anything else (a keyboard's reports) go on to their handler. */
        if (TRB_GET_TYPE(event.control) != TRB_TRANSFER_EVENT || TRB_GET_SLOT(event.control) != slot
            || TRB_GET_ENDPOINT(event.control) != EP_CONTROL) {
            handle_event(c, &event);
            continue;
        }

        /* A short data stage is fine; anything else but success is not. */
        uint32_t code = event.status >> 24;
        if (code != CC_SUCCESS && code != CC_SHORT_PACKET) {
            return false;
        }
        if (event.param == last) {
            return true;
        }
    }
    return false;
}

/**
 * Brings an endpoint back after a failed transfer. An error such as a
 * STALL (a request the device does not support) halts the endpoint until
 * it is reset (4.6.8); one that timed out is still running and is stopped
 * (4.6.9). Either way its ring then goes on after the failed transfer
 * (4.6.10).
 *
 * @param d       the device
 * @param r       the endpoint's ring
 * @param dci     its device context index
 * @param halted  true after an error, false after a timeout
 */
static void recover_ring(usbdev_t *d, const ring_t *r, uint32_t dci, bool halted) {
    uint32_t target  = TRB_SLOT(d->slot) | dci << 16;
    uint64_t dequeue = r->phys + r->index * sizeof(trb_t);

    run_command(d->c, 0, TRB_TYPE(halted ? TRB_RESET_ENDPOINT : TRB_STOP_ENDPOINT) | target, NULL);
    run_command(d->c, dequeue | r->cycle, TRB_TYPE(TRB_SET_DEQUEUE) | target, NULL);
}

/**
 * Runs a control transfer that reads (or moves no data) on a device's
 * control endpoint, as control_in describes.
 *
 * @param d      the device
 * @param setup  the SETUP packet; length at most one page
 * @param data   receives what came in
 * @return       false if a stage failed or it timed out
 */
static bool control_transfer(usbdev_t *d, const usb_setup_t *setup, void *data) {
    controller_t *c      = d->c;
    uint16_t      length = setup->length;
    uint64_t      packet;
    if (length > PAGE) {
        return false;
    }

    /* The setup packet goes in the TRB itself; the data to the buffer page. */
    memcpy(&packet, setup, sizeof packet);
    ring_push(&d->ep0, packet, 8, TRB_TYPE(TRB_SETUP) | TRB_IDT | (length ? TRB_SETUP_IN : 0));
    if (length) {
        ring_push(&d->ep0, c->buffer, length, TRB_TYPE(TRB_DATA) | TRB_DIR_IN);
    }
    uint32_t status_dir   = length ? 0 : TRB_DIR_IN; /* the other way than the data */
    uint64_t last         = ring_push(&d->ep0, 0, 0, TRB_TYPE(TRB_STATUS) | TRB_IOC | status_dir);
    c->doorbells[d->slot] = 1; /* target 1: the control endpoint */

    if (!wait_transfer(c, d->slot, last)) {
        recover_ring(d, &d->ep0, EP_CONTROL, true);
        return false;
    }
    if (length) {
        memcpy(data, api->phys_to_virt(c->buffer), length);
    }
    return true;
}

/**
 * A control transfer that reads (or moves no data) on a device's control
 * endpoint: setup, data and status stages; a short data stage is fine.
 * (CMD_USB_CONTROL.)
 *
 * @param d      the device
 * @param setup  the SETUP packet; length at most one page
 * @param data   receives what came in
 * @return       false if a stage failed or it timed out
 */
static bool control_in(usbdev_t *d, const usb_setup_t *setup, void *data) {
    d->c->busy++;
    bool ok = control_transfer(d, setup, data);
    d->c->busy--;
    return ok;
}

/**
 * Takes the controller over from the firmware, which may be using it (for a
 * USB keyboard at boot): sets the OS-owned semaphore in the USB legacy
 * support capability, waits for the firmware to let go, and turns off the
 * SMIs it used (4.22.1, 7.1).
 *
 * @param c  the controller
 */
static void take_from_firmware(controller_t *c) {
    uint32_t offset = (rd(c->cap, CAP_HCC1) >> 16) * 4;

    /* The extended capabilities are a list, each giving the distance to the next. */
    while (offset) {
        uint32_t cap = rd(c->cap, offset);
        if ((cap & 0xFF) == XCAP_LEGACY) {
            c->cap[offset + 3] = 1; /* the OS-owned semaphore is a byte of its own */
            wait_bits(c->cap, offset, LEGACY_BIOS_OWNED, 0, TIMEOUT);

            /* USBLEGCTLSTS: SMI enables off (bits 0, 4, 13-15), events cleared (29-31). */
            wr(c->cap, offset + 4, (rd(c->cap, offset + 4) & 0x1FFF1FEE) | 0xE0000000);
            return;
        }
        uint32_t next = (cap >> 8) & 0xFF;
        offset        = next ? offset + next * 4 : 0;
    }
}

/**
 * Maps a controller's registers and reads where its register blocks are
 * and what it has.
 *
 * @param c  the controller to fill in; its device set
 * @return   false if it cannot be used: no registers, or no 64-bit
 *           addressing (RAM may be anywhere), or no 4 KiB pages
 */
static bool map_controller(controller_t *c) {
    uint64_t bar = api->pci_bar(c->device, 0);
    if (!bar) {
        return false;
    }
    api->pci_enable(c->device);
    c->cap = api->map_registers(bar, REGISTERS_SIZE);
    if (!c->cap) {
        return false;
    }

    /* The other register blocks are at offsets the capability registers give. */
    uint32_t hcs1 = rd(c->cap, CAP_HCS1), hcc1 = rd(c->cap, CAP_HCC1);
    c->op           = c->cap + (rd(c->cap, CAP_LENGTH) & 0xFF);
    c->rt           = c->cap + (rd(c->cap, CAP_RTSOFF) & ~0x1Fu);
    c->doorbells    = (volatile uint32_t *)(c->cap + (rd(c->cap, CAP_DBOFF) & ~0x3u));
    c->ports        = hcs1 >> 24;
    c->slots        = (hcs1 & 0xFF) < MAX_SLOTS ? hcs1 & 0xFF : MAX_SLOTS;
    c->context_size = hcc1 & 0x4 ? 64 : 32;
    return (hcc1 & 0x1) && (rd(c->op, OP_PAGESIZE) & 0x1);
}

/**
 * Stops and resets a controller, so it starts from a known state whatever
 * the firmware did with it (4.2).
 *
 * @param c  the controller
 * @return   false if it did not stop, reset or become ready in time
 */
static bool reset_controller(controller_t *c) {
    wr(c->op, OP_USBCMD, rd(c->op, OP_USBCMD) & ~CMD_RUN);
    if (!wait_bits(c->op, OP_USBSTS, STS_HALTED, STS_HALTED, TIMEOUT)) {
        return false;
    }

    /* Some controllers need a moment after the reset before reading registers. */
    wr(c->op, OP_USBCMD, CMD_RESET);
    delay(1);
    return wait_bits(c->op, OP_USBCMD, CMD_RESET, 0, TIMEOUT)
           && wait_bits(c->op, OP_USBSTS, STS_NOT_READY, 0, TIMEOUT);
}

/**
 * Gives the controller the scratchpad pages it asks for, if any: memory of
 * its own, listed in an array that device context slot 0 points to (4.20).
 *
 * @param c  the controller
 * @return   false if memory ran out
 */
static bool setup_scratchpads(controller_t *c) {
    uint32_t hcs2  = rd(c->cap, CAP_HCS2);
    uint32_t count = ((hcs2 >> 21) & 0x1F) << 5 | hcs2 >> 27;
    if (count == 0) {
        return true;
    }

    uint64_t array = api->page_alloc((count * 8 + PAGE - 1) / PAGE);
    uint64_t pages = api->page_alloc(count);
    if (!array || !pages) {
        return false;
    }
    uint64_t *entries = api->phys_to_virt(array);
    for (uint32_t i = 0; i < count; i++) {
        entries[i] = pages + (uint64_t)i * PAGE;
    }
    c->dcbaa[0] = array;
    return true;
}

/**
 * Gives interrupter 0 its event ring: one segment, described in an event
 * ring segment table (6.5). Events are polled, so interrupts stay off.
 *
 * @param c  the controller, with its event ring set up
 * @return   false if memory ran out
 */
static bool setup_event_ring(controller_t *c) {
    uint64_t erst = api->page_alloc(1);
    if (!erst) {
        return false;
    }

    /* The table's one entry: the segment's address and size in TRBs. */
    uint64_t *entry = api->phys_to_virt(erst);
    entry[0]        = c->events.phys;
    entry[1]        = RING_TRBS;
    wr(c->rt, RT_ERSTSZ, 1);
    wr64(c->rt, RT_ERDP, c->events.phys);
    wr64(c->rt, RT_ERSTBA, erst);
    return true;
}

/**
 * Sets up the controller's memory: the device context array, scratchpads,
 * the command ring, the event ring and a buffer page for transfers.
 *
 * @param c  a controller just reset
 * @return   false if memory ran out
 */
static bool setup_memory(controller_t *c) {
    uint64_t dcbaa = api->page_alloc(1);
    c->buffer      = api->page_alloc(1);
    if (!dcbaa || !c->buffer || !ring_init(&c->commands, true) || !ring_init(&c->events, false)) {
        return false;
    }
    c->dcbaa = api->phys_to_virt(dcbaa);
    if (!setup_scratchpads(c)) {
        return false;
    }

    /* The command ring starts with cycle bit 1 (CRCR bit 0). */
    wr(c->op, OP_CONFIG, c->slots);
    wr64(c->op, OP_DCBAAP, dcbaa);
    wr64(c->op, OP_CRCR, c->commands.phys | 1);
    return setup_event_ring(c);
}

/**
 * The offset of a port's status and control register.
 *
 * @param port  the port, from 1
 * @return      the offset in the operational registers
 */
static uint32_t port_offset(uint32_t port) {
    return OP_PORTSC + 0x10 * (port - 1);
}

/**
 * Turns on the ports' power where the controller lets software switch it
 * (most keep it on).
 *
 * @param c  the controller
 */
static void power_ports(controller_t *c) {
    for (uint32_t port = 1; port <= c->ports; port++) {
        uint32_t sc = rd(c->op, port_offset(port));
        if (!(sc & PORT_POWER)) {
            wr(c->op, port_offset(port), PORT_POWER);
        }
    }
}

/**
 * Gets a port with a device on it ready for addressing: a USB 2 port must be
 * reset to enable it; a USB 3 port enables itself once its link is up, and
 * is reset only if that has not happened (4.3.1). Clears the port's change
 * bits.
 *
 * @param c     the controller
 * @param port  the port, from 1
 * @return      true if a device is there and the port is enabled
 */
static bool port_enable(controller_t *c, uint32_t port) {
    uint32_t off = port_offset(port);
    uint32_t sc  = rd(c->op, off);
    if (!(sc & PORT_CONNECTED)) {
        return false;
    }

    if (!(sc & PORT_ENABLED)) {
        wr(c->op, off, (sc & PORT_POWER) | PORT_RESET);
        if (!wait_bits(c->op, off, PORT_RESET_CHANGE, PORT_RESET_CHANGE, TIMEOUT)) {
            return false;
        }
        delay(RESET_RECOVERY);
    }

    /* Clear the change bits (by writing 1), keeping the power on. */
    sc = rd(c->op, off);
    wr(c->op, off, (sc & PORT_POWER) | (sc & PORT_CHANGES));
    return (sc & PORT_ENABLED) != 0;
}

/**
 * One context of a device's input context: 0 is the input control
 * context, 1 the slot, 2 the control endpoint (6.2.5).
 *
 * @param d  the device
 * @param i  which context
 * @return   its first dword
 */
static uint32_t *input_context(const usbdev_t *d, uint32_t i) {
    return (uint32_t *)(d->input + i * d->c->context_size);
}

/**
 * The control endpoint's packet size to start with, before the device
 * descriptor says what it is (USB 2.0 spec 5.5.3; USB 3.2 spec 9.6.1).
 *
 * @param speed  USB_SPEED_*
 * @return       the size in bytes
 */
static uint32_t first_packet_size(uint32_t speed) {
    if (speed >= USB_SPEED_SUPER) {
        return 512;
    }
    return speed == USB_SPEED_HIGH ? 64 : 8;
}

/**
 * Gives a device on a slot its contexts and control endpoint ring, and an
 * address (Address Device command, 4.6.5).
 *
 * @param d  the device, with its place, speed and slot
 * @return   false if memory ran out or the controller refused
 */
static bool address_device(usbdev_t *d) {
    controller_t *c      = d->c;
    uint64_t      output = api->page_alloc(1);
    d->input_phys        = api->page_alloc(1);
    if (!output || !d->input_phys || !ring_init(&d->ep0, true)) {
        return false;
    }
    d->input          = api->phys_to_virt(d->input_phys);
    c->dcbaa[d->slot] = output;

    /* Add the slot and the control endpoint (6.2.5.1). The slot context
     * (6.2.2): route, speed, one endpoint context, the root port, the TT.
     * The endpoint context (6.2.3): 3 retries, type control (4), the packet
     * size, the ring and its cycle bit, and an average TRB length of 8. */
    uint32_t *ep0          = input_context(d, 2);
    input_context(d, 0)[1] = 0x3;
    input_context(d, 1)[0] = d->route | d->speed << 20 | 1u << 27;
    input_context(d, 1)[1] = d->root_port << 16;
    input_context(d, 1)[2] = d->tt_slot | d->tt_port << 8;
    ep0[1]                 = 3u << 1 | 4u << 3 | first_packet_size(d->speed) << 16;
    ep0[2]                 = (uint32_t)d->ep0.phys | 1;
    ep0[3]                 = (uint32_t)(d->ep0.phys >> 32);
    ep0[4]                 = 8;
    return run_command(c, d->input_phys, TRB_TYPE(TRB_ADDRESS_DEVICE) | TRB_SLOT(d->slot), NULL);
}

/**
 * Reads the first 8 bytes of the device descriptor, which give the control
 * endpoint's real packet size, and tells the controller if it differs from
 * the size guessed (Evaluate Context command, 4.6.7).
 *
 * @param d  an addressed device
 * @return   false if the device or the controller failed
 */
static bool set_packet_size(usbdev_t *d) {
    usb_setup_t setup = { .request_type = 0x80, .request = 6, .value = 1 << 8, .length = 8 };
    uint8_t     head[8];
    if (!control_transfer(d, &setup, head)) {
        return false;
    }

    /* bMaxPacketSize0: bytes, or for USB 3 the power of two. */
    uint32_t  size = d->speed >= USB_SPEED_SUPER ? 1u << (head[7] & 0xF) : head[7];
    uint32_t *ep0  = input_context(d, 2);
    if (size == ep0[1] >> 16) {
        return true;
    }
    input_context(d, 0)[1] = 0x2; /* evaluate the control endpoint only */
    ep0[1]                 = (ep0[1] & 0xFFFF) | size << 16;
    return run_command(d->c, d->input_phys, TRB_TYPE(TRB_EVALUATE_CONTEXT) | TRB_SLOT(d->slot),
                       NULL);
}

/**
 * Queues one interrupt transfer on an endpoint: one packet into a slice of
 * its buffer page, with an event when it completes, short or not.
 *
 * @param d       the device
 * @param buffer  physical address of the slice
 */
static void queue_interrupt(usbdev_t *d, uint64_t buffer) {
    interrupt_t *in = &d->intr;
    ring_push(&in->ring, buffer, in->size, TRB_TYPE(TRB_NORMAL) | TRB_ISP | TRB_IOC);
    d->c->doorbells[d->slot] = in->dci;
}

/**
 * Answers the request waiting on an interrupt endpoint with a report, or
 * with a failure. A report that comes while no request waits is dropped.
 *
 * @param in      the endpoint
 * @param data    the report, or NULL after a failure
 * @param length  its length in bytes
 */
static void answer_waiting(interrupt_t *in, const uint8_t *data, uint32_t length) {
    io_request_t *request = in->waiting;
    if (!request) {
        return;
    }

    /* Taken off first: the reply may send it again at once. */
    in->waiting = NULL;
    if (data) {
        uint32_t n = length < request->length ? length : (uint32_t)request->length;
        memcpy(request->data, data, n);
        request->actual = length;
    } else {
        request->error = IO_FAILED;
    }
    api->reply(request);
}

/**
 * Handles an event that nobody waits for. A transfer event of an open
 * interrupt endpoint answers the request waiting there and queues the
 * transfer again into the same slice (the TRB, still on the ring, says
 * which). After a failure the endpoint is halted and left closed, and the
 * waiting request fails. Other events (port changes, ...) are dropped.
 *
 * @param c  the controller
 * @param e  the event
 */
static void handle_event(controller_t *c, const trb_t *e) {
    uint32_t slot = TRB_GET_SLOT(e->control);
    if (TRB_GET_TYPE(e->control) != TRB_TRANSFER_EVENT || slot == 0 || slot > MAX_SLOTS
        || !c->by_slot[slot] || TRB_GET_ENDPOINT(e->control) != c->by_slot[slot]->intr.dci) {
        return;
    }
    usbdev_t    *d  = c->by_slot[slot];
    interrupt_t *in = &d->intr;

    /* What did not arrive is left over in bits 0-23 (6.4.2.1). */
    uint32_t code = e->status >> 24;
    if (code != CC_SUCCESS && code != CC_SHORT_PACKET) {
        in->dci = 0;
        answer_waiting(in, NULL, 0);
        return;
    }
    uint64_t buffer   = ((const volatile trb_t *)api->phys_to_virt(e->param))->param;
    uint32_t residual = e->status & 0xFFFFFF;
    uint32_t length   = residual < in->size ? in->size - residual : 0;
    uint64_t flags    = cpu_irq_save();
    answer_waiting(in, api->phys_to_virt(buffer), length);
    cpu_irq_restore(flags);
    queue_interrupt(d, buffer);
}

/**
 * The interval field of an endpoint context: the polling period as 2^n
 * times 125 us (6.2.3.6). Full- and low-speed devices give bInterval in
 * ms; faster ones as 2^(bInterval-1) times 125 us.
 *
 * @param speed     USB_SPEED_*
 * @param interval  bInterval
 * @return          the field's value
 */
static uint32_t endpoint_interval(uint32_t speed, uint8_t interval) {
    if (speed == USB_SPEED_FULL || speed == USB_SPEED_LOW) {
        uint32_t n = 3; /* 1 ms */
        while (n < 10 && (1u << (n + 1)) <= interval * 8u) {
            n++;
        }
        return n;
    }
    return interval < 1 ? 0 : (interval > 16 ? 15 : interval - 1u);
}

/**
 * Adds an interrupt IN endpoint to a device's contexts and tells the
 * controller (Configure Endpoint command, 4.6.6). The endpoint context
 * (6.2.3): its interval, 3 retries, its type, packet size, ring, and the
 * average and largest payload.
 *
 * @param d         the device
 * @param endpoint  the endpoint, from its descriptor
 * @param dci       its device context index
 * @return          false if the controller refused
 */
static bool configure_interrupt(usbdev_t *d, const usb_endpoint_t *endpoint, uint32_t dci) {
    const interrupt_t *in    = &d->intr;
    uint32_t          *slot  = input_context(d, 1);
    uint32_t          *ep    = input_context(d, dci + 1);
    uint32_t           speed = slot[0] >> 20 & 0xF;
    memset(ep, 0, d->c->context_size);

    /* Add this endpoint; the slot context names the last endpoint in use. */
    input_context(d, 0)[0] = 0;
    input_context(d, 0)[1] = 1u | 1u << dci;
    if ((slot[0] >> 27) < dci) {
        slot[0] = (slot[0] & 0x07FFFFFF) | dci << 27;
    }
    ep[0] = endpoint_interval(speed, endpoint->interval) << 16;
    ep[1] = 3u << 1 | (uint32_t)EP_INTERRUPT_IN << 3 | (uint32_t)endpoint->max_packet << 16;
    ep[2] = (uint32_t)in->ring.phys | 1;
    ep[3] = (uint32_t)(in->ring.phys >> 32);
    ep[4] = in->size | in->size << 16;
    return run_command(d->c, d->input_phys, TRB_TYPE(TRB_CONFIGURE_EP) | TRB_SLOT(d->slot), NULL);
}

/**
 * Opens an interrupt IN endpoint and queues its transfers: from then on,
 * each packet that comes in answers the CMD_USB_INTERRUPT_IN request
 * waiting there. One per device. (CMD_USB_INTERRUPT_OPEN.)
 *
 * @param d         the device
 * @param endpoint  the endpoint, from its descriptor
 * @return          false if one is open already, memory ran out or the
 *                  controller refused
 */
static bool interrupt_open(usbdev_t *d, const usb_endpoint_t *endpoint) {
    interrupt_t *in = &d->intr;
    if (in->dci || endpoint->max_packet == 0 || !ring_init(&in->ring, true)
        || !(in->buffer = api->page_alloc(1))) {
        return false;
    }
    in->size    = endpoint->max_packet < INTR_SIZE_MAX ? endpoint->max_packet : INTR_SIZE_MAX;
    in->waiting = NULL;

    /* Configure it (IN endpoint n has context index 2n+1), then queue the transfers. */
    uint32_t dci = (endpoint->address & 0xFu) * 2 + 1;
    d->c->busy++;
    bool ok = configure_interrupt(d, endpoint, dci);
    in->dci = ok ? dci : 0;
    for (uint32_t i = 0; ok && i < INTR_TRBS; i++) {
        queue_interrupt(d, in->buffer + i * INTR_SIZE_MAX);
    }
    d->c->busy--;
    return ok;
}

/**
 * Tells the controller a device is a hub: its number of ports and, for a
 * high-speed hub, its TT think time, in the slot context (Configure
 * Endpoint command with only the slot context added, 4.6.6 and 6.2.2).
 * (CMD_USB_SET_HUB.)
 *
 * @param d           the device
 * @param ports       its number of downstream ports
 * @param think_time  from its hub descriptor (wHubCharacteristics bits 5-6)
 * @return            false if the controller refused
 */
static bool set_hub(usbdev_t *d, uint8_t ports, uint8_t think_time) {
    uint32_t *slot = input_context(d, 1);

    input_context(d, 0)[0] = 0;
    input_context(d, 0)[1] = 1; /* the slot context only */
    slot[0] |= 1u << 26;        /* Hub */
    slot[1] = (slot[1] & 0x00FFFFFF) | (uint32_t)ports << 24;
    if (d->speed == USB_SPEED_HIGH) {
        slot[2] = (slot[2] & ~(3u << 16)) | (uint32_t)think_time << 16;
    }

    d->c->busy++;
    bool ok =
        run_command(d->c, d->input_phys, TRB_TYPE(TRB_CONFIGURE_EP) | TRB_SLOT(d->slot), NULL);
    d->c->busy--;
    return ok;
}

/**
 * Fills in a bulk endpoint's context and adds it to the input context
 * (6.2.3): 3 retries, its type, packet size, ring, and an average TRB
 * length of a page. The slot context names the last endpoint in use.
 *
 * @param d           the device
 * @param dci         the endpoint's device context index
 * @param type        EP_BULK_IN or EP_BULK_OUT
 * @param max_packet  its packet size, from its descriptor
 * @param ring        its ring
 */
static void bulk_context(const usbdev_t *d, uint32_t dci, uint32_t type, uint16_t max_packet,
                         const ring_t *ring) {
    uint32_t *slot = input_context(d, 1);
    uint32_t *ep   = input_context(d, dci + 1);
    memset(ep, 0, d->c->context_size);

    input_context(d, 0)[1] |= 1u << dci;
    if ((slot[0] >> 27) < dci) {
        slot[0] = (slot[0] & 0x07FFFFFF) | dci << 27;
    }
    ep[1] = 3u << 1 | type << 3 | (uint32_t)max_packet << 16;
    ep[2] = (uint32_t)ring->phys | 1;
    ep[3] = (uint32_t)(ring->phys >> 32);
    ep[4] = PAGE;
}

/**
 * Opens a pair of bulk endpoints (Configure Endpoint command, 4.6.6), with
 * a buffer for their transfers. One pair per device. (CMD_USB_BULK_OPEN.)
 *
 * @param d    the device
 * @param in   the bulk IN endpoint, from its descriptor
 * @param out  the bulk OUT endpoint, from its descriptor
 * @return     false if a pair is open already, memory ran out or the
 *             controller refused
 */
static bool bulk_open(usbdev_t *d, const usb_endpoint_t *in, const usb_endpoint_t *out) {
    if (d->bulk_in.dci || in->max_packet == 0 || out->max_packet == 0
        || !ring_init(&d->bulk_in.ring, true) || !ring_init(&d->bulk_out.ring, true)
        || !(d->bulk_buffer = api->page_alloc(BULK_PAGES))) {
        return false;
    }

    /* IN endpoint n has context index 2n+1, OUT endpoint n 2n. */
    uint32_t dci_in        = (in->address & 0xFu) * 2 + 1;
    uint32_t dci_out       = (out->address & 0xFu) * 2;
    input_context(d, 0)[0] = 0;
    input_context(d, 0)[1] = 1; /* the slot context; bulk_context adds the endpoints */
    bulk_context(d, dci_in, EP_BULK_IN, in->max_packet, &d->bulk_in.ring);
    bulk_context(d, dci_out, EP_BULK_OUT, out->max_packet, &d->bulk_out.ring);

    d->c->busy++;
    bool ok =
        run_command(d->c, d->input_phys, TRB_TYPE(TRB_CONFIGURE_EP) | TRB_SLOT(d->slot), NULL);
    d->c->busy--;
    d->bulk_in.dci  = ok ? dci_in : 0;
    d->bulk_out.dci = ok ? dci_out : 0;
    return ok;
}

/**
 * Waits for the transfer event about one of a transfer's TRBs, passing
 * other events on (a keyboard's reports, or a late event about an earlier
 * transfer, which is not in the list).
 *
 * @param d      the device
 * @param b      the endpoint
 * @param trbs   physical addresses of the transfer's TRBs
 * @param count  how many
 * @param out    receives the event
 * @return       the TRB's place in the list, or -1 on a timeout
 */
static int wait_bulk_event(usbdev_t *d, const bulk_t *b, const uint64_t *trbs, uint32_t count,
                           trb_t *out) {
    uint64_t deadline = api->ticks() + BULK_TIMEOUT;

    while (api->ticks() <= deadline) {
        if (!next_event(d->c, out)) {
            __asm__ volatile("pause");
            continue;
        }
        if (TRB_GET_TYPE(out->control) == TRB_TRANSFER_EVENT
            && TRB_GET_SLOT(out->control) == d->slot && TRB_GET_ENDPOINT(out->control) == b->dci) {
            for (uint32_t i = 0; i < count; i++) {
                if (trbs[i] == out->param) {
                    return (int)i;
                }
            }
        }
        handle_event(d->c, out);
    }
    return -1;
}

/**
 * Queues a bulk transfer from or to the bulk buffer: one TRB per page,
 * chained into one transfer; an event when it is done, or early on a short
 * packet (4.10.1.1).
 *
 * @param d       the device
 * @param b       the endpoint
 * @param length  bytes, at most USB_BULK_MAX
 * @param trbs    receives the TRBs' physical addresses (BULK_PAGES)
 * @return        the number of TRBs
 */
static uint32_t queue_bulk(usbdev_t *d, bulk_t *b, uint32_t length, uint64_t *trbs) {
    uint32_t count = length ? (length + PAGE - 1) / PAGE : 1;

    for (uint32_t i = 0; i < count; i++) {
        uint32_t n     = length - i * PAGE < PAGE ? length - i * PAGE : PAGE;
        uint32_t flags = TRB_TYPE(TRB_NORMAL) | TRB_ISP | (i + 1 < count ? TRB_CHAIN : TRB_IOC);
        trbs[i]        = ring_push(&b->ring, d->bulk_buffer + i * PAGE, n, flags);
    }
    d->c->doorbells[d->slot] = b->dci;
    return count;
}

/**
 * Runs a bulk transfer and waits for it, as bulk_transfer describes. A
 * short packet ends it early: what moved is the full pages before the TRB
 * the event is about, plus that TRB's length less what was left over.
 *
 * @param d       the device
 * @param b       the endpoint
 * @param length  bytes, at most USB_BULK_MAX
 * @param done    receives how many bytes moved
 * @return        USB_XFER_*
 */
static int run_bulk(usbdev_t *d, bulk_t *b, uint32_t length, uint32_t *done) {
    uint64_t trbs[BULK_PAGES];
    uint32_t count = queue_bulk(d, b, length, trbs);
    trb_t    event;
    int      i = wait_bulk_event(d, b, trbs, count, &event);

    /* No answer: stop the endpoint and skip the transfer. */
    *done = 0;
    if (i < 0) {
        recover_ring(d, &b->ring, b->dci, false);
        return IO_FAILED;
    }
    uint32_t code = event.status >> 24;
    if (code != CC_SUCCESS && code != CC_SHORT_PACKET) {
        recover_ring(d, &b->ring, b->dci, true);
        return code == CC_STALL ? IO_STALL : IO_FAILED;
    }

    uint32_t in_trb = length - (uint32_t)i * PAGE < PAGE ? length - (uint32_t)i * PAGE : PAGE;
    uint32_t left   = event.status & 0xFFFFFF;
    *done           = (uint32_t)i * PAGE + (left < in_trb ? in_trb - left : 0);
    return IO_OK;
}

/**
 * Moves data through one of the device's bulk endpoints, through the bulk
 * buffer. (CMD_USB_BULK_IN and CMD_USB_BULK_OUT.)
 *
 * @param d       the device
 * @param in      true to read (bulk IN), false to write (bulk OUT)
 * @param data    where the data comes from or goes to
 * @param length  bytes, at most USB_BULK_MAX
 * @param done    receives how many bytes moved
 * @return        IO_OK, IO_STALL or IO_FAILED
 */
static int bulk_transfer(usbdev_t *d, bool in, void *data, uint32_t length, uint32_t *done) {
    bulk_t *b = in ? &d->bulk_in : &d->bulk_out;
    *done     = 0;
    if (!b->dci || length > USB_BULK_MAX) {
        return IO_FAILED;
    }

    d->c->busy++;
    if (!in) {
        memcpy(api->phys_to_virt(d->bulk_buffer), data, length);
    }
    int result = run_bulk(d, b, length, done);
    if (in) {
        memcpy(data, api->phys_to_virt(d->bulk_buffer), *done);
    }
    d->c->busy--;
    return result;
}

/**
 * Sets up a device whose place and speed are known: gets it a slot,
 * addresses it, fixes its packet size, and adds it to the KERNAL's
 * devices, which reads its descriptors and offers it to the class extensions
 * (a hub's extension comes back here for the devices behind it).
 *
 * @param c      the controller
 * @param place  the device's root port, route, tier, speed and TT
 */
static void setup_device(controller_t *c, const usbdev_t *place) {
    if (device_count == MAX_DEVICES) {
        return;
    }

    usbdev_t *d = &devices[device_count];
    *d          = *place;
    d->c        = c;
    if (!run_command(c, 0, TRB_TYPE(TRB_ENABLE_SLOT), &d->slot) || d->slot == 0
        || d->slot > c->slots || !address_device(d) || !set_packet_size(d)) {
        return;
    }
    device_count++;
    c->by_slot[d->slot] = d;

    /* The controller's part is done; the descriptors and class extensions are the KERNAL's business. */
    usb_place_t where = { .controller = c->number,
                          .port       = (uint8_t)d->root_port,
                          .route      = d->route,
                          .speed      = (uint8_t)d->speed };
    api->usb_add(c->device, &where, d);
}

/**
 * Sets up the device on a hub's port, which the hub extension has reset.
 * Its route is the hub's plus this port; a full- or low-speed device
 * directly behind a high-speed hub uses that hub's TT, one further down
 * the TT the hub itself uses. (CMD_USB_ATTACH.)
 *
 * @param hub    the hub
 * @param port   the hub's port, from 1 (at most 15)
 * @param speed  the device's speed, USB_SPEED_*
 */
static void attach_child(const usbdev_t *hub, uint8_t port, uint8_t speed) {
    if (hub->tier >= USB_MAX_TIERS || port == 0 || port > 15) {
        return;
    }

    usbdev_t place = { .root_port = hub->root_port,
                       .route     = hub->route | (uint32_t)port << (4 * hub->tier),
                       .tier      = hub->tier + 1,
                       .speed     = speed,
                       .tt_slot   = hub->tt_slot,
                       .tt_port   = hub->tt_port };
    if (hub->speed == USB_SPEED_HIGH && (speed == USB_SPEED_FULL || speed == USB_SPEED_LOW)) {
        place.tt_slot = hub->slot;
        place.tt_port = port;
    }
    hub->c->busy++;
    setup_device(hub->c, &place);
    hub->c->busy--;
}

/**
 * Sets up the device on a root port, if there is one: enables the port and
 * reads the device's speed from it.
 *
 * @param c     the controller
 * @param port  the port, from 1
 */
static void setup_port(controller_t *c, uint32_t port) {
    if (!port_enable(c, port)) {
        return;
    }
    usbdev_t place = { .root_port = port, .speed = PORT_SPEED(rd(c->op, port_offset(port))) };
    setup_device(c, &place);
}

/**
 * Takes over, resets and starts a controller, and sets up the devices on
 * its ports.
 *
 * @param c  the controller to fill in; its number and device set
 * @return   false if the controller could not be started
 */
static bool controller_start(controller_t *c) {
    if (!map_controller(c)) {
        return false;
    }
    take_from_firmware(c);
    if (!reset_controller(c) || !setup_memory(c)) {
        return false;
    }

    /* Run, and give the ports time to see their devices (USB 3 links train). */
    wr(c->op, OP_USBCMD, CMD_RUN);
    if (!wait_bits(c->op, OP_USBSTS, STS_HALTED, 0, TIMEOUT)) {
        return false;
    }
    power_ports(c);
    delay(SETTLE);
    c->busy++;
    for (uint32_t port = 1; port <= c->ports; port++) {
        setup_port(c, port);
    }
    c->busy--;
    return true;
}

/**
 * Takes in the events the controllers have posted, and answers the
 * requests waiting on interrupt endpoints. Runs on every timer tick;
 * skips a controller that is in the middle of a command or control
 * transfer (that one passes the events on itself while it waits).
 */
static KXT_CALL void poll(void) {
    for (int i = 0; i < controller_count; i++) {
        controller_t *c = &controllers[i];
        trb_t         event;
        while (!c->busy && next_event(c, &event)) {
            handle_event(c, &event);
        }
    }
}

/**
 * Takes a request for a waiting interrupt endpoint: it is answered when a
 * report comes in (by poll), or at once if no endpoint is open.
 *
 * @param d        the device
 * @param request  the CMD_USB_INTERRUPT_IN request
 */
static void wait_report(usbdev_t *d, io_request_t *request) {
    if (!d->intr.dci || d->intr.waiting) {
        request->error = IO_FAILED;
        api->reply(request);
        return;
    }
    d->intr.waiting = request;
}

/**
 * Carries out a request that is done before it returns: transfers,
 * opening endpoints, hubs.
 *
 * @param d        the device
 * @param request  the request
 * @return         its error, IO_*
 */
static int32_t run_request(usbdev_t *d, io_request_t *request) {
    usb_setup_t     setup;
    usb_endpoint_t *pair     = request->data;
    uint32_t        done     = 0;
    int32_t         result   = IO_FAILED;
    uint32_t        length   = (uint32_t)request->length;
    uint8_t         argument = (uint8_t)request->offset, more = (uint8_t)(request->offset >> 8);

    switch (request->command) {
    case CMD_USB_CONTROL:
        memcpy(&setup, &request->offset, sizeof setup);
        return control_in(d, &setup, request->data) ? IO_OK : IO_FAILED;
    case CMD_USB_INTERRUPT_OPEN:
        return interrupt_open(d, request->data) ? IO_OK : IO_FAILED;
    case CMD_USB_BULK_OPEN:
        return bulk_open(d, &pair[0], &pair[1]) ? IO_OK : IO_FAILED;
    case CMD_USB_BULK_IN:
    case CMD_USB_BULK_OUT:
        result =
            bulk_transfer(d, request->command == CMD_USB_BULK_IN, request->data, length, &done);
        request->actual = done;
        return result;
    case CMD_USB_SET_HUB:
        return set_hub(d, argument, more) ? IO_OK : IO_FAILED;
    case CMD_USB_ATTACH:
        attach_child(d, argument, more);
        return IO_OK;
    default:
        return IO_NO_COMMAND;
    }
}

/**
 * Takes a request for one of the devices on the controllers (the tag's
 * begin_io; the KERNAL sets the unit to the device). All but a wait for a
 * report are done and replied to before it returns.
 *
 * @param request  the request
 */
static KXT_CALL void begin_io(io_request_t *request) {
    usbdev_t *d = request->unit;
    if (request->command == CMD_USB_INTERRUPT_IN) {
        wait_report(d, request);
        return;
    }
    request->error = run_request(d, request);
    api->reply(request);
}

/**
 * Takes an xHCI controller (the tag's start): starts it and sets up the
 * devices on its root ports. The first one starts polling on the timer
 * tick.
 *
 * @param kernal  the extension API
 * @param device  the controller's PCI device
 * @return        false if it could not be started
 */
static KXT_CALL bool start(const kxt_api_t *kernal, device_t *device) {
    api = kernal;
    if (controller_count == MAX_CONTROLLERS) {
        return false;
    }

    controller_t *c = &controllers[controller_count];
    *c              = (controller_t){ .device = device, .number = (uint8_t)(controller_count + 1) };
    if (!controller_start(c)) {
        return false;
    }
    if (controller_count++ == 0) {
        api->add_tick_hook(poll);
    }
    device->extension_data = c;
    return true;
}

/* What it is for: serial bus, USB, xHCI. */
static const kxt_match_t matches[] = {
    { .bus        = DEVICE_PCI,
     .class_code = CLASS_SERIAL_BUS,
     .subclass   = SUBCLASS_USB,
     .prog_if    = PROG_IF_XHCI },
    { 0 },
};

/* The tag: the file's ELF entry point points here (build.ps1 links with -e kxt_tag). */
const kxt_tag_t kxt_tag = {
    .magic    = KXT_MAGIC,
    .api      = KXT_API_VERSION,
    .name     = "XHCI",
    .version  = 1,
    .revision = 0,
    .matches  = matches,
    .start    = start,
    .begin_io = begin_io,
};
