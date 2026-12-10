/*
 * Intel HD Audio (HDAUDIO.KXT): the sound hardware of nearly every PC since
 * 2005 (Intel's High Definition Audio Specification, revision 1.0a).
 *
 * The controller on the PCI bus moves sound between memory and a codec, the
 * chip with the actual converters. A codec is a set of widgets wired to each
 * other: converters (DACs), mixers, selectors, and pins, the sockets and
 * speakers. The wiring differs from PC to PC, so start asks the codec for
 * it: from each pin that has a line out, a speaker or headphones on it, it
 * looks for a way back to a DAC, and opens it.
 *
 * All the DACs found play one stream: a ring of samples in memory that the
 * controller goes round for good. The KERNAL writes the samples, just ahead
 * of where the controller is (src/drivers/sound/sound.c).
 */
#include "shared/kxt.h"
#include "lib/lib.h"

#define PAGE 4096

/* PCI class of a HD Audio controller: multimedia, HD Audio. */
#define CLASS_MULTIMEDIA 0x04
#define SUBCLASS_HDAUDIO 0x03
#define VENDOR_INTEL     0x8086
#define PCI_TCSEL        0x44 /* Intel's: the traffic class in bits 0-2 */

/* Controller registers (spec, 3.3). */
#define REG_GCAP     0x00 /* 16 bits: capabilities */
#define REG_GCTL     0x08 /* 32 */
#define REG_STATESTS 0x0E /* 16: a bit for each codec there is */
#define REG_INTCTL   0x20 /* 32 */
#define REG_CORBBASE 0x40 /* 64: the commands' ring */
#define REG_CORBWP   0x48 /* 16 */
#define REG_CORBRP   0x4A /* 16 */
#define REG_CORBCTL  0x4C /* 8 */
#define REG_CORBSIZE 0x4E /* 8 */
#define REG_RIRBBASE 0x50 /* 64: the answers' ring */
#define REG_RIRBWP   0x58 /* 16 */
#define REG_RINTCNT  0x5A /* 16 */
#define REG_RIRBCTL  0x5C /* 8 */
#define REG_RIRBSTS  0x5D /* 8 */
#define REG_RIRBSIZE 0x5E /* 8 */
#define REG_STREAMS  0x80 /* the streams' registers, inputs first */
#define STREAM_SIZE  0x20
#define REGS_SIZE    0x4000

#define GCAP_64BIT    0x0001
#define GCTL_RUNNING  0x00000001 /* 0: in reset */
#define CORBRP_RESET  0x8000
#define RIRBWP_RESET  0x8000
#define CORBCTL_RUN   0x02
#define RIRBCTL_FLAGS 0x03 /* run, and note answers in RIRBSTS */
#define RIRBSTS_ALL   0x05
#define RING_256      0x02 /* 256 entries */

/* A stream's registers (spec, 3.3.35 and on). */
#define SD_CTL  0x00 /* 32: control; the status is its top byte */
#define SD_LPIB 0x04 /* 32: the byte being played */
#define SD_CBL  0x08 /* 32: the ring's size in bytes */
#define SD_LVI  0x0C /* 16: the last entry of the list */
#define SD_FMT  0x12 /* 16 */
#define SD_BDPL 0x18 /* 64: the list */

#define SD_RESET     0x00000001
#define SD_RUN       0x00000002
#define STREAM       1u /* the stream's number, which the DACs are told */
#define STREAM_SHIFT 20
#define FORMAT       0x0011 /* 48 kHz, 16 bits, 2 channels (spec, 3.7.1) */

/* Commands to a widget ("verbs", spec, 7.3.3): 12 bits with 8 of data... */
#define VERB_GET_PARAMETER   0xF00
#define VERB_GET_CONNECTIONS 0xF02
#define VERB_GET_CONFIG      0xF1C
#define VERB_SELECT          0x701
#define VERB_POWER           0x705
#define VERB_STREAM          0x706
#define VERB_PIN_CONTROL     0x707
#define VERB_EAPD            0x70C
/* ... or 4 bits with 16. */
#define VERB_SET_FORMAT 0x2
#define VERB_SET_AMP    0x3

