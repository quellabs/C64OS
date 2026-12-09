/*
 * USB mass storage (USBMSC.KXT): the class extension for USB sticks, card
 * readers and external disks that use the Bulk-Only Transport (USB Mass
 * Storage Class Bulk-Only Transport 1.0) with SCSI commands, which nearly
 * all do.
 *
 * Every command goes out as a Command Block Wrapper on the bulk OUT
 * endpoint, its data (if any) follows on one of the bulk endpoints, and a
 * Command Status Wrapper comes back on bulk IN; each is a request to the
 * host controller. The extension asks the device what it is (INQUIRY), waits
 * until it is ready (TEST UNIT READY), reads its size (READ CAPACITY) and
 * adds it as a "USB" drive, so its FAT32 partitions get device numbers
 * like any other disk. Reads and writes; only the first LUN is used.
 * Devices that speak only UAS (USB Attached SCSI) are not supported.
 */
#include "shared/kxt.h"
#include "lib/lib.h"

#define MAX_STICKS 8

/* Interface class, subclass and protocol (Mass Storage Class overview, 2-3). */
#define CLASS_STORAGE      8
#define SUBCLASS_SCSI      6
#define PROTOCOL_BULK_ONLY 0x50
#define ENDPOINT_IN        0x80
#define ENDPOINT_BULK      2

/* Requests: SET_CONFIGURATION and CLEAR_FEATURE(ENDPOINT_HALT) (USB 2.0
 * spec, 9.4), and Bulk-Only Mass Storage Reset (Bulk-Only spec, 3.1). */
#define TYPE_STANDARD_DEVICE   0x00
#define TYPE_STANDARD_ENDPOINT 0x02
#define TYPE_CLASS_INTERFACE   0x21
#define REQUEST_CLEAR_FEATURE  1
#define REQUEST_SET_CONFIG     9
#define REQUEST_RESET          0xFF
#define FEATURE_ENDPOINT_HALT  0

/* Wrapper signatures and sizes (Bulk-Only spec, 5.1 and 5.2). */
#define CBW_SIGNATURE 0x43425355 /* "USBC" */
#define CSW_SIGNATURE 0x53425355 /* "USBS" */
#define CBW_SIZE      31
#define CSW_SIZE      13
#define CBW_DATA_IN   0x80

/* SCSI commands (SPC-4 and SBC-3). */
#define SCSI_TEST_UNIT_READY 0x00
#define SCSI_REQUEST_SENSE   0x03
#define SCSI_INQUIRY         0x12
#define SCSI_READ_CAPACITY   0x25
#define SCSI_READ_10         0x28
#define SCSI_WRITE_10        0x2A
#define SCSI_SYNC_CACHE_10   0x35
#define SCSI_READ_16         0x88
#define SCSI_WRITE_16        0x8A
#define SCSI_SERVICE_IN      0x9E /* with action 0x10: READ CAPACITY (16) */

#define READY_TRIES 20  /* TEST UNIT READY, while the device spins up */
#define READY_WAIT  100 /* ms between tries */

/* Command Block Wrapper: a command to the device (Bulk-Only spec, 5.1). */
typedef struct __attribute__((packed)) {
    uint32_t signature, tag, length;
    uint8_t  flags, lun, cb_length;
    uint8_t  cb[16];
} cbw_t;

/* Command Status Wrapper: how it went (Bulk-Only spec, 5.2). */
typedef struct __attribute__((packed)) {
    uint32_t signature, tag, residue;
    uint8_t  status; /* 0 passed, 1 failed, 2 phase error */
} csw_t;

/* A USB stick in use: its device, endpoints and the drive it is. */
typedef struct {
    device_t *device;
    uint8_t   interface, ep_in, ep_out; /* interface number, endpoint addresses */
    uint32_t  tag;                      /* of the last command */
    drive_t   drive;
} stick_t;

/* A SCSI command to run: its bytes and its data. */
typedef struct {
    uint8_t  cb[16];
    uint8_t  cb_length;
    bool     in;     /* data comes from the device */
    void    *data;   /* NULL when there is none */
    uint32_t length; /* bytes of data expected */
} command_t;

_Static_assert(sizeof(cbw_t) == CBW_SIZE && sizeof(csw_t) == CSW_SIZE, "wrapper sizes");

