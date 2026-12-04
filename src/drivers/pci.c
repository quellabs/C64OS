#include "drivers/pci.h"
#include "arch/x86_64/cpu.h"
#include <stddef.h>

#define CONFIG_ADDRESS 0xCF8
#define CONFIG_DATA    0xCFC

#define REG_ID         0x00   /* vendor (low 16 bits), device (high) */
#define REG_CLASS      0x08   /* revision, prog-if, subclass, class */
#define REG_HEADER     0x0C   /* header type in bits 16-23 */
#define MULTI_FUNCTION 0x80   /* in the header type: functions 1-7 exist */
#define NO_DEVICE      0xFFFF /* vendor ID read from an empty slot */

#define REG_COMMAND    0x04 /* command (low 16 bits), status (high) */
#define REG_BAR0       0x10
#define CMD_MEMORY     0x0002 /* respond to memory accesses (MMIO) */
#define CMD_BUS_MASTER 0x0004 /* allowed to access memory itself (DMA) */
#define CMD_INTX_OFF   0x0400 /* no legacy interrupt line */
#define BAR_IO         0x1    /* in a BAR: an I/O port range, not memory */
#define BAR_64BIT      0x4    /* in a memory BAR: the next BAR holds bits 32-63 */

/**
 * Selects a configuration register for the next access through CONFIG_DATA.
 *
 * @param bus     bus number
 * @param dev     device number, 0-31
 * @param fn      function number, 0-7
 * @param offset  register offset; rounded down to a multiple of 4
 */
static void select_register(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t offset) {
    outl(CONFIG_ADDRESS, 0x80000000U | (uint32_t)bus << 16 | (uint32_t)(dev & 31) << 11
                             | (uint32_t)(fn & 7) << 8 | (offset & 0xFC));
}

/**
 * Reads a 32-bit register from a device's configuration space.
 *
 * @param bus     bus number
 * @param dev     device number, 0-31
 * @param fn      function number, 0-7
 * @param offset  register offset; rounded down to a multiple of 4
 * @return        the register's value (all ones if there is no device)
 */
uint32_t pci_read32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t offset) {
    select_register(bus, dev, fn, offset);
    return inl(CONFIG_DATA);
}

/**
 * Writes a 32-bit register in a device's configuration space.
 *
 * @param bus     bus number
 * @param dev     device number, 0-31
 * @param fn      function number, 0-7
 * @param offset  register offset; rounded down to a multiple of 4
 * @param value   the value to write
 */
void pci_write32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t offset, uint32_t value) {
    select_register(bus, dev, fn, offset);
    outl(CONFIG_DATA, value);
}

/**
 * The physical address of a device's memory-mapped registers, as set up by
 * the firmware in one of its base address registers (BARs).
 *
 * @param d      the device
 * @param index  BAR number, 0-5
 * @return       the address, or 0 if the BAR is unused or is an I/O port range
 */
uint64_t pci_bar_address(const pci_device_t *d, int index) {
    uint8_t  offset = (uint8_t)(REG_BAR0 + 4 * index);
    uint32_t low    = pci_read32(d->bus, d->dev, d->fn, offset);
    if (low & BAR_IO) {
        return 0;
    }

    /* The low 4 bits are flags; a 64-bit BAR has the high half next. */
    uint64_t address = low & ~0xFULL;
    if ((low & 0x6) == BAR_64BIT && index < 5) {
        address |= (uint64_t)pci_read32(d->bus, d->dev, d->fn, (uint8_t)(offset + 4)) << 32;
    }
    return address;
}

/**
 * Lets a device respond to memory accesses and do DMA, and turns off its
 * legacy interrupt line (drivers poll for now).
 *
 * @param d  the device
 */
void pci_enable_device(const pci_device_t *d) {
    uint32_t command = pci_read32(d->bus, d->dev, d->fn, REG_COMMAND) & 0xFFFF;
    command |= CMD_MEMORY | CMD_BUS_MASTER | CMD_INTX_OFF;

    /* The status half is written as 0: its bits are cleared by writing 1. */
    pci_write32(d->bus, d->dev, d->fn, REG_COMMAND, command);
}