/* Parameters (spec, 7.3.4). */
#define PARAM_NODES       0x04
#define PARAM_GROUP_TYPE  0x05
#define PARAM_CAPS        0x09
#define PARAM_PIN_CAPS    0x0C
#define PARAM_IN_AMP      0x0D
#define PARAM_CONNECTIONS 0x0E
#define PARAM_OUT_AMP     0x12
#define GROUP_AUDIO       0x01

/* A widget's capabilities. */
#define CAPS_IN_AMP      0x002
#define CAPS_OUT_AMP     0x004
#define CAPS_OWN_AMP     0x008 /* its amplifiers differ from the group's */
#define CAPS_CONNECTIONS 0x100
#define CAPS_DIGITAL     0x200
#define CAPS_TYPE(caps)  (((caps) >> 20) & 0xF)

enum {
    TYPE_DAC,
    TYPE_ADC,
    TYPE_MIXER,
    TYPE_SELECTOR,
    TYPE_PIN
};

#define PIN_CAPS_OUTPUT 0x00000010
#define PIN_CAPS_EAPD   0x00010000 /* it can switch an amplifier outside the codec */
#define PIN_OUT         0x40
#define PIN_HEADPHONES  0x80
#define EAPD_ON         0x02

/* What a pin's configuration says is on it. */
#define CONFIG_NOTHING(config) ((config) >> 30 == 1)
#define CONFIG_DEVICE(config)  (((config) >> 20) & 0xF)

enum {
    ON_LINE_OUT,
    ON_SPEAKER,
    ON_HEADPHONES
};

/* An amplifier's setting: which, both channels, and not muted. */
#define AMP_OUTPUT    0xB000
#define AMP_INPUT     0x7000
#define AMP_INDEX(i)  ((i) << 8)
#define AMP_GAIN_MASK 0x7F

#define MAX_CODECS      15
#define MAX_WIDGETS     256
#define MAX_CONNECTIONS 32
#define MAX_PATH        8 /* widgets from a pin to its DAC */

/* The memory the controller uses: the two command rings in one page, the
 * stream's list in the next, then the samples. */
#define RIRB_OFFSET  0x800
#define LIST_OFFSET  PAGE
#define RING_OFFSET  (2 * PAGE)
#define RING_PAGES   8
#define FRAME_SIZE   4 /* bytes: two samples */
#define RING_SIZE    (RING_PAGES * PAGE)
#define MEMORY_PAGES (2 + RING_PAGES)

/* An entry of the stream's list: a piece of the ring. */
typedef struct {
    uint64_t address;
    uint32_t length;
    uint32_t flags; /* 1: interrupt when played */
} piece_t;

/* A way from a pin to a DAC: the widgets, and at each the input to take. */
typedef struct {
    uint8_t  node[MAX_PATH], input[MAX_PATH];
    uint32_t length;
    bool     seen[MAX_WIDGETS]; /* looked at already */
} path_t;

static const kxt_api_t *api;

/* The controller. There is one: a second one is not taken. */
static bool               taken;
static volatile uint8_t  *regs;
static uint64_t           memory; /* physical */
static volatile uint32_t *corb;
static volatile uint64_t *rirb;
static uint8_t            answered; /* the last entry of rirb read */
static bool               silent;   /* a codec did not answer: ask no more */
static uint32_t           stream;   /* offset of the stream's registers */
static uint32_t           codec;    /* the codec's address */
static uint32_t           group;    /* its audio function group */
static sound_t            card;

/* ---- Registers ---------------------------------------------------------- */

/**
 * Reads a 32-bit register.
 *
 * @param offset  REG_*
 * @return        its value
 */
static uint32_t read32(uint32_t offset) {
    return *(volatile uint32_t *)(regs + offset);
}

/**
 * Reads a 16-bit register.
 *
 * @param offset  REG_*
 * @return        its value
 */
