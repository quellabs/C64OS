/*
 * The pretend drive of the test machine (machine.h): drive A "SIXTYFOUR",
 * whose files are strings in memory, and the calls BASIC makes on it, as
 * the KERNAL's file calls do (sdk/sixtyfour.h): the same arguments, the
 * same KERNAL_ERR_* codes. Files can be written, made, renamed and
 * deleted; drive_reset puts back what machine.h lists.
 */
#ifndef SIXTYFOUR_TEST_DRIVE_H
#define SIXTYFOUR_TEST_DRIVE_H

#include <stdbool.h>
#include <stdint.h>
#include "basic/interpreter/io.h"

void        drive_add_headers(const char *disk);
void        drive_reset(void);
uint32_t    drive_open_handles(void);
bool        drive_has(const char *path);
const char *drive_file(const char *path);
void        drive_set_read_only(const char *path);

int64_t drive_open(basic_io_t *io, const char *path, int mode);
int64_t drive_read(basic_io_t *io, int64_t handle, void *buf, uint64_t size);
int64_t drive_seek(basic_io_t *io, int64_t handle, uint64_t position);
int64_t drive_write(basic_io_t *io, int64_t handle, const void *buf, uint64_t size);
int64_t drive_close(basic_io_t *io, int64_t handle);
int64_t drive_stat(basic_io_t *io, const char *path, kernal_file_info_t *info);
int64_t drive_kill(basic_io_t *io, const char *path);
int64_t drive_rename(basic_io_t *io, const char *from, const char *to);
int64_t drive_mkdir(basic_io_t *io, const char *path);
int64_t drive_rmdir(basic_io_t *io, const char *path);
int64_t drive_opendir(basic_io_t *io, const char *path);
int64_t drive_readdir(basic_io_t *io, int64_t handle, kernal_file_info_t *info);
int64_t drive_chdir(basic_io_t *io, const char *path);
int64_t drive_getcwd(basic_io_t *io, char *buf, uint64_t size);
int64_t drive_get(basic_io_t *io);
int64_t drive_select(basic_io_t *io, int letter);
int64_t drive_info(basic_io_t *io, int letter, kernal_drive_info_t *info);

#endif
