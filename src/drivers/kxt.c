#include "drivers/kxt.h"
#include "drivers/pci.h"
#include "lib/lib.h"

#define MAX_EXTENSIONS 32
#define MAX_DEVICES    128

/* How much a match entry's fields weigh: a vendor and product name one
 * piece of hardware, a class a whole kind. */
#define WEIGHT_VENDOR   16
#define WEIGHT_PRODUCT  16
#define WEIGHT_CLASS    4
#define WEIGHT_SUBCLASS 2
#define WEIGHT_PROG_IF  1

static const kxt_api_t *api; /* what extensions get in probe and start */
static kxt_extension_t  extensions[MAX_EXTENSIONS];
static size_t           extension_total;
static device_t         devices[MAX_DEVICES];
static size_t           device_total;

/**
 * Whether one tag is a newer edition of an extension than another: a higher
 * version, or the same version with a higher revision.
 *
 * @param a  one tag
 * @param b  the other, with the same name
 * @return   true if a is newer than b
 */
static bool newer(const kxt_tag_t *a, const kxt_tag_t *b) {
    return a->version != b->version ? a->version > b->version : a->revision > b->revision;
}

/**
 * Checks a tag before the extension is taken in.
 *
 * @param tag  the tag
 * @return     NULL if it is usable, or why not
 */
static const char *check_tag(const kxt_tag_t *tag) {
    if (tag->magic != KXT_MAGIC) {
        return "NOT AN EXTENSION";
    }
    if (tag->api > KXT_API_VERSION) {
        return "NEEDS A NEWER KERNAL";
    }
    if (!tag->name || !tag->matches || !tag->start) {
        return "INCOMPLETE TAG";
    }
    return NULL;
}

/**
 * Takes in an extension. One with the name of a known extension replaces it if
 * it is newer, as a newer library in the Amiga's LIBS: replaced the one in
 * ROM, and is left out if not.
 *
 * @param tag   its tag
 * @param base  where its image starts in memory; 0 for one in the KERNAL
 * @param size  the image's size in bytes
 * @return      NULL if it was taken in or an equal or newer one is known,
 *              else why it was refused
 */
const char *kxt_register(const kxt_tag_t *tag, uint64_t base, uint64_t size) {
    const char *error = check_tag(tag);
    if (error) {
        return error;
    }

    /* The same extension: keep the newer one. */
    kxt_extension_t entry = { tag, base, size };
    for (size_t i = 0; i < extension_total; i++) {
        if (strcmp(extensions[i].tag->name, tag->name) == 0) {
            if (newer(tag, extensions[i].tag)) {
                extensions[i] = entry;
            }
            return NULL;
        }
    }

    if (extension_total == MAX_EXTENSIONS) {
        return "TOO MANY EXTENSIONS";
    }
    extensions[extension_total++] = entry;
    return NULL;
}

/**
 * Whether a match entry's class fields fit a class triple.
 *
 * @param m         the match entry
 * @param triple    class, subclass and programming interface (or protocol)
 * @return          true if every field given is equal
 */
static bool class_fits(const kxt_match_t *m, const uint8_t triple[3]) {
    return (!m->class_code || m->class_code == triple[0])
           && (!m->subclass || m->subclass == triple[1])
           && (!m->prog_if || m->prog_if == triple[2]);
}

/**
 * Whether a match entry's class fields fit a device: its own class, or for
 * a USB device the class of any of its interfaces (a keyboard may be the
 * second interface of a device).
 *
 * @param m       the match entry
 * @param device  the device
 * @return        true if they fit
 */
static bool class_matches(const kxt_match_t *m, const device_t *device) {
    uint8_t own[3] = { device->class_code, device->subclass, device->prog_if };
    if (class_fits(m, own)) {
        return true;
    }
    for (uint8_t i = 0; i < device->interface_count; i++) {
        if (class_fits(m, device->interfaces[i])) {
            return true;
        }
    }
    return false;
}

/**
 * How well a match entry fits a device: the more fields it gives, the more
 * specific it is.
 *
 * @param m       the match entry
 * @param device  the device
 * @return        its weight, or -1 if it does not fit
 */
