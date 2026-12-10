/*
 * The extension interface: what a KERNAL extension (a .KXT file) and
 * the KERNAL know of each other. Shared by both; must not depend on any
 * other header in the project. docs/extensions.md explains the design.
 *
 * An extension has a tag (kxt_tag_t) that names it, says which hardware it
 * is for (kxt_match_t) and holds its four entry points. The KERNAL
 * offers it each device (device_t) that matches; an extension that takes one
 * is then sent requests (io_request_t) for it, through begin_io. The
 * extension reaches the KERNAL only through the table of entry points it gets
 * when it starts (kxt_api_t), never by linking against it.
 *
 * Entries are only ever added at the end of kxt_api_t, and each
 * addition raises KXT_API_VERSION: an extension built for an older version
 * still works, one built for a newer version is refused.
 */
#ifndef SIXTYFOUR_KXT_H
#define SIXTYFOUR_KXT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KXT_MAGIC 0x58343653u /* "S64X", in the tag */
/* 2: display_add; 3: display_t lists its modes; 4: sound_add;
 * 5: keyboard_hold; 6: mouse_add, mouse_event */
#define KXT_API_VERSION 6
#define KXT_TICKS_HZ    60 /* timer ticks per second (api->ticks) */

/* The calling convention of every function the KERNAL and an extension call
 * in each other (the pointers below): the Microsoft x64 one, whatever
 * compiler built either side. Without it, a compiler whose own convention
 * differs (System V, the usual one for ELF) would pass the arguments in
 * other registers, and an extension it built would crash on a KERNAL built
 * by another. A function stored in one of these pointers is defined with
 * KXT_CALL too: static KXT_CALL bool probe(...). */
#define KXT_CALL __attribute__((ms_abi))

/* ---- Devices ------------------------------------------------------------ */

/* The bus a device sits on. */
enum {
    DEVICE_PCI = 1,
    DEVICE_USB = 2,
};

#define DEVICE_ID_MAX         40 /* longest device ID */
#define DEVICE_NAME_MAX       40 /* longest USB product or manufacturer name kept */
#define DEVICE_INTERFACES_MAX 8  /* USB interfaces kept, for matching */

/* USB port speeds, as xHCI reports them in PORTSC (xHCI spec, table 7-13). */
enum {
    USB_SPEED_FULL = 1,  /* 12 Mbit/s, USB 1.1 */
    USB_SPEED_LOW,       /* 1.5 Mbit/s, USB 1.1 */
    USB_SPEED_HIGH,      /* 480 Mbit/s, USB 2.0 */
    USB_SPEED_SUPER,     /* 5 Gbit/s, USB 3.0 */
    USB_SPEED_SUPER_PLUS /* 10 Gbit/s, USB 3.1 */
};

/* Where a USB device is plugged in: what a host controller extension tells
 * the KERNAL about each device it gave an address (api->usb_add). */
typedef struct {
    uint8_t  controller; /* which host controller, from 1 */
    uint8_t  port;       /* which of its root ports, from 1 */
    uint32_t route;      /* hub ports on the way, 4 bits each, nearest first */
    uint8_t  speed;      /* USB_SPEED_* */
} usb_place_t;

typedef struct kxt_tag kxt_tag_t;
typedef struct device  device_t;

/* A device the KERNAL found: a PCI function, or a USB device a host
 * controller extension reported. The KERNAL owns it; extensions only read it,
 * except extension_data. */
struct device {
    uint8_t  bus;                      /* DEVICE_PCI or DEVICE_USB */
    char     id[DEVICE_ID_MAX + 1];    /* a serial number, or where it sits: "PCI 00:1F.2" */
    uint16_t vendor, product;          /* IDs */
    uint8_t  class_code, subclass;     /* the device's class, or its first interface's */
    uint8_t  prog_if;                  /* PCI: programming interface; USB: protocol */
    uint8_t  pci_bus, pci_dev, pci_fn; /* PCI: where it is */

    /* USB: where it is, what it says it is, and its interfaces' classes,
     * each as class, subclass and protocol. */
    usb_place_t usb;
    uint16_t    usb_version; /* bcdUSB, such as 0x0200 */
    char        manufacturer[DEVICE_NAME_MAX + 1];
    char        name[DEVICE_NAME_MAX + 1]; /* the product name; may be empty */
    uint8_t     interface_count;
    uint8_t     interfaces[DEVICE_INTERFACES_MAX][3];