static uint16_t read16(uint32_t offset) {
    return *(volatile uint16_t *)(regs + offset);
}

/**
 * Writes a 32-bit register.
 *
 * @param offset  REG_*
 * @param value   the value
 */
static void write32(uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(regs + offset) = value;
}

/**
 * Writes a 16-bit register.
 *
 * @param offset  REG_*
 * @param value   the value
 */
static void write16(uint32_t offset, uint16_t value) {
    *(volatile uint16_t *)(regs + offset) = value;
}

/**
 * Writes an address to a pair of 32-bit registers.
 *
 * @param offset   the lower one
 * @param address  the address
 */
static void write_address(uint32_t offset, uint64_t address) {
    write32(offset, (uint32_t)address);
    write32(offset + 4, (uint32_t)(address >> 32));
}

/**
 * Waits for bits of a 32-bit register, a few ticks at most.
 *
 * @param offset  REG_*
 * @param mask    the bits
 * @param value   what they should become
 * @return        false if they did not
 */
static bool wait_for(uint32_t offset, uint32_t mask, uint32_t value) {
    uint64_t end = api->ticks() + 6;
    while ((read32(offset) & mask) != value) {
        if (api->ticks() > end) {
            return false;
        }
    }
    return true;
}

/* ---- Talking to the codec ----------------------------------------------- */

/**
 * Sends a command to the codec and waits for its answer.
 *
 * @param node     the widget
 * @param command  the verb and its data
 * @return         the answer, or 0 if none came
 */
static uint32_t send(uint32_t node, uint32_t command) {
    if (silent) {
        return 0;
    }

    uint16_t at = (uint16_t)((read16(REG_CORBWP) + 1) & 0xFF);
    corb[at]    = codec << 28 | node << 20 | command;
    write16(REG_CORBWP, at);

    /* The controller writes the answer behind the last one. */
    uint64_t end = api->ticks() + KXT_TICKS_HZ / 4;
    while ((read16(REG_RIRBWP) & 0xFF) == answered) {
        if (api->ticks() > end) {
            silent = true;
            return 0;
        }
    }

    /* Having taken it, let the controller go on. */
    answered          = (uint8_t)(answered + 1);
    uint32_t answer   = (uint32_t)rirb[answered];
    regs[REG_RIRBSTS] = RIRBSTS_ALL;
    return answer;
}

/**
 * Sends a command with 8 bits of data.
 *
 * @param node  the widget
 * @param verb  VERB_*
 * @param data  the data
 * @return      the answer
 */
static uint32_t verb(uint32_t node, uint32_t verb, uint32_t data) {
    return send(node, verb << 8 | data);
}

/**
 * Reads one of a widget's parameters.
 *
 * @param node   the widget
 * @param which  PARAM_*
 * @return       its value
 */
static uint32_t parameter(uint32_t node, uint32_t which) {
    return verb(node, VERB_GET_PARAMETER, which);
}

/**
 * Takes the controller out of reset, with the codecs awake.
 *
 * @return  false if it does not react, or there is no codec
 */
static bool reset_controller(void) {
    write32(REG_GCTL, 0);
    if (!wait_for(REG_GCTL, GCTL_RUNNING, 0)) {
        return false;
    }
    api->delay_ms(1);

    /* The codecs report themselves within 521 microseconds (spec, 4.3). */
    write32(REG_GCTL, GCTL_RUNNING);
    if (!wait_for(REG_GCTL, GCTL_RUNNING, GCTL_RUNNING)) {
        return false;
    }
    api->delay_ms(1);
    write32(REG_INTCTL, 0);
    return read16(REG_STATESTS) != 0;
}

/**
 * Sets up the rings for commands and answers (spec, 4.4).
 */
