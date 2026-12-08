#include "drivers/drives.h"
#include "drivers/kxt.h"
#include "lib/lib.h"

#define MAX_DRIVES 16

static const drive_t *drives[MAX_DRIVES];
static size_t         drive_total;

/**
 * Reads or writes sectors through an extension's bounce buffer, as many per
 * command as it holds: the read and write functions of extensions whose
 * device cannot reach the caller's buffer. Exactly one of in and out is
 * given.
 *
 * @param drive        the drive
 * @param lba          first sector
 * @param count        number of sectors
 * @param in           receives the data when reading, else NULL
 * @param out          holds the data when writing, else NULL
 * @param bounce       the bounce buffer
 * @param bounce_size  its size in bytes: at least one sector
 * @param chunk        moves sectors between the drive and the bounce buffer
 * @return             false on a device error
 */
bool drive_bounce_transfer(const drive_t *drive, uint64_t lba, uint32_t count, void *in,
                           const void *out, void *bounce, uint32_t bounce_size,
                           drive_chunk_t chunk) {
    uint32_t       per_command = bounce_size / drive->sector_size;
    uint8_t       *to          = in;
    const uint8_t *from        = out;

    while (count > 0) {
        uint32_t n     = count < per_command ? count : per_command;
        uint32_t bytes = n * drive->sector_size;
        if (from) {
            memcpy(bounce, from, bytes);
            from += bytes;
        }
        if (!chunk(drive, lba, n, from != NULL)) {
            return false;
        }
        if (to) {
            memcpy(to, bounce, bytes);
            to += bytes;
        }
        lba += n;
        count -= n;
    }
    return true;
}

/**
 * Where a kind of drive goes in the list: NVMe drives first, then SATA,
 * then USB and anything else.
 *
 * @param drive  the drive
 * @return       its rank, lower first
 */
static int rank(const drive_t *drive) {
    if (strcmp(drive->type, "NVME") == 0) {
        return 0;
    }
    return strcmp(drive->type, "SATA") == 0 ? 1 : 2;
}

/**
 * Adds a drive to the list, after the drives of its kind and earlier
 * kinds. The extension keeps the drive_t alive for good.
 *
 * @param device  the device the drive is on: requests for it go to its extension
 * @param drive   the drive, filled in by its extension; its device is set
 * @return        false if the list is full
 */
bool drives_add(device_t *device, drive_t *drive) {
    if (drive_total == MAX_DRIVES) {
        return false;
    }
    drive->device = device;

    /* Make room after the last drive of the same or an earlier kind. */
    size_t at = drive_total;
    while (at > 0 && rank(drives[at - 1]) > rank(drive)) {
        drives[at] = drives[at - 1];
        at--;
    }
    drives[at] = drive;
    drive_total++;
    return true;
}

/**
 * Number of drives found.
 *
 * @return  the number of drives
 */
size_t drives_count(void) {
    return drive_total;
}

/**
 * A drive by number.
 *
 * @param index  drive number, from 0
 * @return       the drive, or NULL if there is no such drive
 */
const drive_t *drives_get(size_t index) {
    return index < drive_total ? drives[index] : NULL;
}

/**
 * Checks that a run of sectors lies on a drive and is not empty.
 *
 * @param drive  the drive
 * @param lba    first sector number
 * @param count  number of sectors
 * @return       true if the range is valid
 */
static bool in_range(const drive_t *drive, uint64_t lba, uint32_t count) {
    return count > 0 && lba < drive->sector_count && count <= drive->sector_count - lba;
}

/**
 * Sends a command to a drive's extension and waits until it is done.
 *
 * @param drive    the drive
 * @param command  CMD_READ, CMD_WRITE or CMD_FLUSH
 * @param lba      first sector number
 * @param count    number of sectors
 * @param buffer   the data, or NULL
 * @return         false if the extension reported an error
 */
static bool drive_io(const drive_t *drive, uint32_t command, uint64_t lba, uint32_t count,
                     void *buffer) {
    io_request_t request = { .device  = drive->device,
                             .unit    = drive->unit,
                             .command = command,
                             .offset  = lba,
                             .length  = count,
                             .data    = buffer };
    return kxt_do_io(&request) == IO_OK;
}

/**
 * Reads sectors from a drive, checking the range first.
 *
 * @param drive   the drive
 * @param lba     first sector number
 * @param count   number of sectors
 * @param buffer  receives count * sector_size bytes
 * @return        false if the range is outside the drive or the drive
 *                reported an error
 */
bool drive_read(const drive_t *drive, uint64_t lba, uint32_t count, void *buffer) {
    return in_range(drive, lba, count) && drive_io(drive, CMD_READ, lba, count, buffer);
}

/**
 * Writes sectors to a drive, checking the range first. The data may stay
 * in the drive's cache until drive_flush.
 *
 * @param drive   the drive
 * @param lba     first sector number
 * @param count   number of sectors
 * @param buffer  holds count * sector_size bytes
 * @return        false if the range is outside the drive or the drive
 *                reported an error
 */
bool drive_write(const drive_t *drive, uint64_t lba, uint32_t count, const void *buffer) {
    /* The request's data is not const: CMD_WRITE only reads it. */
    return in_range(drive, lba, count)
           && drive_io(drive, CMD_WRITE, lba, count, (void *)(uintptr_t)buffer);
}

/**
 * Makes a drive store everything written to it so far, out of its cache.
 *
 * @param drive  the drive
 * @return       false if the drive reported an error
 */
bool drive_flush(const drive_t *drive) {
    return drive_io(drive, CMD_FLUSH, 0, 0, NULL);
}