    device_t        *host;      /* USB: the host controller it is on */
    void            *host_unit; /* USB: the host controller extension's handle for it */
    const kxt_tag_t *extension; /* the extension that took it; NULL: none */
    void            *extension_data;
};

/* ---- Requests ----------------------------------------------------------- */

/* Commands. Block devices: offset is the first sector, length the number
 * of sectors. USB commands go to a USB device and reach its host
 * controller's extension (the KERNAL routes them, setting unit). */
enum {
    CMD_READ = 1, /* data receives length sectors */
    CMD_WRITE,    /* data holds length sectors */
    CMD_FLUSH,    /* the drive stores its write cache */

    CMD_USB_CONTROL = 0x100, /* offset: the 8-byte SETUP packet; data: its length in bytes */
    CMD_USB_INTERRUPT_OPEN,  /* data: the interrupt IN endpoint (usb_endpoint_t) */
    CMD_USB_INTERRUPT_IN,    /* replied to when a report comes: data, length; actual */
    CMD_USB_BULK_OPEN,       /* data: two usb_endpoint_t, bulk IN then bulk OUT */
    CMD_USB_BULK_IN,         /* data receives up to length bytes (USB_BULK_MAX); actual */
    CMD_USB_BULK_OUT,        /* data holds length bytes (USB_BULK_MAX at most); actual */
    CMD_USB_SET_HUB,         /* offset: number of ports | TT think time << 8 */
    CMD_USB_ATTACH,          /* offset: hub port | speed << 8: set up the device there */

    CMD_DISPLAY_SET_MODE = 0x200, /* data: the display_mode_t to show */
    CMD_DISPLAY_PALETTE,          /* offset: first entry; length: entries; data: 0x00RRGGBB each */
};

/* What went wrong with a request (its error). */
enum {
    IO_OK = 0,
    IO_FAILED,       /* the device reported an error or did not answer */
    IO_STALL,        /* USB: the endpoint stalled (reset on the controller's side) */
    IO_NO_COMMAND,   /* the extension does not know the command */
    IO_NO_EXTENSION, /* the device has no extension */
};

typedef struct io_request io_request_t;

/* A request: what an extension is asked to do for one of its devices. */
struct io_request {
    device_t     *device;  /* the device it is for */
    void         *unit;    /* the extension's own: which drive, which USB device */
    uint32_t      command; /* CMD_* */
    int32_t       error;   /* IO_*: set by the extension */
    uint64_t      offset;  /* a sector, a SETUP packet: as the command says */
    uint64_t      length;
    void         *data;   /* kernel memory the command reads or fills */
    uint64_t      actual; /* how much was done; set by the extension */
    volatile bool done;
    void(KXT_CALL *reply)(io_request_t *request); /* called when done; may be NULL */
    void *user;                                   /* the sender's own */
};

/* ---- Subsystems --------------------------------------------------------- */

#define DRIVE_MODEL_MAX  40
#define DRIVE_SECTOR_MAX 4096 /* largest sector size an extension may report */

/* A drive (block device), as its extension adds it (api->drive_add). The
 * extension keeps it alive for good. */
typedef struct {
    const char *type;                       /* "NVME", "SATA", "USB" */
    char        model[DRIVE_MODEL_MAX + 1]; /* as the drive reports it */
    uint32_t    sector_size;                /* bytes per sector */
    uint64_t    sector_count;
    device_t   *device; /* set by drive_add */
    void       *unit;   /* the extension's own: passed in each request */
} drive_t;

/* For extensions that move data through a bounce buffer: moves n sectors
 * between the drive and the bounce buffer, from it when writing, into it
 * when reading. */
typedef bool(KXT_CALL *drive_chunk_t)(const drive_t *drive, uint64_t lba, uint32_t n, bool write);

/* Descriptor types (USB 2.0 spec, table 9-5). */
#define USB_DESC_DEVICE        1
#define USB_DESC_CONFIGURATION 2
#define USB_DESC_STRING        3
#define USB_DESC_INTERFACE     4
#define USB_DESC_ENDPOINT      5

#define USB_CONFIG_MAX 1024  /* the most of a configuration descriptor read */
#define USB_BULK_MAX   65536 /* the most bytes one bulk transfer moves */
#define USB_MAX_TIERS  5     /* hubs in a row below a root port (USB 2.0 spec, 4.1.1) */