static void start_rings(void) {
    uint8_t *p         = api->phys_to_virt(memory);
    corb               = (volatile uint32_t *)p;
    rirb               = (volatile uint64_t *)(p + RIRB_OFFSET);
    regs[REG_CORBCTL]  = 0;
    regs[REG_RIRBCTL]  = 0;
    regs[REG_CORBSIZE] = RING_256;
    regs[REG_RIRBSIZE] = RING_256;
    write_address(REG_CORBBASE, memory);
    write_address(REG_RIRBBASE, memory + RIRB_OFFSET);

    /* Both from the start. Some controllers show the reset bit of CORBRP
     * until it is cleared, others never: give it a moment either way. */
    write16(REG_CORBWP, 0);
    write16(REG_CORBRP, CORBRP_RESET);
    api->delay_ms(1);
    write16(REG_CORBRP, 0);
    write16(REG_RIRBWP, RIRBWP_RESET);
    write16(REG_RINTCNT, 1);
    answered = 0;
    silent   = false;

    regs[REG_CORBCTL] = CORBCTL_RUN;
    regs[REG_RIRBCTL] = RIRBCTL_FLAGS;
}

/* ---- The codec's wiring -------------------------------------------------- */

/**
 * Lists the widgets a widget can take its sound from.
 *
 * @param node  the widget
 * @param list  receives them, MAX_CONNECTIONS at most
 * @return      how many
 */
static uint32_t connections(uint32_t node, uint8_t *list) {
    uint32_t length = parameter(node, PARAM_CONNECTIONS);
    uint32_t bits   = (length & 0x80) ? 16 : 8; /* an entry's */
    uint32_t top    = 1u << (bits - 1);
    uint32_t count = 0, before = 0;

    for (uint32_t i = 0; i < (length & 0x7F); i++) {
        uint32_t per   = 32 / bits;
        uint32_t four  = verb(node, VERB_GET_CONNECTIONS, i / per * per);
        uint32_t entry = four >> (i % per * bits) & (top * 2 - 1);
        uint32_t last  = entry & (top - 1);

        /* With its top bit set: all from the one after the last to this. */
        for (uint32_t n = (entry & top) ? before + 1 : last; n <= last; n++) {
            if (count < MAX_CONNECTIONS) {
                list[count++] = (uint8_t)n;
            }
        }
        before = last;
    }
    return count;
}

/**
 * Looks for a way from a widget to a DAC, and adds it to a path.
 *
 * @param node  the widget
 * @param path  the path; left as it was if there is none
 * @return      whether there is one
 */
static bool find_dac(uint8_t node, path_t *path) {
    uint32_t caps = parameter(node, PARAM_CAPS);
    if (path->seen[node] || path->length == MAX_PATH || caps & CAPS_DIGITAL) {
        return false;
    }

    path->seen[node]            = true;
    path->node[path->length]    = node;
    path->input[path->length++] = 0;
    if (CAPS_TYPE(caps) == TYPE_DAC) {
        return true;
    }

    /* Through its inputs, except back out of another pin, or a recording. */
    uint8_t  list[MAX_CONNECTIONS];
    uint32_t at    = path->length - 1;
    bool     on    = caps & CAPS_CONNECTIONS && CAPS_TYPE(caps) != TYPE_ADC
                     && (CAPS_TYPE(caps) != TYPE_PIN || at == 0);
    uint32_t count = on ? connections(node, list) : 0;
    for (uint32_t i = 0; i < count; i++) {
        path->input[at] = (uint8_t)i;
        if (find_dac(list[i], path)) {
            return true;
        }
    }
    path->length--;
    return false;
}

/**
 * Turns a widget's amplifier on, at the level that changes nothing (0 dB).
 *
 * @param node   the widget
 * @param caps   its capabilities
 * @param which  AMP_OUTPUT, or AMP_INPUT with the input (AMP_INDEX)
 */
static void open_amplifier(uint32_t node, uint32_t caps, uint32_t which) {
    uint32_t owner = (caps & CAPS_OWN_AMP) ? node : group;
    bool     out   = (which & 0x8000) != 0;
    uint32_t gain  = parameter(owner, out ? PARAM_OUT_AMP : PARAM_IN_AMP) & AMP_GAIN_MASK;
    send(node, VERB_SET_AMP << 16 | which | gain);
}

