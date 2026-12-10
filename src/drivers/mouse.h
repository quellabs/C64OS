/*
 * The mouse: where it is and which buttons are down, for the task on the
 * monitor. The mouse extension (USBMOUSE.KXT) tells how it moves
 * (mouse_event); a program asks (mouse_get). Every task has a place of its
 * own for it, in the pixels of what its screen shows: the bitmap, or text
 * with 8 pixels to a cell. The pointer shows while a program uses the mouse.
 */
#ifndef SIXTYFOUR_MOUSE_H
#define SIXTYFOUR_MOUSE_H

#include <stdbool.h>
#include <stdint.h>
#include "drivers/video/video.h"
#include "shared/kernal.h"
#include "shared/kxt.h"

/* A task's. Its fields are for mouse.c. */
typedef struct {
    video_pointer_t *pointer;       /* its screen's */
    int64_t          x, y;          /* in parts of a pixel (mouse.c) */
    uint32_t         width, height; /* the size of what it is a place on; 0: no place yet */
    int32_t          wheel;
    bool             used;   /* the program uses the mouse */
    bool             hidden; /* it wants no pointer */
    bool             clip;
} mouse_t;

void mouse_use(mouse_t *m, video_pointer_t *pointer);
void mouse_show(mouse_t *m, video_pointer_t *pointer);

void mouse_add(void);
void mouse_event(const mouse_event_t *event);

int64_t mouse_get(kernal_mouse_t *out);
int64_t mouse_set(int32_t x, int32_t y, int32_t visible, int32_t clip);
void    mouse_end(void);

#endif
