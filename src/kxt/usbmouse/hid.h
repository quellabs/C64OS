/*
 * HID report descriptors (HID spec 1.11, 6.2.2): what a USB mouse says about
 * its reports, so that its movement, wheel and buttons can be found in them.
 */
#ifndef SIXTYFOUR_USBMOUSE_HID_H
#define SIXTYFOUR_USBMOUSE_HID_H

#include <stdbool.h>
#include <stdint.h>
#include "shared/kxt.h"

#define HID_BUTTONS 5 /* left, right, middle and two on the side */

/* Where a value is in a report. */
typedef struct {
    uint8_t  id;       /* the report's ID, its first byte; 0: reports have none */
    uint8_t  bits;     /* 0: there is no such value */
    uint16_t at;       /* its first bit */
    int32_t  min, max; /* signed if min is below 0 */
    bool     relative; /* a movement, not a place */
} hid_field_t;

typedef struct {
    hid_field_t x, y, wheel;
    hid_field_t buttons[HID_BUTTONS];
} hid_mouse_t;

bool hid_parse_mouse(const uint8_t *data, uint32_t size, hid_mouse_t *mouse);
bool hid_read_mouse(const hid_mouse_t *mouse, const uint8_t *report, uint32_t length,
                    mouse_event_t *event);

#endif
