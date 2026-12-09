/*
 * Bochs VBE (BOCHSVBE.KXT): QEMU's standard VGA and Bochs' graphics card,
 * through the "DISPI" interface (Bochs' vbe.h; QEMU's hw/display/vga.c),
 * docs/display.md.
 *
 * BAR 0 is the card's memory (VRAM); BAR 2 holds its registers: the DISPI
 * registers at 0x500, 16 bits each, and the VGA's I/O ports 0x3C0-0x3DF
 * at 0x400. The card shows any width that is a multiple of 8, at 8, 16 or
 * 32 bits per pixel, from any row of VRAM; at 8 bits the colours come from
 * the VGA's DAC, which takes full 8-bit levels once it is told to.
 */
#include "shared/kxt.h"

#define VENDOR_BOCHS  0x1234 /* QEMU's and Bochs' made-up vendor ID */
#define DEVICE_VGA    0x1111
#define CLASS_DISPLAY 0x03 /* PCI class codes: display controller, VGA-compatible */
#define SUBCLASS_VGA  0x00

#define REGS_SIZE  0x1000
#define DISPI_BASE 0x500 /* DISPI register n at DISPI_BASE + n * 2 */
#define VGA_BASE   0x400 /* VGA port p at VGA_BASE + p - 0x3C0 */

/* DISPI registers (vbe.h, VBE_DISPI_INDEX_*). */
#define INDEX_ID          0
#define INDEX_XRES        1
#define INDEX_YRES        2
#define INDEX_BPP         3
#define INDEX_ENABLE      4
#define INDEX_VIRT_WIDTH  6
#define INDEX_X_OFFSET    8
#define INDEX_Y_OFFSET    9
#define INDEX_VIDEO_64K   10
#define ID_32BPP          0xB0C2 /* the first version with 32 bits per pixel */
#define ID_LAST           0xB0C5
#define ENABLE_ON         0x01
#define ENABLE_GETCAPS    0x02 /* XRES, YRES and BPP read as the largest the card takes */
#define ENABLE_8BIT_DAC   0x20
#define ENABLE_LFB        0x40
#define ENABLE_NOCLEARMEM 0x80

/* The DAC's ports (VGA): the entry to write next, then its red, green and blue. */
#define DAC_WRITE_INDEX 0x3C8
#define DAC_DATA        0x3C9

static const kxt_api_t *api;

/* The card. There is one: a second one is not taken. */
static volatile uint8_t *regs;
static display_t         card;

/* The sizes SHOW DISPLAY and SCREENLIST name as the card's modes: the
 * usual ones of PC screens. The card shows any width that is a multiple
 * of 8 as well (width_step); the KERNAL keeps those that fit. */
static const display_size_t sizes[] = {
    { 320,  200  },
    { 320,  240  },
    { 400,  300  },
    { 512,  384  },
    { 640,  400  },
    { 640,  480  },
    { 800,  600  },
    { 1024, 768  },
    { 1152, 864  },
    { 1280, 720  },
    { 1280, 800  },
    { 1280, 960  },
    { 1280, 1024 },
    { 1440, 900  },
    { 1600, 900  },
    { 1600, 1200 },
    { 1680, 1050 },
    { 1920, 1080 },
    { 1920, 1200 },
    { 2560, 1440 },
    { 2560, 1600 },
};

/**
 * Reads a DISPI register.
 *
 * @param index  INDEX_*
 * @return       its value
 */
static uint16_t dispi_read(uint32_t index) {
    return *(volatile uint16_t *)(regs + DISPI_BASE + index * 2);
}

/**
 * Writes a DISPI register.
 *
 * @param index  INDEX_*
 * @param value  the value
 */
static void dispi_write(uint32_t index, uint16_t value) {
    *(volatile uint16_t *)(regs + DISPI_BASE + index * 2) = value;
}

/**
 * Writes one of the VGA's I/O ports, through BAR 2.
 *
 * @param port   the port, 0x3C0-0x3DF
 * @param value  the byte
 */
static void vga_write(uint32_t port, uint8_t value) {
    regs[VGA_BASE + port - 0x3C0] = value;
}

/**
 * Sets a mode: size and depth with the card off, then on with the linear
 * framebuffer and VRAM kept as it is, then the pitch and the start. Reads
 * everything back: the card rounds what it cannot show.
 *
 * @param m  the mode
 * @return   true if the card shows exactly that
 */
static bool set_mode(const display_mode_t *m) {
    static display_mode_t now; /* the mode set last; all 0 before the first */
    uint32_t              bytes = m->depth / 8;
    uint32_t              row   = (uint32_t)(m->start / m->pitch);
    uint32_t              x     = (uint32_t)(m->start % m->pitch) / bytes;

    /* The same mode from another start (a page flip): only the offsets
     * change, which the card takes at once, without turning off. */
    bool same = now.width == m->width && now.height == m->height && now.depth == m->depth
                && now.pitch == m->pitch;
    now       = *m;
    if (same) {
        dispi_write(INDEX_X_OFFSET, (uint16_t)x);
        dispi_write(INDEX_Y_OFFSET, (uint16_t)row);
        return dispi_read(INDEX_X_OFFSET) == x && dispi_read(INDEX_Y_OFFSET) == row;
    }

    dispi_write(INDEX_ENABLE, 0);
    dispi_write(INDEX_XRES, (uint16_t)m->width);
    dispi_write(INDEX_YRES, (uint16_t)m->height);
    dispi_write(INDEX_BPP, (uint16_t)m->depth);
    dispi_write(INDEX_ENABLE, ENABLE_ON | ENABLE_LFB | ENABLE_NOCLEARMEM | ENABLE_8BIT_DAC);
    dispi_write(INDEX_VIRT_WIDTH, (uint16_t)(m->pitch / bytes));
    dispi_write(INDEX_X_OFFSET, (uint16_t)x);
    dispi_write(INDEX_Y_OFFSET, (uint16_t)row);

    return dispi_read(INDEX_XRES) == m->width && dispi_read(INDEX_YRES) == m->height
           && dispi_read(INDEX_BPP) == m->depth
           && (uint32_t)dispi_read(INDEX_VIRT_WIDTH) * bytes == m->pitch
           && dispi_read(INDEX_X_OFFSET) == x && dispi_read(INDEX_Y_OFFSET) == row;
}

