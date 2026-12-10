/*
 * What files.c (handles, reading, directories, drives) shares with
 * files_write.c (opening for writing, writing, and changing what is on a
 * drive): the helpers around the handles. Not for use outside
 * src/kernel/files*.c.
 */
#ifndef SIXTYFOUR_FILES_INTERNAL_H
#define SIXTYFOUR_FILES_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>
#include "kernel/files.h"

int64_t files_path_error(path_result_t result);

int64_t files_find(const char *path, fat32_entry_t *entry, volume_t **volume);

int64_t files_take_handle(handle_kind_t kind, volume_t *volume);

handle_t *files_get_handle(int64_t handle, handle_kind_t kind);

bool files_file_open(const volume_t *volume, const fat32_entry_t *entry, bool any);

bool files_directory_open(const volume_t *volume, uint32_t directory);

#endif