/**
 * Reads the IDs and class of the device at one address, if there is one.
 *
 * @param bus  bus number
 * @param dev  device number, 0-31
 * @param fn   function number, 0-7
 * @param d    receives the device's details
 * @return     0 if there is no device at that address, else 1
 */
static int probe(uint8_t bus, uint8_t dev, uint8_t fn, pci_device_t *d) {
    uint32_t id = pci_read32(bus, dev, fn, REG_ID);
    if ((id & 0xFFFF) == NO_DEVICE) {
        return 0;
    }

    uint32_t class_reg = pci_read32(bus, dev, fn, REG_CLASS);

    d->bus        = bus;
    d->dev        = dev;
    d->fn         = fn;
    d->vendor     = (uint16_t)id;
    d->device     = (uint16_t)(id >> 16);
    d->revision   = (uint8_t)class_reg;
    d->prog_if    = (uint8_t)(class_reg >> 8);
    d->subclass   = (uint8_t)(class_reg >> 16);
    d->class_code = (uint8_t)(class_reg >> 24);
    return 1;
}

/**
 * Finds every PCI device by checking every possible address (only a few
 * thousand port reads), and reports each one in bus:dev.fn order.
 *
 * @param visit    called for each device found
 * @param context  passed on to visit
 */
void pci_enumerate(pci_visit_t visit, void *context) {
    for (unsigned bus = 0; bus < 256; bus++) {
        for (uint8_t dev = 0; dev < 32; dev++) {
            /* Function 0 always exists if the device does. */
            pci_device_t d;
            if (!probe((uint8_t)bus, dev, 0, &d)) {
                continue;
            }
            visit(&d, context);

            /* Functions 1-7 only on a multi-function device. */
            uint8_t header = (uint8_t)(pci_read32((uint8_t)bus, dev, 0, REG_HEADER) >> 16);
            if (!(header & MULTI_FUNCTION)) {
                continue;
            }
            for (uint8_t fn = 1; fn < 8; fn++) {
                if (probe((uint8_t)bus, dev, fn, &d)) {
                    visit(&d, context);
                }
            }
        }
    }
}

typedef struct {
    uint8_t       class_code, subclass, prog_if;
    pci_device_t *list;
    size_t        max, count;
} class_search_t;

/**
 * Keeps a device if it has the class searched for (pci_enumerate callback).
 *
 * @param d        a PCI device
 * @param context  the search (class_search_t *)
 */
static void match_class(const pci_device_t *d, void *context) {
    class_search_t *search = context;
    if (d->class_code == search->class_code && d->subclass == search->subclass
        && d->prog_if == search->prog_if && search->count < search->max) {
        search->list[search->count++] = *d;
    }
}

/**
 * Finds the devices of one class, subclass and programming interface: the
 * controllers one driver handles.
 *
 * @param class_code  the class
 * @param subclass    the subclass
 * @param prog_if     the programming interface
 * @param list        receives the devices, in bus order
 * @param max         room in list
 * @return            how many were found (at most max)
 */
size_t pci_find_class(uint8_t class_code, uint8_t subclass, uint8_t prog_if, pci_device_t *list,
                      size_t max) {
    class_search_t search = { class_code, subclass, prog_if, list, max, 0 };
    pci_enumerate(match_class, &search);
    return search.count;
}

typedef struct {
    uint8_t     class_code;
    uint8_t     subclass; /* 0xFF: any */
    int16_t     prog_if;  /* -1: any */
    const char *name;
} class_name_t;

