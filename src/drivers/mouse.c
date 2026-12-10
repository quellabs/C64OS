#include "drivers/mouse.h"
#include "arch/x86_64/cpu.h"

#define PART 256 /* parts of a pixel a place is kept in */

static mouse_t *mine;    /* the running task's (mouse_use) */
static mouse_t *shown;   /* the visible task's (mouse_show) */
static uint32_t buttons; /* the ones that are down */
static bool     found;   /* there is a mouse */

/**
 * Makes a task's state the one programs ask for: the running task's.
 *
 * @param m        the state; kept in use until the next call
 * @param pointer  its screen's pointer
 */
void mouse_use(mouse_t *m, video_pointer_t *pointer) {
    mine       = m;
    m->pointer = pointer;
}

/**
 * Makes a task's state the one the mouse moves: the visible task's.
 *
 * @param m        the state; kept in use until the next call
 * @param pointer  its screen's pointer
 */
void mouse_show(mouse_t *m, video_pointer_t *pointer) {
    shown      = m;
    m->pointer = pointer;
}

/**
 * Notes that a mouse was found.
 */
void mouse_add(void) {
    found = true;
}

/**
 * Keeps a number from 0 up to another.
 *
 * @param v    the number
 * @param end  the one it must stay below
 * @return     the number, or the nearest there is
 */
static int64_t within(int64_t v, int64_t end) {
    return v < 0 ? 0 : v >= end ? end - 1 : v;
}

/**
 * Moves the mouse to a place, the nearest one there is.
 *
 * @param m  the state, with the size the place is on
 * @param x  across, in parts of a pixel
 * @param y  down
 */
static void place(mouse_t *m, int64_t x, int64_t y) {
    m->x          = within(x, (int64_t)m->width * PART);
    m->y          = within(y, (int64_t)m->height * PART);
    m->pointer->x = (uint32_t)(m->x / PART);
    m->pointer->y = (uint32_t)(m->y / PART);
}

/**
 * Fits the mouse's place to the size of what the screen shows: as far
 * across and down as it was, or in the middle at first.
 *
 * @param m       the state
 * @param width   the size, in pixels
 * @param height  the same
 */
static void fit(mouse_t *m, uint32_t width, uint32_t height) {
    if (width == m->width && height == m->height) {
        return;
    }
    bool    placed = m->width && m->height;
    int64_t x      = placed ? m->x * width / m->width : (int64_t)width * PART / 2;
    int64_t y      = placed ? m->y * height / m->height : (int64_t)height * PART / 2;

    m->width  = width;
    m->height = height;
    place(m, x, y);
}

/**
 * Takes in what a mouse says: how far it moved, or for a tablet where on
 * the monitor it is.
 *
 * @param event  what it says
 */
void mouse_event(const mouse_event_t *event) {
    uint64_t            flags = cpu_irq_save();
    const video_view_t *v     = video_view();
    if (v->width && v->height && v->area_w && v->area_h) {
        fit(shown, v->width, v->height);

        /* Monitor pixels, which may be smaller or larger than the screen's own. */
        int64_t across = (int64_t)v->width * PART, down = (int64_t)v->height * PART;
        if (event->absolute) {
            int64_t x = (int64_t)event->x * v->screen_w / 65536 - v->area_x;
            int64_t y = (int64_t)event->y * v->screen_h / 65536 - v->area_y;
            place(shown, x * across / v->area_w, y * down / v->area_h);
        } else {
            place(shown, shown->x + event->x * across / v->area_w,
                  shown->y + event->y * down / v->area_h);
        }
    }
    shown->wheel += event->wheel;
    buttons = event->buttons;
    cpu_irq_restore(flags);
}

/**
 * Shows the pointer, or not, as the running task's program wants.
 */
static void show_pointer(void) {
    video_show_pointer(mine->used && !mine->hidden);
}

/**
 * Notes that the running task's program uses the mouse, and fits its place
 * to the screen. Turns interrupts off, so that the mouse lies still.
 *
 * @return  what to give cpu_irq_restore
 */
static uint64_t begin(void) {
    if (!mine->used) {
        mine->used = true;
        show_pointer();
    }

    uint32_t width, height;
    uint64_t flags = cpu_irq_save();
    video_contents(&width, &height);
    fit(mine, width, height);
    return flags;
}

/**
 * Parts of a pixel in what programs count the mouse's place in.
 *
 * @return  how many: a character cell's in text mode, else a pixel's
 */
static int64_t unit(void) {
    return video_mode() == SCREEN_MODE_TEXT ? PART * 8 : PART;
}

/**
 * KERNAL_MOUSE_GET: where the mouse is. In text mode in character cells,
 * otherwise in the bitmap's pixels.
 *
 * @param out  receives it
 * @return     0, or KERNAL_ERR_NO_MOUSE if there is none, or the running
 *             task is not on the monitor
 */
int64_t mouse_get(kernal_mouse_t *out) {
    if (!found || mine != shown) {
        return KERNAL_ERR_NO_MOUSE;
    }

    uint64_t flags = begin();
    *out           = (kernal_mouse_t){ .x       = (int32_t)(mine->x / unit()),
                                       .y       = (int32_t)(mine->y / unit()),
                                       .wheel   = mine->wheel,
                                       .buttons = buttons,
                                       .clip    = mine->clip };
    cpu_irq_restore(flags);
    return 0;
}

/**
 * KERNAL_MOUSE_SET: moves the mouse, and shows or hides its pointer.
 *
 * @param x        where to, as KERNAL_MOUSE_GET says it; KERNAL_MOUSE_KEEP
 *                 to leave it
 * @param y        the same
 * @param visible  1: show the pointer; 0: hide it; below 0: leave it
 * @param clip     1 or 0: what KERNAL_MOUSE_GET then says of it (the mouse
 *                 cannot leave the screen either way); below 0: leave it
 * @return         0, or KERNAL_ERR_NO_MOUSE
 */
int64_t mouse_set(int32_t x, int32_t y, int32_t visible, int32_t clip) {
    if (!found) {
        return KERNAL_ERR_NO_MOUSE;
    }
    if (visible >= 0) {
        mine->used   = true;
        mine->hidden = visible == 0;
        show_pointer();
    }

    uint64_t flags = begin();
    mine->clip     = clip >= 0 ? clip > 0 : mine->clip;
    place(mine, x == KERNAL_MOUSE_KEEP ? mine->x : x * unit(),
          y == KERNAL_MOUSE_KEEP ? mine->y : y * unit());
    cpu_irq_restore(flags);
    return 0;
}

/**
 * KERNAL_MOUSE_END: the running task's program no longer uses the mouse:
 * the pointer goes, and the wheel and the rest are as at first.
 */
void mouse_end(void) {
    mine->used   = false;
    mine->hidden = false;
    mine->clip   = false;
    mine->wheel  = 0;
    show_pointer();
}