/**
 * Lets sound through a widget on a path: on, with the right input, its
 * amplifiers open.
 *
 * @param node   the widget
 * @param input  which input the sound comes from
 */
static void open_widget(uint32_t node, uint32_t input) {
    uint32_t caps = parameter(node, PARAM_CAPS), type = CAPS_TYPE(caps);
    verb(node, VERB_POWER, 0);

    if (type == TYPE_SELECTOR || type == TYPE_PIN) {
        verb(node, VERB_SELECT, input); /* ignored where there is one input */
    }
    if (type != TYPE_DAC && type != TYPE_PIN && caps & CAPS_IN_AMP) {
        open_amplifier(node, caps, AMP_INPUT | AMP_INDEX(input));
    }
    if (caps & CAPS_OUT_AMP) {
        open_amplifier(node, caps, AMP_OUTPUT);
    }
    if (type == TYPE_DAC) {
        send(node, VERB_SET_FORMAT << 16 | FORMAT);
        verb(node, VERB_STREAM, STREAM << 4);
    }
}

/**
 * Makes a pin play the stream, if it is one to play sound on.
 *
 * @param pin   the widget
 * @param caps  its capabilities
 * @return      whether it does
 */
static bool open_pin(uint8_t pin, uint32_t caps) {
    if (CAPS_TYPE(caps) != TYPE_PIN || caps & CAPS_DIGITAL) {
        return false;
    }
    uint32_t config = verb(pin, VERB_GET_CONFIG, 0), device = CONFIG_DEVICE(config);
    uint32_t pin_caps = parameter(pin, PARAM_PIN_CAPS);
    if (CONFIG_NOTHING(config) || device > ON_HEADPHONES || !(pin_caps & PIN_CAPS_OUTPUT)) {
        return false;
    }

    static path_t path;
    memset(&path, 0, sizeof path);
    if (!find_dac(pin, &path)) {
        return false;
    }
    for (uint32_t i = 0; i < path.length; i++) {
        open_widget(path.node[i], path.input[i]);
    }

    verb(pin, VERB_PIN_CONTROL, PIN_OUT | (device == ON_HEADPHONES ? PIN_HEADPHONES : 0));
    if (pin_caps & PIN_CAPS_EAPD) {
        verb(pin, VERB_EAPD, EAPD_ON);
    }
    return true;
}

/**
 * Makes all the pins of a function group play the stream.
 *
 * @param node  the group
 * @return      whether there are any
 */
static bool open_group(uint32_t node) {
    if ((parameter(node, PARAM_GROUP_TYPE) & 0xFF) != GROUP_AUDIO) {
        return false;
    }
    group = node;
    verb(node, VERB_POWER, 0);
    api->delay_ms(10);

    uint32_t nodes = parameter(node, PARAM_NODES);
    uint32_t first = nodes >> 16 & 0xFF, count = nodes & 0xFF;
    bool     any = false;
    for (uint32_t i = first; i < first + count && i < MAX_WIDGETS; i++) {
        any = open_pin((uint8_t)i, parameter(i, PARAM_CAPS)) || any;
    }
    return any;
}

/**
 * Finds the first codec that has somewhere to play sound, and makes it
 * play the stream.
 *
 * @return  whether there is one: a graphics card's, for HDMI, has none
 */
static bool open_codec(void) {
    uint32_t there = read16(REG_STATESTS);
    for (codec = 0; codec < MAX_CODECS; codec++) {
        if (!(there & 1u << codec)) {
            continue;
        }

        uint32_t nodes = parameter(0, PARAM_NODES);
        uint32_t first = nodes >> 16 & 0xFF, count = nodes & 0xFF;
        for (uint32_t i = first; i < first + count; i++) {
            if (open_group(i)) {
                return true;
            }
        }
    }
    return false;
}

/* ---- The stream ---------------------------------------------------------- */

/**
 * Starts the stream: the controller plays the ring, silent as yet, round
 * and round (spec, 4.5).
 */
