#include "kernel/music.h"
#include "kernel/files.h"
#include "kernel/pages.h"
#include "arch/x86_64/paging.h"
#include "drivers/sound/sound.h"

/**
 * The pages a file takes in memory.
 *
 * @param size  its size in bytes
 * @return      how many
 */
static uint64_t pages_for(uint64_t size) {
    return (size + PAGE_SIZE - 1) / PAGE_SIZE;
}

/**
 * Reads a whole file.
 *
 * @param path  the file
 * @param data  where to; room for size bytes
 * @param size  its size
 * @return      0, or a KERNAL_ERR_* code
 */
static int64_t read_file(const char *path, uint8_t *data, uint64_t size) {
    int64_t handle = files_open(path);
    if (handle < 0) {
        return handle;
    }

    uint64_t got  = 0;
    int64_t  more = 1;
    while (got < size && more > 0) {
        more = files_read(handle, data + got, size - got);
        got += more > 0 ? (uint64_t)more : 0;
    }
    files_close(handle);

    if (more < 0) {
        return more;
    }
    return got == size ? 0 : KERNAL_ERR_DISK;
}

/**
 * Takes back the memory of files that have ended, of all tasks. Not from
 * an interrupt handler: pages are not freed there.
 */
void music_collect(void) {
    const uint8_t *data;
    uint64_t       size;
    while (sound_file_ended(&data, &size)) {
        page_free(virt_to_phys(data), pages_for(size));
    }
}

/**
 * Plays a file, a tune (.MID) or recorded sound (.WAV), in the background.
 *
 * @param path  the file
 * @return      0, or a KERNAL_ERR_* code: KERNAL_ERR_NOT_SOUND if it is
 *              neither
 */
int64_t music_play(const char *path) {
    music_collect();

    static kernal_file_info_t info;
    int64_t                   r = files_stat(path, &info);
    if (r < 0) {
        return r;
    }
    if (info.attributes & KERNAL_ATTR_DIRECTORY) {
        return KERNAL_ERR_IS_DIRECTORY;
    }
    if (info.size == 0) {
        return KERNAL_ERR_NOT_SOUND;
    }

    /* In one piece, which the sound driver reaches in every address space. */
    uint64_t size = info.size;
    uint64_t phys = page_alloc(pages_for(size));
    if (!phys) {
        return KERNAL_ERR_NO_MEMORY;
    }
    uint8_t *data = phys_to_virt(phys);

    r = read_file(path, data, size);
    if (r == 0) {
        r = sound_file(data, size);
    }
    if (r != SOUND_FILE_KEPT) {
        page_free(phys, pages_for(size));
    }
    return r < 0 ? r : 0;
}