static const kxt_api_t *api;
static stick_t          sticks[MAX_STICKS];
static size_t           stick_count;

/**
 * Moves data through one of the stick's bulk endpoints: a request to the
 * host controller, waited for.
 *
 * @param s       the stick
 * @param in      true to read (bulk IN), false to write (bulk OUT)
 * @param data    where the data comes from or goes to
 * @param length  bytes, at most USB_BULK_MAX
 * @param done    receives how many bytes moved
 * @return        IO_OK, IO_STALL or IO_FAILED
 */
static int32_t bulk(const stick_t *s, bool in, void *data, uint32_t length, uint32_t *done) {
    io_request_t request = { .device  = s->device,
                             .command = in ? CMD_USB_BULK_IN : CMD_USB_BULK_OUT,
                             .length  = length,
                             .data    = data };
    int32_t      error   = api->do_io(&request);
    *done                = (uint32_t)request.actual;
    return error;
}

/**
 * Clears a halted bulk endpoint on the device's side (the controller's
 * side was reset when the transfer stalled).
 *
 * @param s         the stick
 * @param endpoint  the endpoint's address
 */
static void clear_halt(const stick_t *s, uint8_t endpoint) {
    api->usb_request(s->device, TYPE_STANDARD_ENDPOINT, REQUEST_CLEAR_FEATURE,
                     FEATURE_ENDPOINT_HALT, endpoint);
}

/**
 * Gets the device back in step after a protocol error: Bulk-Only Mass
 * Storage Reset, then both bulk endpoints cleared (Bulk-Only spec, 5.3.4).
 *
 * @param s  the stick
 */
static void reset_recovery(const stick_t *s) {
    api->usb_request(s->device, TYPE_CLASS_INTERFACE, REQUEST_RESET, 0, s->interface);
    clear_halt(s, s->ep_in);
    clear_halt(s, s->ep_out);
}

/**
 * Sends a command's Command Block Wrapper.
 *
 * @param s    the stick
 * @param cmd  the command
 * @return     false if the device did not take it
 */
static bool send_cbw(stick_t *s, const command_t *cmd) {
    cbw_t    cbw = { .signature = CBW_SIGNATURE,
                     .tag       = ++s->tag,
                     .length    = cmd->length,
                     .flags     = cmd->in ? CBW_DATA_IN : 0,
                     .cb_length = cmd->cb_length };
    uint32_t done;
    memcpy(cbw.cb, cmd->cb, sizeof cbw.cb);
    return bulk(s, false, &cbw, CBW_SIZE, &done) == IO_OK && done == CBW_SIZE;
}

/**
 * Reads the Command Status Wrapper, once more after clearing a stall
 * (Bulk-Only spec, 6.7.2), and checks that it answers the last command.
 *
 * @param s  the stick
 * @return   the status (0 passed, 1 failed), or -1 if none came back right
 */
static int read_csw(const stick_t *s) {
    csw_t    csw;
    uint32_t done;
    int32_t  result = bulk(s, true, &csw, CSW_SIZE, &done);
    if (result == IO_STALL) {
        clear_halt(s, s->ep_in);
        result = bulk(s, true, &csw, CSW_SIZE, &done);
    }

    if (result != IO_OK || done != CSW_SIZE || csw.signature != CSW_SIGNATURE || csw.tag != s->tag
        || csw.status > 1) {
        return -1;
    }
    return csw.status;
}

/**
 * Runs a SCSI command: wrapper out, data, status back. A stall in the data
 * stage means the device ended it early; the status still follows.
 *
 * @param s    the stick
 * @param cmd  the command
 * @return     true if it passed and all data expected moved
 */
static bool run_command(stick_t *s, const command_t *cmd) {
    uint32_t done   = 0;
    int32_t  result = IO_OK;
    if (!send_cbw(s, cmd)) {
        reset_recovery(s);
        return false;
    }

    /* The data stage, if there is one. */
    if (cmd->length) {
        result = bulk(s, cmd->in, cmd->data, cmd->length, &done);
        if (result == IO_STALL) {
            clear_halt(s, cmd->in ? s->ep_in : s->ep_out);
        }
    }

    /* Without a valid status the device is out of step: reset it. */
    int status = result == IO_FAILED ? -1 : read_csw(s);
    if (status < 0) {
        reset_recovery(s);
    }
    return status == 0 && done == cmd->length;
}