static void start_stream(void) {
    uint32_t inputs = read16(REG_GCAP) >> 8 & 0xF;
    stream          = REG_STREAMS + inputs * STREAM_SIZE;

    /* Not every controller shows the reset bit: go on after a while. */
    write32(stream + SD_CTL, SD_RESET);
    wait_for(stream + SD_CTL, SD_RESET, SD_RESET);
    write32(stream + SD_CTL, 0);
    wait_for(stream + SD_CTL, SD_RESET, 0);

    /* The list has at least two pieces: the ring's halves. */
    piece_t *list = (piece_t *)((uint8_t *)api->phys_to_virt(memory) + LIST_OFFSET);
    for (uint32_t i = 0; i < 2; i++) {
        list[i] = (piece_t){ memory + RING_OFFSET + i * (RING_SIZE / 2), RING_SIZE / 2, 0 };
    }
    write_address(stream + SD_BDPL, memory + LIST_OFFSET);
    write32(stream + SD_CBL, RING_SIZE);
    write16(stream + SD_LVI, 1);
    write16(stream + SD_FMT, FORMAT);
    write32(stream + SD_CTL, STREAM << STREAM_SHIFT | SD_RUN);
}

/**
 * Where in the ring the controller is.
 *
 * @return  the frame it plays
 */
static KXT_CALL uint32_t position(void) {
    return read32(stream + SD_LPIB) / FRAME_SIZE % (RING_SIZE / FRAME_SIZE);
}

/**
 * Gets the controller going and its sound to the outside.
 *
 * @param device  the controller
 * @return        false if there is nowhere to play sound on
 */
static bool start_controller(device_t *device) {
    bool high = (memory + MEMORY_PAGES * PAGE) >> 32 != 0;
    if (!reset_controller() || (high && !(read16(REG_GCAP) & GCAP_64BIT))) {
        return false;
    }
    start_rings();
    if (!open_codec()) {
        return false;
    }
    start_stream();

    card.buffer   = (int16_t *)((uint8_t *)api->phys_to_virt(memory) + RING_OFFSET);
    card.frames   = RING_SIZE / FRAME_SIZE;
    card.position = position;
    return api->sound_add(device, &card);
}

/**
 * Takes the controller, if sound can be heard from it.
 *
 * @param kernal  the extension API
 * @param device  the controller
 * @return        false if not, or there is one already
 */
static KXT_CALL bool start(const kxt_api_t *kernal, device_t *device) {
    api           = kernal;
    uint64_t mmio = taken ? 0 : api->pci_bar(device, 0);
    if (!mmio) {
        return false;
    }
    api->pci_enable(device);
    regs   = api->map_registers(mmio, REGS_SIZE);
    memory = regs ? api->page_alloc(MEMORY_PAGES) : 0;
    if (!memory) {
        return false;
    }

    /* Intel's own: in traffic class 0, as its other memory accesses. */
    if (device->vendor == VENDOR_INTEL) {
        api->pci_write32(device, PCI_TCSEL, api->pci_read32(device, PCI_TCSEL) & ~7u);
    }

    taken = start_controller(device);
    if (!taken) {
        write32(REG_GCTL, 0); /* in reset it leaves the memory alone */
        if (wait_for(REG_GCTL, GCTL_RUNNING, 0)) {
            api->page_free(memory, MEMORY_PAGES);
        }
    }
    return taken;
}

static const kxt_match_t matches[] = {
    { .bus = DEVICE_PCI, .class_code = CLASS_MULTIMEDIA, .subclass = SUBCLASS_HDAUDIO },
    { 0 },
};

/* The tag: the file's ELF entry point points here (build.ps1 links with -e kxt_tag). */
const kxt_tag_t kxt_tag = {
    .magic    = KXT_MAGIC,
    .api      = KXT_API_VERSION,
    .name     = "HDAUDIO",
    .version  = 1,
    .revision = 0,
    .matches  = matches,
    .start    = start,
};
