/*
 * Files and drives for programs: what the KERNAL file calls (KERNAL_OPEN to
 * KERNAL_DRIVE_INFO, KERNAL_OPEN_MODE to KERNAL_RMDIR in shared/kernal.h)
 * do, on kernel memory. syscalls.c checks the program's pointers and copies
 * its strings before calling these. files.c has the handles, reading and
 * the drives; files_write.c opening for writing, writing, and changing
 * what is on a drive.
 *
 * Paths work as at the READY. prompt: on the selected drive, from its
 * current directory unless they start with '/'. A handle remembers the
 * drive it was opened on. Handles are numbered from 1; all of them are
 * closed when the program ends. A file open for writing is open only once;
 * closing it saves it (the drive's write cache is emptied). Results are
 * KERNAL_ERR_* codes when they are negative.
 */
#ifndef SIXTYFOUR_FILES_H
#define SIXTYFOUR_FILES_H

#include <stdint.h>
#include "shared/kernal.h"

void    files_init(void);
int64_t files_open(const char *path);

int64_t files_open_mode(const char *path, int64_t mode);

int64_t files_write(int64_t handle, const uint8_t *buf, uint64_t size);

int64_t files_delete(const char *path);

int64_t files_rename(const char *from, const char *to);

int64_t files_mkdir(const char *path);

int64_t files_rmdir(const char *path);

int64_t files_read(int64_t handle, uint8_t *buf, uint64_t size);

int64_t files_seek(int64_t handle, uint64_t position);

int64_t files_close(int64_t handle);

void files_close_all(void);
void files_suspend(void);
void files_resume(void);

int64_t files_stat(const char *path, kernal_file_info_t *info);

int64_t files_opendir(const char *path);

int64_t files_readdir(int64_t handle, kernal_file_info_t *info);

int64_t files_chdir(const char *path);

int64_t files_getcwd(char *buf, uint64_t size);

int64_t files_drive_get(void);

int64_t files_drive_set(int64_t device);

int64_t files_drive_info(int64_t device, kernal_drive_info_t *info);

#endif