static int match_score(const kxt_match_t *m, const device_t *device) {
    if (m->bus != device->bus || (m->vendor && m->vendor != device->vendor)
        || (m->product && m->product != device->product) || !class_matches(m, device)) {
        return -1;
    }
    return (m->vendor ? WEIGHT_VENDOR : 0) + (m->product ? WEIGHT_PRODUCT : 0)
           + (m->class_code ? WEIGHT_CLASS : 0) + (m->subclass ? WEIGHT_SUBCLASS : 0)
           + (m->prog_if ? WEIGHT_PROG_IF : 0);
}

/**
 * How well an extension fits a device: its best match entry.
 *
 * @param tag     the extension's tag
 * @param device  the device
 * @return        the weight, or -1 if no entry fits
 */
static int extension_score(const kxt_tag_t *tag, const device_t *device) {
    int best = -1;
    for (const kxt_match_t *m = tag->matches; m->bus; m++) {
        int score = match_score(m, device);
        best      = score > best ? score : best;
    }
    return best;
}

/**
 * Whether one extension comes before another for a device: the better match,
 * then the higher priority, then the newer one.
 *
 * @param a        one extension's tag
 * @param a_score  its match weight
 * @param b        the other's tag
 * @param b_score  its match weight
 * @return         true if a comes first
 */
static bool ranks_before(const kxt_tag_t *a, int a_score, const kxt_tag_t *b, int b_score) {
    if (a_score != b_score) {
        return a_score > b_score;
    }
    if (a->priority != b->priority) {
        return a->priority > b->priority;
    }
    return newer(a, b);
}

/**
 * The best extension for a device that has not been tried yet.
 *
 * @param device  the device
 * @param tried   which extensions were tried, by number
 * @return        the extension's number, or -1 if none is left that fits
 */
static int best_driver(const device_t *device, const bool tried[MAX_EXTENSIONS]) {
    int best = -1, best_score = -1;
    for (size_t i = 0; i < extension_total; i++) {
        int score = tried[i] ? -1 : extension_score(extensions[i].tag, device);
        if (score >= 0
            && (best < 0
                || ranks_before(extensions[i].tag, score, extensions[best].tag, best_score))) {
            best       = (int)i;
            best_score = score;
        }
    }
    return best;
}

/**
 * Offers a device to the extensions that fit it, best first, until one takes
 * it: probe may decline after looking, start takes it over. A device no
 * extension takes stays listed without one. The extension is set while start
 * runs: a USB host controller's devices send their requests through it
 * before its start is done.
 *
 * @param device  a listed device without an extension
 */
void kxt_bind(device_t *device) {
    bool tried[MAX_EXTENSIONS] = { false };

    while (!device->extension) {
        int i = best_driver(device, tried);
        if (i < 0) {
            return;
        }
        const kxt_tag_t *tag = extensions[i].tag;
        tried[i]             = true;
        if (tag->probe && !tag->probe(api, device)) {
            continue;
        }
        device->extension = tag;
        if (!tag->start(api, device)) {
            device->extension      = NULL;
            device->extension_data = NULL;
        }
    }
}

/**
 * Adds a device to the list, without an extension yet.
 *
 * @param device  what the device is; copied
 * @return        the listed device, or NULL if the list is full
 */
device_t *kxt_device_add(const device_t *device) {
    if (device_total == MAX_DEVICES) {
        return NULL;
    }
    device_t *listed       = &devices[device_total++];
    *listed                = *device;
    listed->extension      = NULL;
    listed->extension_data = NULL;
    return listed;
}

/**
 * Writes a byte as two hex digits.
 *
 * @param out    where to write them
 * @param value  the byte
 * @return       just past them
 */
static char *put_hex2(char *out, uint8_t value) {
    static const char digits[] = "0123456789ABCDEF";
    *out++                     = digits[value >> 4];
    *out++                     = digits[value & 0xF];
    return out;
}

/**
 * Lists a PCI device (pci_enumerate callback). Its ID is where it sits,
 * such as "PCI 00:1F.2": PCI devices have no serial number.
 *
 * @param pci      the device
 * @param context  unused
 */