/* First match wins, so specific entries come before general ones. */
static const class_name_t class_names[] = {
    { 0x01, 0x01, -1,   "IDE CONTROLLER"         },
    { 0x01, 0x06, 0x01, "SATA CONTROLLER (AHCI)" },
    { 0x01, 0x06, -1,   "SATA CONTROLLER"        },
    { 0x01, 0x08, 0x02, "NVME STORAGE"           },
    { 0x01, 0xFF, -1,   "STORAGE CONTROLLER"     },
    { 0x02, 0x00, -1,   "ETHERNET"               },
    { 0x02, 0x80, -1,   "NETWORK"                },
    { 0x02, 0xFF, -1,   "NETWORK"                },
    { 0x03, 0x00, -1,   "DISPLAY (VGA)"          },
    { 0x03, 0xFF, -1,   "DISPLAY"                },
    { 0x04, 0x03, -1,   "AUDIO (HD AUDIO)"       },
    { 0x04, 0xFF, -1,   "MULTIMEDIA"             },
    { 0x05, 0xFF, -1,   "MEMORY CONTROLLER"      },
    { 0x06, 0x00, -1,   "HOST BRIDGE"            },
    { 0x06, 0x01, -1,   "ISA BRIDGE"             },
    { 0x06, 0x04, -1,   "PCI BRIDGE"             },
    { 0x06, 0xFF, -1,   "BRIDGE"                 },
    { 0x07, 0x00, -1,   "SERIAL PORT"            },
    { 0x07, 0xFF, -1,   "COMMUNICATION"          },
    { 0x08, 0xFF, -1,   "SYSTEM PERIPHERAL"      },
    { 0x09, 0xFF, -1,   "INPUT DEVICE"           },
    { 0x0C, 0x03, 0x00, "USB CONTROLLER (UHCI)"  },
    { 0x0C, 0x03, 0x10, "USB CONTROLLER (OHCI)"  },
    { 0x0C, 0x03, 0x20, "USB CONTROLLER (EHCI)"  },
    { 0x0C, 0x03, 0x30, "USB CONTROLLER (XHCI)"  },
    { 0x0C, 0x03, 0x40, "USB CONTROLLER (USB4)"  },
    { 0x0C, 0x03, -1,   "USB CONTROLLER"         },
    { 0x0C, 0x05, -1,   "SMBUS"                  },
    { 0x0C, 0xFF, -1,   "SERIAL BUS"             },
    { 0x0D, 0xFF, -1,   "WIRELESS"               },
    { 0x10, 0xFF, -1,   "ENCRYPTION"             },
    { 0x11, 0xFF, -1,   "SIGNAL PROCESSING"      },
};

/**
 * A readable name for a device's type, from its class, subclass and
 * programming interface.
 *
 * @param d  the device
 * @return   a name such as "USB CONTROLLER (XHCI)", or NULL if the class is
 *           not one we know
 */
const char *pci_class_name(const pci_device_t *d) {
    for (size_t i = 0; i < sizeof class_names / sizeof class_names[0]; i++) {
        const class_name_t *c = &class_names[i];
        if (c->class_code == d->class_code && (c->subclass == 0xFF || c->subclass == d->subclass)
            && (c->prog_if < 0 || c->prog_if == d->prog_if)) {
            return c->name;
        }
    }
    return NULL;
}

typedef struct {
    uint16_t    id;
    const char *name;
} vendor_name_t;

static const vendor_name_t vendor_names[] = {
    { 0x1002, "AMD"        }, /* the former ATI graphics */
    { 0x1022, "AMD"        },
    { 0x106B, "APPLE"      },
    { 0x10DE, "NVIDIA"     },
    { 0x10EC, "REALTEK"    },
    { 0x1106, "VIA"        },
    { 0x1234, "QEMU"       }, /* emulated display */
    { 0x144D, "SAMSUNG"    },
    { 0x14E4, "BROADCOM"   },
    { 0x15AD, "VMWARE"     },
    { 0x168C, "ATHEROS"    },
    { 0x1912, "RENESAS"    },
    { 0x1987, "PHISON"     },
    { 0x1AF4, "VIRTIO"     },
    { 0x1B21, "ASMEDIA"    },
    { 0x1B36, "QEMU"       }, /* Red Hat's ID for QEMU's own devices */
    { 0x80EE, "VIRTUALBOX" },
    { 0x8086, "INTEL"      },
};

/**
 * The name of a well-known PCI vendor.
 *
 * @param vendor  the vendor ID
 * @return        a name such as "INTEL", or NULL if the ID is not in the list
 */
const char *pci_vendor_name(uint16_t vendor) {
    for (size_t i = 0; i < sizeof vendor_names / sizeof vendor_names[0]; i++) {
        if (vendor_names[i].id == vendor) {
            return vendor_names[i].name;
        }
    }
    return NULL;
}