/* A SETUP packet: the first stage of a control transfer (USB 2.0 spec, 9.3). */
typedef struct __attribute__((packed)) {
    uint8_t  request_type;
    uint8_t  request;
    uint16_t value;
    uint16_t index;
    uint16_t length;
} usb_setup_t;

/* An endpoint, as its endpoint descriptor gives it (USB 2.0 spec, table 9-13). */
typedef struct {
    uint8_t  address;    /* number in bits 0-3, bit 7 set for IN */
    uint16_t max_packet; /* bytes per packet */
    uint8_t  interval;   /* bInterval: how often to poll, in the speed's units */
} usb_endpoint_t;

/* A video mode: what the card shows, from where in its memory (VRAM). */
typedef struct {
    uint32_t width, height; /* pixels */
    uint32_t depth;         /* bits per pixel: 8 (palette), 16 (RGB565), 32 (0x00RRGGBB) */
    uint32_t pitch;         /* bytes from one row to the next in VRAM */
    uint64_t start;         /* the top-left pixel's offset in VRAM */
} display_mode_t;

/* Colour depths a card shows (display_t.depths). */
#define DISPLAY_DEPTH_8  0x1 /* 8 bits per pixel, a palette */
#define DISPLAY_DEPTH_16 0x2 /* 16, RGB565 */
#define DISPLAY_DEPTH_32 0x4 /* 32 */

/* A size a card lists as one of its modes (display_t.sizes). */
typedef struct {
    uint16_t width, height; /* pixels */
} display_size_t;

/* A graphics card, as its extension adds it (api->display_add). The extension
 * keeps it alive for good. */
typedef struct {
    uint64_t  vram_phys, vram_size; /* the card's memory: its physical address, bytes */
    uint32_t  max_width;            /* the largest mode, in pixels */
    uint32_t  max_height;
    uint32_t  width_step;     /* a mode's width is a multiple of this */
    uint32_t  max_start_rows; /* a mode's start is at most this many of its rows in */
    device_t *device;         /* set by display_add */
    void     *unit;           /* the extension's own: passed in each request */

    /* Version 3: what SHOW DISPLAY and SCREENLIST tell about it. The sizes
     * are the ones it calls its modes; the KERNAL lists those that fit in
     * its memory. */
    const char           *model;      /* the card's name, such as "QEMU STANDARD VGA" */
    uint32_t              depths;     /* DISPLAY_DEPTH_*: the depths it shows */
    uint32_t              size_count; /* entries in sizes */
    const display_size_t *sizes;      /* smallest first */
} display_t;

/* What a mouse says (api->mouse_event). */
typedef struct {
    int32_t  x, y;     /* how far it moved, right and down; or where it is */
    bool     absolute; /* where it is: 0 to 65535 across the monitor and down it */
    int32_t  wheel;    /* how far the wheel turned, away from the user */
    uint32_t buttons;  /* the ones down: bit 0 left, 1 right, 2 middle, 3 and 4 the side */
} mouse_event_t;

#define KXT_SOUND_HZ 48000 /* frames a second */

/* Sound hardware, as its extension adds it (api->sound_add): a buffer it
 * plays round and round, for good, which the KERNAL fills just ahead of
 * where it is. A frame is two samples, left and right. The extension keeps
 * it alive for good. */
typedef struct {
    int16_t  *buffer; /* silent at first */
    uint32_t  frames; /* its size; at least 6144 */
    device_t *device; /* set by sound_add */

    /* The frame it plays now; called with interrupts off. */
    uint32_t(KXT_CALL *position)(void);
} sound_t;

/* ---- The extension API ----------------------------------------------------- */

typedef void(KXT_CALL *tick_hook_t)(void);