/**
 * Writes palette entries into the DAC, a full byte for each of red, green
 * and blue (the 8-bit DAC is on in every mode set_mode sets).
 *
 * @param first   the first entry
 * @param count   how many
 * @param colours 0x00RRGGBB each
 * @return        false if the entries run past 255
 */
static bool set_palette(uint64_t first, uint64_t count, const uint32_t *colours) {
    if (first + count > 256) {
        return false;
    }

    /* The DAC moves to the next entry after every third byte. */
    vga_write(DAC_WRITE_INDEX, (uint8_t)first);
    for (uint64_t i = 0; i < count; i++) {
        vga_write(DAC_DATA, (uint8_t)(colours[i] >> 16));
        vga_write(DAC_DATA, (uint8_t)(colours[i] >> 8));
        vga_write(DAC_DATA, (uint8_t)colours[i]);
    }
    return true;
}

/**
 * Serves a request: a mode to set or palette entries to write. Done at
 * once; the card has nothing to wait for.
 *
 * @param request  the request
 */
static KXT_CALL void begin_io(io_request_t *request) {
    bool ok;
    switch (request->command) {
    case CMD_DISPLAY_SET_MODE:
        ok = set_mode(request->data);
        break;
    case CMD_DISPLAY_PALETTE:
        ok = set_palette(request->offset, request->length, request->data);
        break;
    default:
        request->error = IO_NO_COMMAND;
        api->reply(request);
        return;
    }
    request->error = ok ? IO_OK : IO_FAILED;
    api->reply(request);
}

/**
 * Asks the card for the largest mode it takes. Leaves the mode as it was:
 * the card is on, so the ENABLE write does not set a mode.
 */
static void read_maxima(void) {
    uint16_t enable = dispi_read(INDEX_ENABLE);
    dispi_write(INDEX_ENABLE, enable | ENABLE_GETCAPS);
    card.max_width  = dispi_read(INDEX_XRES);
    card.max_height = dispi_read(INDEX_YRES);
    dispi_write(INDEX_ENABLE, enable);
}

/**
 * Whether the card is a VGA. QEMU's bochs-display has the same IDs but is
 * not one (subclass 80h, "other"): it has no DAC for an 8-bit palette, so
 * it is left to the firmware's screen. A match entry cannot say subclass
 * 0, which means "any" there.
 *
 * @param kernal  the extension API
 * @param device  the card
 * @return        true for a VGA-compatible card
 */
static KXT_CALL bool probe(const kxt_api_t *kernal, const device_t *device) {
    (void)kernal;
    return device->subclass == SUBCLASS_VGA;
}

/**
 * Takes the card: finds its memory and registers, checks the interface's
 * version, and hands the card to the KERNAL, which shows its screen on it.
 *
 * @param kernal  the extension API
 * @param device  the card
 * @return        false if it is not a card this extension knows, or the
 *                KERNAL keeps its screen where it is
 */
static KXT_CALL bool start(const kxt_api_t *kernal, device_t *device) {
    api = kernal;
    if (regs) {
        return false;
    }

    uint64_t vram = api->pci_bar(device, 0), mmio = api->pci_bar(device, 2);
    if (!vram || !mmio) {
        return false; /* an old card without the register BAR */
    }
    api->pci_enable(device);
    regs        = api->map_registers(mmio, REGS_SIZE);
    uint16_t id = regs ? dispi_read(INDEX_ID) : 0;
    if (id < ID_32BPP || id > ID_LAST) {
        return false;
    }

    /* A start may be at most as many rows in as the tallest mode (QEMU
     * keeps Y_OFFSET within VBE_DISPI_MAX_YRES). */
    card.vram_phys  = vram;
    card.vram_size  = (uint64_t)dispi_read(INDEX_VIDEO_64K) * 65536;
    card.width_step = 8;
    read_maxima();
    card.max_start_rows = card.max_height;

    /* What SHOW DISPLAY and SCREENLIST tell about it. */
    card.model      = "QEMU STANDARD VGA";
    card.depths     = DISPLAY_DEPTH_8 | DISPLAY_DEPTH_16 | DISPLAY_DEPTH_32;
    card.sizes      = sizes;
    card.size_count = sizeof sizes / sizeof sizes[0];
    return api->display_add(device, &card);
}

/* What it is for: the card by its IDs (probe checks it is a VGA). */
static const kxt_match_t matches[] = {
    { .bus        = DEVICE_PCI,
     .vendor     = VENDOR_BOCHS,
     .product    = DEVICE_VGA,
     .class_code = CLASS_DISPLAY },
    { 0 },
};

/* The tag: the file's ELF entry point points here (build.ps1 links with -e kxt_tag). */
const kxt_tag_t kxt_tag = {
    .magic    = KXT_MAGIC,
    .api      = KXT_API_VERSION,
    .name     = "BOCHSVBE",
    .version  = 1,
    .revision = 0,
    .matches  = matches,
    .probe    = probe,
    .start    = start,
    .begin_io = begin_io,
};