/**
 * Writes a big-endian value, as SCSI numbers are.
 *
 * @param p      its first byte
 * @param value  the value
 * @param bytes  its size: 2, 4 or 8
 */
static void put_be(uint8_t *p, uint64_t value, int bytes) {
    for (int i = bytes - 1; i >= 0; i--) {
        p[i] = (uint8_t)value;
        value >>= 8;
    }
}

/**
 * Reads a big-endian value.
 *
 * @param p      its first byte
 * @param bytes  its size: 4 or 8
 * @return       the value
 */
static uint64_t get_be(const uint8_t *p, int bytes) {
    uint64_t value = 0;
    for (int i = 0; i < bytes; i++) {
        value = value << 8 | p[i];
    }
    return value;
}

/**
 * Copies a space-padded SCSI text field to the end of a string, without
 * the padding.
 *
 * @param out    the string, with room for length more characters
 * @param field  the field
 * @param length its size
 */
static void append_field(char *out, const uint8_t *field, size_t length) {
    while (length > 0 && field[length - 1] == ' ') {
        length--;
    }
    out += strlen(out);
    for (size_t i = 0; i < length; i++) {
        out[i] = field[i] >= ' ' && field[i] < 0x7F ? (char)field[i] : '?';
    }
    out[length] = 0;
}

/**
 * Asks the device what it is (INQUIRY, SPC-4 6.6): it must be a disk
 * (peripheral device type 0); its vendor and product make the drive's
 * model.
 *
 * @param s  the stick
 * @return   false if it did not answer or is not a disk
 */
static bool inquire(stick_t *s) {
    uint8_t   data[36];
    command_t cmd = {
        .cb        = { SCSI_INQUIRY, 0, 0, 0, sizeof data },
        .cb_length = 6,
        .in        = true,
        .data      = data,
        .length    = sizeof data
    };
    if (!run_command(s, &cmd) || (data[0] & 0x1F) != 0) {
        return false;
    }

    /* Vendor (bytes 8-15) and product (16-31), such as "SanDisk Cruzer Blade". */
    s->drive.model[0] = 0;
    append_field(s->drive.model, data + 8, 8);
    size_t n = strlen(s->drive.model);
    if (n > 0) {
        s->drive.model[n]     = ' ';
        s->drive.model[n + 1] = 0;
    }
    append_field(s->drive.model, data + 16, 16);
    return true;
}

/**
 * Waits until the device is ready (TEST UNIT READY). A device just plugged
 * in or reset reports a unit attention first, which REQUEST SENSE clears;
 * a card reader without a card never gets ready.
 *
 * @param s  the stick
 * @return   false if it did not get ready in time
 */
static bool wait_ready(stick_t *s) {
    uint8_t   sense[18];
    command_t ready = { .cb = { SCSI_TEST_UNIT_READY }, .cb_length = 6 };
    command_t ask   = {
        .cb        = { SCSI_REQUEST_SENSE, 0, 0, 0, sizeof sense },
        .cb_length = 6,
        .in        = true,
        .data      = sense,
        .length    = sizeof sense
    };

    for (int i = 0; i < READY_TRIES; i++) {
        if (run_command(s, &ready)) {
            return true;
        }
        run_command(s, &ask);
        api->delay_ms(READY_WAIT);
    }
    return false;
}

/**
 * Reads the device's size: READ CAPACITY (10), or (16) if it is too big
 * for that (SBC-3 5.15 and 5.16). Both give the last block's address and
 * the block size, which must be one the drive layer takes.
 *
 * @param s  the stick
 * @return   false if it did not answer or the block size is not supported
 */
