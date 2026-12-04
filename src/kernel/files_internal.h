/*
 * What files.c (handles, reading, directories, drives) shares with
 * files_write.c (opening for writing, writing, and changing what is on a
 * drive): the handles and the helpers around them. Not for use outside
 * src/kernel/files*.c.
 */
#ifndef SIXTYFOUR_FILES_INTERNAL_H
#define SIXTYFOUR_FILES_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>
#include "fs/volumes.h"

typedef enum {
    HANDLE_FREE,
    HANDLE_FILE,
    HANDLE_DIRECTORY,
} handle_kind_t;

typedef struct {
    handle_kind_t  kind;
    volume_t      *volume;    /* the drive it was opened on */
    fat32_file_t   file;      /* HANDLE_FILE */
    uint64_t       position;  /* HANDLE_FILE: where the next read or write starts */
    int64_t        mode;      /* HANDLE_FILE: KERNAL_MODE_* */
    fat32_cursor_t cursor;    /* HANDLE_DIRECTORY */
    uint32_t       directory; /* HANDLE_DIRECTORY: the directory's first cluster */
} handle_t;

int64_t files_path_error(path_result_t result);

int64_t files_find(const char *path, fat32_entry_t *entry, volume_t **volume);

int64_t files_take_handle(handle_kind_t kind, volume_t *volume);

handle_t *files_get_handle(int64_t handle, handle_kind_t kind);

bool files_file_open(const volume_t *volume, const fat32_entry_t *entry, bool any);

bool files_directory_open(const volume_t *volume, uint32_t directory);

#endif
