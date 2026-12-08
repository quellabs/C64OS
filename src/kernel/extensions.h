/*
 * The KERNAL's side of drivers (docs/drivers.md): the table of entry
 * points every driver gets (kxt_api.c), and loading the driver files the
 * loader read from \DRIVERS into the driver area (kxt_load.c). The list
 * of drivers and devices, matching and requests are below it, in
 * drivers/kxt.c.
 */
#ifndef SIXTYFOUR_EXTENSIONS_H
#define SIXTYFOUR_EXTENSIONS_H

#include "shared/boot_info.h"
#include "shared/kxt.h"

/* Where driver files are mapped: kernel-only, in the top 2 GiB with the
 * KERNAL. */
#define KXT_BASE 0xFFFFFFFFC0000000ULL
#define KXT_END  0xFFFFFFFFE0000000ULL

extern const driver_api_t kxt_api;

void kxt_load_files(const boot_info_t *info);

#endif
