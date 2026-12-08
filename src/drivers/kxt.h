/*
 * KERNAL extensions and devices (docs/extensions.md): the list of devices
 * found, the extensions known (their tags), binding the two by matching,
 * and passing requests to the driver that has the device. Drivers are the
 * extensions whose tags list hardware.
 *
 * At start-up the KERNAL loads the extension files (kernel/kxt_load.c) and
 * registers them here; kxt_start then walks PCI and offers each device to
 * the drivers whose match entries fit it, the most specific first. A USB host
 * controller's driver adds the devices on its ports as it finds them
 * (usb.c), and they are offered the same way.
 */
#ifndef SIXTYFOUR_DRIVERS_KXT_H
#define SIXTYFOUR_DRIVERS_KXT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "shared/kxt.h"

/* A driver the KERNAL knows: its tag, and where its image is (0 for none). */
typedef struct {
    const kxt_tag_t *tag;
    uint64_t         base, size;
} kxt_extension_t;

const char *kxt_register(const kxt_tag_t *tag, uint64_t base, uint64_t size);
void        kxt_start(const kxt_api_t *api);

device_t *kxt_device_add(const device_t *device);
void      kxt_bind(device_t *device);
size_t    kxt_device_count(void);
device_t *kxt_device_get(size_t index);

size_t                 kxt_extension_count(void);
const kxt_extension_t *kxt_extension_get(size_t index);
const kxt_extension_t *kxt_extension_at(uint64_t address);

void    kxt_begin_io(io_request_t *request);
int32_t kxt_do_io(io_request_t *request);
void    kxt_reply(io_request_t *request);

#endif