static bool read_capacity(stick_t *s) {
    uint8_t   data[32] = { 0 };
    command_t cmd      = {
        .cb = { SCSI_READ_CAPACITY }, .cb_length = 10, .in = true, .data = data, .length = 8
    };
    if (!run_command(s, &cmd)) {
        return false;
    }
    uint64_t last = get_be(data, 4);
    uint32_t size = (uint32_t)get_be(data + 4, 4);

    /* All ones: more than 2^32 blocks, ask again with 64 bits. */
    if (last == 0xFFFFFFFF) {
        command_t big = {
            .cb        = { SCSI_SERVICE_IN, 0x10 },
            .cb_length = 16,
            .in        = true,
            .data      = data,
            .length    = sizeof data
        };
        put_be(big.cb + 10, sizeof data, 4);
        if (!run_command(s, &big)) {
            return false;
        }
        last = get_be(data, 8);
        size = (uint32_t)get_be(data + 8, 4);
    }
    s->drive.sector_count = last + 1;
    s->drive.sector_size  = size;
    return size >= 512 && size <= DRIVE_SECTOR_MAX && (size & (size - 1)) == 0;
}

/**
 * Reads or writes blocks with one READ or WRITE (10), or (16) past 2^32
 * blocks (SBC-3 5.11, 5.12, 5.32, 5.33).
 *
 * @param s       the stick
 * @param lba     first block
 * @param count   number of blocks; at most USB_BULK_MAX bytes
 * @param buffer  receives them when reading, holds them when writing
 * @param write   true to write
 * @return        false on a device error
 */
static bool move_blocks(stick_t *s, uint64_t lba, uint32_t count, void *buffer, bool write) {
    command_t cmd = { .in = !write, .data = buffer, .length = count * s->drive.sector_size };

    if (lba + count <= 0x100000000ULL) {
        cmd.cb[0]     = write ? SCSI_WRITE_10 : SCSI_READ_10;
        cmd.cb_length = 10;
        put_be(cmd.cb + 2, lba, 4);
        put_be(cmd.cb + 7, count, 2);
    } else {
        cmd.cb[0]     = write ? SCSI_WRITE_16 : SCSI_READ_16;
        cmd.cb_length = 16;
        put_be(cmd.cb + 2, lba, 8);
        put_be(cmd.cb + 10, count, 4);
    }
    return run_command(s, &cmd);
}

/**
 * Reads or writes sectors, as many per command as one bulk transfer moves.
 *
 * @param s       the stick
 * @param lba     first sector
 * @param count   number of sectors
 * @param buffer  receives them when reading, holds them when writing
 * @param write   true to write
 * @return        false on a device error
 */
static bool stick_transfer(stick_t *s, uint64_t lba, uint32_t count, uint8_t *buffer, bool write) {
    uint32_t per = USB_BULK_MAX / s->drive.sector_size;

    while (count > 0) {
        uint32_t n = count < per ? count : per;
        if (!move_blocks(s, lba, n, buffer, write)) {
            return false;
        }
        lba += n;
        count -= n;
        buffer += n * s->drive.sector_size;
    }
    return true;
}

/**
 * Makes a stick store what is in its write cache: SYNCHRONIZE CACHE (10)
 * (SBC-3 5.22). Many sticks have no cache and reject the command; that is
 * not an error, so only a device that stops answering counts as one.
 *
 * @param s  the stick
 * @return   false if the device did not answer
 */
static bool stick_flush(stick_t *s) {
    command_t cmd = { .cb = { SCSI_SYNC_CACHE_10 }, .cb_length = 10 };
    if (run_command(s, &cmd)) {
        return true;
    }

    /* Rejected or not: the device must still answer TEST UNIT READY. */
    command_t ready = { .cb = { SCSI_TEST_UNIT_READY }, .cb_length = 6 };
    return run_command(s, &ready);
}

/**
 * Serves a request for the stick's drive (the tag's begin_io): reads,
 * writes and flushes, done before it returns. A stick with its
 * write-protect switch on fails a write.
 *
 * @param request  the request; its unit is the stick
 */
static KXT_CALL void begin_io(io_request_t *request) {
    stick_t *s     = request->unit;
    uint32_t count = (uint32_t)request->length;
    bool     ok;

    switch (request->command) {
    case CMD_READ:
    case CMD_WRITE:
        ok =
            stick_transfer(s, request->offset, count, request->data, request->command == CMD_WRITE);
        break;
    case CMD_FLUSH:
        ok = stick_flush(s);
        break;
    default:
        request->error = IO_NO_COMMAND;
        api->reply(request);
        return;
    }
    request->error  = ok ? IO_OK : IO_FAILED;
    request->actual = ok ? request->length : 0;
    api->reply(request);
}

