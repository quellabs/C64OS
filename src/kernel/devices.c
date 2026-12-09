#include "kernel/devices.h"
#include <stddef.h>
#include "drivers/drives.h"
#include "drivers/pci.h"
#include "drivers/usb/usb.h"
#include "drivers/video/video.h"
#include "fs/partitions.h"
#include "fs/volumes.h"
#include "lib/lib.h"

/* pci_enumerate's search for one device by its place in the list. */
typedef struct {
    uint64_t              wanted;
    uint64_t              seen;
    kernal_device_info_t *info;
} pci_search_t;

/**
 * Copies text into a field, cut short if it does not fit.
 *
 * @param dst   the field
 * @param size  its size in bytes, room for the NUL included
 * @param src   the text, or NULL for none
 */
static void copy_text(char *dst, size_t size, const char *src) {
    size_t n = 0;
    for (; src && src[n] && n + 1 < size; n++) {
        dst[n] = src[n];
    }
    dst[n] = '\0';
}

/**
 * Writes the device numbers of the volumes on a drive, such as "8 9".
 *
 * @param drive  the drive's number
 * @param out    receives the text
 * @param size   the size of out
 */
static void drive_devices(size_t drive, char *out, size_t size) {
    size_t n = 0;
    for (size_t i = 0; i < volumes_count() && n + 4 < size; i++) {
        const volume_t *v = volumes_get(i);
        if (v->drive != drive) {
            continue;
        }

        /* A space between numbers, each of one or two digits. */
        if (n > 0) {
            out[n++] = ' ';
        }
        if (v->device >= 10) {
            out[n++] = (char)('0' + v->device / 10);
        }
        out[n++] = (char)('0' + v->device % 10);
    }
    out[n] = '\0';
}

/**
 * Describes a drive.
 *
 * @param index  its number
 * @param info   receives the description
 */
static void describe_disk(size_t index, kernal_device_info_t *info) {
    const drive_t *drive = drives_get(index);

    info->size = drive->sector_count * drive->sector_size;
    copy_text(info->type, sizeof info->type, drive->type);
    copy_text(info->table, sizeof info->table,
              partitions_table_name(partitions_scan(drive, NULL, NULL)));
    drive_devices(index, info->devices, sizeof info->devices);
    copy_text(info->name, sizeof info->name, drive->model);
}

/**
 * Counts PCI devices and describes the one asked for (callback for
 * pci_enumerate).
 *
 * @param d        the device
 * @param context  the search (pci_search_t *)
 */
static void visit_pci(const pci_device_t *d, void *context) {
    pci_search_t *search = context;
    if (search->seen++ != search->wanted) {
        return;
    }

    kernal_device_info_t *info = search->info;
    info->bus                  = d->bus;
    info->dev                  = d->dev;
    info->fn                   = d->fn;
    info->vendor               = d->vendor;
    info->product              = d->device;
    info->class_code           = d->class_code;
    info->subclass             = d->subclass;
    info->prog_if              = d->prog_if;
    copy_text(info->type, sizeof info->type, pci_class_name(d));
    copy_text(info->vendor_name, sizeof info->vendor_name, pci_vendor_name(d->vendor));
}

/**
 * Describes a USB device.
 *
 * @param index  its place in the list
 * @param info   receives the description
 */
static void describe_usb(size_t index, kernal_device_info_t *info) {
    const device_t *d = usb_device_get(index);
    char            port[USB_PORT_NAME + 1];

    usb_port_name(d, port);
    copy_text(info->place, sizeof info->place, port);
    copy_text(info->speed, sizeof info->speed, usb_speed_name(d->usb.speed));
    info->vendor     = d->vendor;
    info->product    = d->product;
    info->class_code = d->class_code;
    info->subclass   = d->subclass;
    info->prog_if    = d->prog_if;
    copy_text(info->type, sizeof info->type, usb_class_name(d));
    copy_text(info->name, sizeof info->name, d->name[0] ? d->name : d->manufacturer);
}

/**
 * Describes the display the screen is on.
 *
 * @param info  receives the description
 */
static void describe_display(kernal_device_info_t *info) {
    video_display_t d;
    video_display_get(&d);

    copy_text(info->id, sizeof info->id, d.id);
    kernal_device_alias(info->id, info->alias);
    copy_text(info->type, sizeof info->type, d.extension);
    copy_text(info->name, sizeof info->name, d.model);
    info->size   = d.memory;
    info->width  = d.width;
    info->height = d.height;
    info->depth  = d.depth;
}

/**
 * KERNAL_DISPLAY: how many displays there are, and the modes of one of
 * them (the same one as KERNAL_DEVICE_DISPLAY's index).
 *
 * @param index  which display, from 0; past the last, info is only cleared
 * @param info   receives its modes, cleared first
 * @return       the number of displays
 */
int64_t devices_display(uint64_t index, kernal_display_info_t *info) {
    memset(info, 0, sizeof *info);
    if (index < (uint64_t)video_display_count()) {
        video_display_modes(info);
    }
    return video_display_count();
}

/**
 * KERNAL_DEVICE: how many devices of a kind there are, and a description
 * of one of them.
 *
 * @param kind   KERNAL_DEVICE_*
 * @param index  which device, from 0; past the last, info is only cleared
 * @param info   receives the description, cleared first
 * @return       the number of devices of that kind, or KERNAL_ERR_BAD_ARGUMENT
 *               for an unknown kind
 */
int64_t devices_info(int kind, uint64_t index, kernal_device_info_t *info) {
    memset(info, 0, sizeof *info);

    /* PCI devices are counted by walking the bus; the others are lists. */
    if (kind == KERNAL_DEVICE_PCI) {
        pci_search_t search = { index, 0, info };
        pci_enumerate(visit_pci, &search);
        return (int64_t)search.seen;
    }
    if (kind == KERNAL_DEVICE_DISK) {
        if (index < drives_count()) {
            describe_disk(index, info);
        }
        return (int64_t)drives_count();
    }
    if (kind == KERNAL_DEVICE_USB) {
        if (index < usb_device_count()) {
            describe_usb(index, info);
        }
        return (int64_t)usb_device_count();
    }
    if (kind == KERNAL_DEVICE_DISPLAY) {
        if (index < (uint64_t)video_display_count()) {
            describe_display(info);
        }
        return video_display_count();
    }
    return kind == KERNAL_DEVICE_USB_HOST ? (int64_t)usb_controller_count()
                                          : KERNAL_ERR_BAD_ARGUMENT;
}
