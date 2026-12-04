/*
 * USB mass storage: the class driver for USB sticks, card readers and
 * external disks that use the Bulk-Only Transport (USB Mass Storage Class
 * Bulk-Only Transport 1.0) with SCSI commands, which nearly all do.
 *
 * Every command goes out as a Command Block Wrapper on the bulk OUT
 * endpoint, its data (if any) follows on one of the bulk endpoints, and a
 * Command Status Wrapper comes back on bulk IN. The driver asks the device
 * what it is (INQUIRY), waits until it is ready (TEST UNIT READY), reads
 * its size (READ CAPACITY) and adds it to the drive list as a "USB"
 * drive, so its FAT32 partitions get drive letters like any other disk.
 * Read-only, like the rest of the drives; only the first LUN is used.
 * Devices that speak only UAS (USB Attached SCSI) are not supported.
 */
#ifndef SIXTYFOUR_USBMSC_H
#define SIXTYFOUR_USBMSC_H

#include <stdbool.h>
#include "drivers/usb/usb.h"

bool usbmsc_attach(const usb_bus_t *bus);

#endif
