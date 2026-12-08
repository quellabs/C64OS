#include "memdisk.h"
#include "drivers/kxt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The image and what the tests asked of it. */
typedef struct {
    uint8_t *bytes;
    uint32_t sector_size;
    bool     fail_writes; /* writes report a device error */
} memdisk_t;

/**
 * Serves a drive request on the image, as a disk extension would: the
 * KERNAL's kxt_do_io, which drive_read, drive_write and drive_flush send
 * their requests to.
 *
 * @param request  the request; its unit is the memdisk_t
 * @return         its error, IO_*
 */
int32_t kxt_do_io(io_request_t *request) {
    const memdisk_t *m      = request->unit;
    size_t           offset = (size_t)(request->offset * m->sector_size);
    size_t           bytes  = (size_t)(request->length * m->sector_size);

    request->error = IO_OK;
    if (request->command == CMD_READ) {
        memcpy(request->data, m->bytes + offset, bytes);
    } else if (request->command == CMD_WRITE) {
        if (m->fail_writes) {
            request->error = IO_FAILED;
        } else {
            memcpy(m->bytes + offset, request->data, bytes);
        }
    }
    request->done = true;
    return request->error;
}

/**
 * Loads a disk image into memory as a drive.
 *
 * @param drive        filled in
 * @param path         the image file
 * @param sector_size  its sector size
 * @return             false if the file could not be read
 */
bool memdisk_load(drive_t *drive, const char *path, uint32_t sector_size) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        return false;
    }

    /* The whole file, in one piece. */
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    memdisk_t *m = calloc(1, sizeof *m);
    m->bytes     = malloc((size_t)size);
    bool ok      = fread(m->bytes, 1, (size_t)size, f) == (size_t)size;
    fclose(f);

    memset(drive, 0, sizeof *drive);
    drive->type         = "TEST";
    drive->sector_size  = sector_size;
    drive->sector_count = (uint64_t)size / sector_size;
    drive->unit         = m;
    m->sector_size      = sector_size;
    return ok;
}

/**
 * Saves the drive's image to a file.
 *
 * @param drive  a drive from memdisk_load
 * @param path   the file to write
 * @return       false if it could not be written
 */
bool memdisk_save(const drive_t *drive, const char *path) {
    const memdisk_t *m    = drive->unit;
    size_t           size = (size_t)(drive->sector_count * drive->sector_size);
    FILE            *f    = fopen(path, "wb");
    if (!f) {
        return false;
    }
    bool ok = fwrite(m->bytes, 1, size, f) == size;
    return fclose(f) == 0 && ok;
}

/**
 * Makes every write fail from now on, or work again.
 *
 * @param drive  a drive from memdisk_load
 * @param fail   true to make writes fail
 */
void memdisk_fail_writes(drive_t *drive, bool fail) {
    ((memdisk_t *)drive->unit)->fail_writes = fail;
}