/**
 * Finds a Bulk-Only SCSI interface and its two bulk endpoints in a
 * configuration: the endpoint descriptors follow their interface's.
 *
 * @param buf    the configuration descriptor and what follows it
 * @param total  its length
 * @param s      receives the interface number and endpoint addresses
 * @param in     receives the bulk IN endpoint
 * @param out    receives the bulk OUT endpoint
 * @return       false if there is no such interface with both endpoints
 */
static bool find_interface(const uint8_t *buf, uint16_t total, stick_t *s, usb_endpoint_t *in,
                           usb_endpoint_t *out) {
    bool storage = false, have_in = false, have_out = false;

    for (uint16_t off = 0; off + 2 <= total && buf[off] >= 2; off += buf[off]) {
        const uint8_t *d = buf + off;
        if (d[1] == USB_DESC_INTERFACE && d[0] >= 9 && off + 9 <= total) {
            storage = d[5] == CLASS_STORAGE && d[6] == SUBCLASS_SCSI && d[7] == PROTOCOL_BULK_ONLY;
            s->interface = d[2];
        } else if (storage && d[1] == USB_DESC_ENDPOINT && d[0] >= 7 && off + 7 <= total
                   && (d[3] & 3) == ENDPOINT_BULK) {
            usb_endpoint_t ep = { d[2], (uint16_t)((d[4] | d[5] << 8) & 0x7FF), 0 };
            if (d[2] & ENDPOINT_IN) {
                *in     = ep;
                have_in = true;
            } else {
                *out     = ep;
                have_out = true;
            }
            if (have_in && have_out) {
                return true;
            }
        }
    }
    return false;
}

/**
 * Opens the stick's bulk endpoints on the host controller.
 *
 * @param s    the stick
 * @param in   the bulk IN endpoint
 * @param out  the bulk OUT endpoint
 * @return     false if the controller refused
 */
static bool open_endpoints(const stick_t *s, const usb_endpoint_t *in, const usb_endpoint_t *out) {
    usb_endpoint_t pair[2] = { *in, *out };
    io_request_t   request = { .device = s->device, .command = CMD_USB_BULK_OPEN, .data = pair };
    return api->do_io(&request) == IO_OK;
}

/**
 * Takes a device if it has a Bulk-Only SCSI interface (the tag's start):
 * selects its configuration, opens the bulk endpoints, checks it is a
 * disk that is ready, reads its size and adds it as a drive.
 *
 * @param kernal  the extension API
 * @param device  the USB device
 * @return        true if it is now a drive
 */
static KXT_CALL bool start(const kxt_api_t *kernal, device_t *device) {
    static uint8_t config[USB_CONFIG_MAX];
    uint16_t       total;
    usb_endpoint_t in, out;
    api = kernal;
    if (stick_count == MAX_STICKS) {
        return false;
    }
    stick_t *s = &sticks[stick_count];
    memset(s, 0, sizeof *s);
    s->device = device;
    if (!api->usb_read_config(device, config, &total)
        || !find_interface(config, total, s, &in, &out)) {
        return false;
    }

    /* The configuration, the endpoints, then what the device says it is. */
    s->ep_in  = in.address;
    s->ep_out = out.address;
    if (!api->usb_request(device, TYPE_STANDARD_DEVICE, REQUEST_SET_CONFIG, config[5], 0)
        || !open_endpoints(s, &in, &out) || !inquire(s) || !wait_ready(s) || !read_capacity(s)) {
        return false;
    }
    s->drive.type = "USB";
    s->drive.unit = s;
    stick_count++;
    device->extension_data = s;
    return api->drive_add(device, &s->drive);
}

/* What it is for: mass storage, SCSI, Bulk-Only. */
static const kxt_match_t matches[] = {
    { .bus        = DEVICE_USB,
     .class_code = CLASS_STORAGE,
     .subclass   = SUBCLASS_SCSI,
     .prog_if    = PROTOCOL_BULK_ONLY },
    { 0 },
};

/* The tag: the file's ELF entry point points here (build.ps1 links with -e kxt_tag). */
const kxt_tag_t kxt_tag = {
    .magic    = KXT_MAGIC,
    .api      = KXT_API_VERSION,
    .name     = "USBMSC",
    .version  = 1,
    .revision = 0,
    .matches  = matches,
    .start    = start,
    .begin_io = begin_io,
};