/* The KERNAL's entry points for extensions, like the Amiga's SysBase. */
typedef struct {
    uint32_t version; /* KXT_API_VERSION of the KERNAL */

    /* Memory: physically contiguous pages, zeroed (their physical address;
     * 0 if memory ran out), the kernel pointer to a physical address, and
     * device registers mapped uncached. */
    uint64_t(KXT_CALL *page_alloc)(uint64_t count);
    void(KXT_CALL *page_free)(uint64_t phys, uint64_t count);
    void *(KXT_CALL *phys_to_virt)(uint64_t phys);
    void *(KXT_CALL *map_registers)(uint64_t phys, uint64_t size);

    /* PCI: configuration space, a BAR's address (0: none), and turning on
     * memory access and bus mastering. */
    uint32_t(KXT_CALL *pci_read32)(const device_t *device, uint8_t offset);
    void(KXT_CALL *pci_write32)(const device_t *device, uint8_t offset, uint32_t value);
    uint64_t(KXT_CALL *pci_bar)(const device_t *device, int index);
    void(KXT_CALL *pci_enable)(const device_t *device);

    /* Time: ticks since start-up (KXT_TICKS_HZ), waiting, and a function
     * to run on every tick (polling; false if there is no room). */
    uint64_t(KXT_CALL *ticks)(void);
    void(KXT_CALL *delay_ms)(uint32_t ms);
    bool(KXT_CALL *add_tick_hook)(tick_hook_t hook);

    /* Requests: send one and go on, send one and wait (returns its error),
     * and reply to one (sets done, calls its reply). */
    void(KXT_CALL *begin_io)(io_request_t *request);
    int32_t(KXT_CALL *do_io)(io_request_t *request);
    void(KXT_CALL *reply)(io_request_t *request);

    /* Block devices: add a drive; serve a CMD_READ or CMD_WRITE through a
     * bounce buffer, chunk by chunk, and reply to it (false: the request
     * is another command, and was not replied to). */
    bool(KXT_CALL *drive_add)(device_t *device, drive_t *drive);
    bool(KXT_CALL *bounce_io)(io_request_t *request, const drive_t *drive, void *bounce,
                              uint32_t bounce_size, drive_chunk_t chunk);

    /* Input: a keyboard was found; a key was pressed (ASCII or KEY_*). */
    void(KXT_CALL *keyboard_add)(void);
    void(KXT_CALL *keyboard_push)(int key);

    /* USB: a host controller extension adds a device it gave an address (the
     * KERNAL reads what it is and offers it to the extensions); class
     * extensions run control transfers and read the configuration. */
    device_t *(KXT_CALL *usb_add)(device_t *host, const usb_place_t *place, void *unit);
    bool(KXT_CALL *usb_control)(device_t *device, const usb_setup_t *setup, void *data);
    bool(KXT_CALL *usb_request)(device_t *device, uint8_t type, uint8_t request, uint16_t value,
                                uint16_t index);
    bool(KXT_CALL *usb_read_config)(device_t *device, uint8_t *buf, uint16_t *total);

    /* Display (version 2): a graphics card whose modes can be set. The
     * KERNAL shows its screen on it from then on (false: it keeps the
     * screen the firmware set up). */
    bool(KXT_CALL *display_add)(device_t *device, display_t *display);

    /* Sound (version 4): hardware that plays it. The KERNAL plays its sound
     * on it from then on (false: it has some already). */
    bool(KXT_CALL *sound_add)(device_t *device, sound_t *sound);

    /* Input (version 5): a key, by its number in scancode set 1, went down
     * or up; once for each, however long it is held. */
    void(KXT_CALL *keyboard_hold)(uint32_t scancode, bool down);

    /* Input (version 6): a mouse was found; it moved, or a button changed. */
    void(KXT_CALL *mouse_add)(void);
    void(KXT_CALL *mouse_event)(const mouse_event_t *event);
} kxt_api_t;

/* ---- The tag ------------------------------------------------------------ */

/* Hardware an extension is for; 0 in a field means "any". */
typedef struct {
    uint8_t  bus; /* DEVICE_PCI or DEVICE_USB; 0 ends the list */
    uint8_t  class_code, subclass, prog_if;
    uint16_t vendor, product;
} kxt_match_t;

/* What an extension file starts with (its ELF entry point points here). */
struct kxt_tag {
    uint32_t           magic;    /* KXT_MAGIC */
    uint16_t           api;      /* the KXT_API_VERSION it was built for */
    uint16_t           priority; /* breaks ties between equal matches */
    const char        *name;     /* "NVME" */
    uint16_t           version, revision;
    const kxt_match_t *matches; /* what it is for, ended by an empty entry */

    /* May it have the device (NULL: yes)? Take it over; stop using it;
     * start a request (NULL for an extension that takes none, such as a hub's). */
    bool(KXT_CALL *probe)(const kxt_api_t *api, const device_t *device);
    bool(KXT_CALL *start)(const kxt_api_t *api, device_t *device);
    void(KXT_CALL *stop)(device_t *device);
    void(KXT_CALL *begin_io)(io_request_t *request);
};

#endif