static void add_pci(const pci_device_t *pci, void *context) {
    (void)context;
    device_t d = { .bus        = DEVICE_PCI,
                   .vendor     = pci->vendor,
                   .product    = pci->device,
                   .class_code = pci->class_code,
                   .subclass   = pci->subclass,
                   .prog_if    = pci->prog_if,
                   .pci_bus    = pci->bus,
                   .pci_dev    = pci->dev,
                   .pci_fn     = pci->fn };

    char *p = d.id;
    memcpy(p, "PCI ", 4);
    p    = put_hex2(p + 4, pci->bus);
    *p++ = ':';
    p    = put_hex2(p, pci->dev);
    *p++ = '.';
    *p++ = (char)('0' + pci->fn);
    *p   = '\0';
    kxt_device_add(&d);
}

/**
 * Lists the PCI devices and offers each to the extensions registered so far.
 * A USB host controller's extension adds the devices on its ports while it
 * starts, and they are offered as they come.
 *
 * @param kernal_api  the KERNAL's entry points, for the extensions' probe and
 *                    start (the KERNAL's table: extensions sit below it)
 */
void kxt_start(const kxt_api_t *kernal_api) {
    api = kernal_api;
    pci_enumerate(add_pci, NULL);

    size_t pci_total = device_total;
    for (size_t i = 0; i < pci_total; i++) {
        kxt_bind(&devices[i]);
    }
}

/**
 * The number of devices listed.
 *
 * @return  the count
 */
size_t kxt_device_count(void) {
    return device_total;
}

/**
 * A listed device, in the order they were found.
 *
 * @param index  its number, from 0
 * @return       the device, or NULL past the last
 */
device_t *kxt_device_get(size_t index) {
    return index < device_total ? &devices[index] : NULL;
}

/**
 * The number of extensions known.
 *
 * @return  the count
 */
size_t kxt_extension_count(void) {
    return extension_total;
}

/**
 * A known extension.
 *
 * @param index  its number, from 0
 * @return       the extension, or NULL past the last
 */
const kxt_extension_t *kxt_extension_get(size_t index) {
    return index < extension_total ? &extensions[index] : NULL;
}

/**
 * The extension whose image holds an address: for the panic screen, to name
 * the extension a crash happened in.
 *
 * @param address  a code address
 * @return         the extension, or NULL if no extension file holds it
 */
const kxt_extension_t *kxt_extension_at(uint64_t address) {
    for (size_t i = 0; i < extension_total; i++) {
        if (extensions[i].size && address - extensions[i].base < extensions[i].size) {
            return &extensions[i];
        }
    }
    return NULL;
}

/**
 * Hands a request to the extension of its device. A USB command for a USB
 * device goes to the host controller the device is on, with the host's
 * handle for the device as the unit. Without an extension the request is
 * replied to at once, with IO_NO_EXTENSION; an extension that takes no requests
 * (no begin_io) gives IO_NO_COMMAND.
 *
 * @param request  the request; done, error and actual are reset
 */
void kxt_begin_io(io_request_t *request) {
    request->done   = false;
    request->error  = IO_OK;
    request->actual = 0;

    device_t *target = request->device;
    if (target && target->bus == DEVICE_USB && request->command >= CMD_USB_CONTROL) {
        request->unit = target->host_unit;
        target        = target->host;
    }
    if (!target || !target->extension) {
        request->error = IO_NO_EXTENSION;
        kxt_reply(request);
        return;
    }
    if (!target->extension->begin_io) {
        request->error = IO_NO_COMMAND;
        kxt_reply(request);
        return;
    }
    target->extension->begin_io(request);
}

/**
 * Sends a request and waits until it is done (the Amiga's DoIO). Extensions
 * that poll reply at once; for the others the timer's tick hooks keep
 * running while this waits.
 *
 * @param request  the request
 * @return         its error, IO_*
 */
int32_t kxt_do_io(io_request_t *request) {
    kxt_begin_io(request);
    while (!request->done) {
        __asm__ volatile("pause");
    }
    return request->error;
}

/**
 * Replies to a request: marks it done and calls its reply function, which
 * may send it again.
 *
 * @param request  the request, with its error and actual set
 */
void kxt_reply(io_request_t *request) {
    request->done = true;
    if (request->reply) {
        request->reply(request);
    }
}
