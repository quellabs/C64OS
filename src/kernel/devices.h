/*
 * KERNAL_DEVICE: describes the hardware the KERNAL found, one device at a
 * time, as data (shared/kernal.h, kernal_device_info_t). The KERNAL does
 * not lay it out: BASIC's SHOW makes the tables (docs/kernel-boundary.md).
 */
#ifndef SIXTYFOUR_DEVICES_H
#define SIXTYFOUR_DEVICES_H

#include <stdint.h>
#include "shared/kernal.h"

int64_t devices_info(int kind, uint64_t index, kernal_device_info_t *info);
int64_t devices_display(uint64_t index, kernal_display_info_t *info);

#endif
