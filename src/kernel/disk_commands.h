/*
 * Disk commands for the READY. prompt: DRIVE selects the drive, CD the
 * directory on it, DIR lists it, TYPE shows a text file. CD, DIR and TYPE
 * always work on the selected drive; paths never carry a drive letter.
 * Long output stops on STOP (ESC).
 */
#ifndef SIXTYFOUR_DISK_COMMANDS_H
#define SIXTYFOUR_DISK_COMMANDS_H

#include "kernel/programs.h"

void cmd_cd(const char *args);

void cmd_drive(const char *args);

void cmd_dir(const char *args);

void cmd_type(const char *args);

void cmd_run(const char *args);

void put_program_result(program_result_t result);

#endif
