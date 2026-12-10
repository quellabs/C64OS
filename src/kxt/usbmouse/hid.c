#include "kxt/usbmouse/hid.h"
#include "lib/lib.h"

/* Items: their type and tag, as in the first byte (6.2.2.4 to 6.2.2.8). */
#define ITEM_LONG       0xFE
#define ITEM_INPUT      0x80
#define ITEM_OUTPUT     0x90
#define ITEM_FEATURE    0xB0
#define ITEM_COLLECTION 0xA0
#define ITEM_END        0xC0
#define ITEM_PAGE       0x04
#define ITEM_MIN        0x14
#define ITEM_MAX        0x24
#define ITEM_SIZE       0x74
#define ITEM_ID         0x84
#define ITEM_COUNT      0x94
#define ITEM_PUSH       0xA4
#define ITEM_POP        0xB4
#define ITEM_USAGE      0x08
#define ITEM_USAGE_MIN  0x18
#define INPUT_CONSTANT  0x01
#define INPUT_RELATIVE  0x04
#define COLLECTION_APP  0x01

/* Usages, with their page in the upper half (HID usage tables). */
#define USAGE_POINTER 0x00010001
#define USAGE_MOUSE   0x00010002
#define USAGE_X       0x00010030
#define USAGE_Y       0x00010031
#define USAGE_WHEEL   0x00010038
#define USAGE_BUTTON  0x00090000 /* button n: this plus n */

#define USAGES_MAX 16
#define PUSHES_MAX 4
#define REPORT_MAX (64 * 8) /* bits; what lies beyond is ignored */

/* What holds for the items that follow, until changed. */
typedef struct {
    uint32_t page;
    int32_t  min, max;
    uint32_t size, count;
    uint8_t  id;
} globals_t;

typedef struct {
    globals_t now, pushed[PUSHES_MAX];
    uint32_t  pushes;

    /* For the next main item only: usages one by one, or from one on. */
    uint32_t usages[USAGES_MAX], usage_count;
    uint32_t usage_min;

    uint32_t depth;     /* collections it is in */
    uint32_t mouse;     /* the depth of the one that is the mouse; 0: none */
    uint16_t bits[256]; /* bits so far in each report, by ID */
} parser_t;

/**
 * The usage of one of an input item's values.
 *
 * @param p  the parser
 * @param i  which value, from 0
 * @return   the usage, with its page; the last one given goes for the rest
 */
static uint32_t usage_of(const parser_t *p, uint32_t i) {
    if (p->usage_count == 0) {
        return p->usage_min + i;
    }
    return p->usages[i < p->usage_count ? i : p->usage_count - 1];
}

/**
 * The place for a usage's value.
 *
 * @param m      the mouse
 * @param usage  the usage, with its page
 * @return       the field, or NULL for one a mouse does not need
 */
static hid_field_t *field_for(hid_mouse_t *m, uint32_t usage) {
    switch (usage) {
    case USAGE_X:
        return &m->x;
    case USAGE_Y:
        return &m->y;
    case USAGE_WHEEL:
        return &m->wheel;
    default:
        if (usage > USAGE_BUTTON && usage <= USAGE_BUTTON + HID_BUTTONS) {
            return &m->buttons[usage - USAGE_BUTTON - 1];
        }
        return NULL;
    }
}

/**
 * Takes in an input item: values of a report.
 *
 * @param p      the parser
 * @param m      the mouse; receives the places of its values
 * @param flags  the item's flags
 */
static void input(parser_t *p, hid_mouse_t *m, uint32_t flags) {
    const globals_t *g    = &p->now;
    uint16_t        *bits = &p->bits[g->id];
    if (g->size == 0 || g->size > REPORT_MAX) {
        return;
    }

    for (uint32_t i = 0; i < g->count && *bits + g->size <= REPORT_MAX; i++) {
        /* Outside the mouse's collection, or padding: only counted. */
        bool         wanted = p->mouse && !(flags & INPUT_CONSTANT) && g->size <= 32;
        hid_field_t *f      = wanted ? field_for(m, usage_of(p, i)) : NULL;
        if (f && !f->bits) {
            *f = (hid_field_t){ .id       = g->id,
                                .bits     = (uint8_t)g->size,
                                .at       = (uint16_t)(*bits + (g->id ? 8 : 0)),
                                .min      = g->min,
                                .max      = g->max,
                                .relative = (flags & INPUT_RELATIVE) != 0 };
        }
        *bits = (uint16_t)(*bits + g->size);
    }
}

/**
 * Takes in the start or the end of a collection.
 *
 * @param p      the parser
 * @param start  true for the start
 * @param type   what kind of collection starts
 */
static void collection(parser_t *p, bool start, uint32_t type) {
    if (!start) {
        p->mouse = p->mouse == p->depth ? 0 : p->mouse;
        p->depth -= p->depth > 0;
        return;
    }

    p->depth++;
    uint32_t usage = usage_of(p, 0);
    if (!p->mouse && type == COLLECTION_APP && (usage == USAGE_MOUSE || usage == USAGE_POINTER)) {
        p->mouse = p->depth;
    }
}

/**
 * Takes in a global item: what holds from here on.
 *
 * @param p       the parser
 * @param item    which
 * @param value   its value
 * @param number  its value as a signed number
 */
static void global(parser_t *p, uint32_t item, uint32_t value, int32_t number) {
    globals_t *g = &p->now;
    switch (item) {
    case ITEM_PAGE:
        g->page = value;
        break;
    case ITEM_MIN:
        g->min = number;
        break;
    case ITEM_MAX:
        g->max = number;
        break;
    case ITEM_SIZE:
        g->size = value;
        break;
    case ITEM_ID:
        g->id = (uint8_t)value;
        break;
    case ITEM_COUNT:
        g->count = value;
        break;
    case ITEM_PUSH:
        if (p->pushes < PUSHES_MAX) {
            p->pushed[p->pushes++] = *g;
        }
        break;
    case ITEM_POP:
        if (p->pushes > 0) {
            *g = p->pushed[--p->pushes];
        }
        break;
    default: /* units and the like */
        break;
    }
}

/**
 * Takes in a usage: what the next main item's values mean.
 *
 * @param p      the parser
 * @param first  true for the first of a range, false for one of a list
 * @param value  the usage; with its page if it has four bytes
 * @param bytes  how many it has
 */
static void usage(parser_t *p, bool first, uint32_t value, uint32_t bytes) {
    value = bytes == 4 ? value : p->now.page << 16 | value;
    if (first) {
        p->usage_min = value;
    } else if (p->usage_count < USAGES_MAX) {
        p->usages[p->usage_count++] = value;
    }
}

/**
 * Takes in an item.
 *
 * @param p      the parser
 * @param m      the mouse
 * @param item   which
 * @param value  its value
 * @param bytes  how many bytes that has
 */
static void take_item(parser_t *p, hid_mouse_t *m, uint32_t item, uint32_t value, uint32_t bytes) {
    /* Its sign is its top bit. */
    uint32_t sign = bytes ? 1u << (bytes * 8 - 1) : 0;

    switch (item) {
    case ITEM_USAGE:
    case ITEM_USAGE_MIN:
        usage(p, item == ITEM_USAGE_MIN, value, bytes);
        return;
    case ITEM_INPUT:
        input(p, m, value);
        break;
    case ITEM_COLLECTION:
    case ITEM_END:
        collection(p, item == ITEM_COLLECTION, value);
        break;
    case ITEM_OUTPUT:
    case ITEM_FEATURE:
        break;
    default:
        global(p, item, value, (int32_t)((value ^ sign) - sign));
        return;
    }

    /* A main item uses up the usages before it. */
    p->usage_count = 0;
    p->usage_min   = 0;
}

/**
 * Reads a report descriptor, looking for a mouse: a thing with an X and a Y,
 * in one report, in a collection that says it is a mouse or a pointer.
 *
 * @param data   the descriptor
 * @param size   its length
 * @param mouse  receives where its values are
 * @return       false if there is no mouse in it
 */
bool hid_parse_mouse(const uint8_t *data, uint32_t size, hid_mouse_t *mouse) {
    parser_t p;
    memset(&p, 0, sizeof p);
    memset(mouse, 0, sizeof *mouse);

    for (uint32_t at = 0; at < size;) {
        uint8_t  head  = data[at++];
        uint32_t bytes = head & 3;
        bytes          = bytes == 3 ? 4 : bytes;

        /* A long item has its length in the next byte; none are known. */
        if (head == ITEM_LONG) {
            at += at < size ? 2u + data[at] : 1;
            continue;
        }
        if (bytes > size - at) {
            break;
        }

        uint32_t value = 0;
        for (uint32_t i = 0; i < bytes; i++) {
            value |= (uint32_t)data[at + i] << (8 * i);
        }
        at += bytes;
        take_item(&p, mouse, head & 0xFCu, value, bytes);
    }

    const hid_field_t *x = &mouse->x, *y = &mouse->y;
    return x->bits && y->bits && x->id == y->id && x->relative == y->relative
           && (x->relative || (x->max > x->min && y->max > y->min));
}

/**
 * Reads a value from a report.
 *
 * @param m       the mouse
 * @param f       where the value is
 * @param report  the report
 * @param length  its length in bytes
 * @return        the value, 0 if it is not there
 */
static int32_t value_of(const hid_mouse_t *m, const hid_field_t *f, const uint8_t *report,
                        uint32_t length) {
    if (!f->bits || f->id != m->x.id || (uint32_t)f->at + f->bits > length * 8) {
        return 0;
    }

    uint32_t v = 0;
    for (uint32_t i = 0; i < f->bits; i++) {
        uint32_t at = f->at + i;
        v |= (uint32_t)(report[at / 8] >> at % 8 & 1) << i;
    }
    uint32_t sign = f->min < 0 ? 1u << (f->bits - 1) : 0;
    return (int32_t)((v ^ sign) - sign);
}

/**
 * A place, as a fraction of 65536, from a value.
 *
 * @param f      the value's field
 * @param value  the value
 * @return       0 to 65535
 */
static int32_t fraction(const hid_field_t *f, int32_t value) {
    value = value < f->min ? f->min : value > f->max ? f->max : value;
    return (int32_t)(((int64_t)value - f->min) * 65535 / ((int64_t)f->max - f->min));
}

/**
 * Reads a report.
 *
 * @param mouse   the mouse
 * @param report  the report
 * @param length  its length in bytes
 * @param event   receives what it says
 * @return        false if it is another report than the mouse's
 */
bool hid_read_mouse(const hid_mouse_t *mouse, const uint8_t *report, uint32_t length,
                    mouse_event_t *event) {
    const hid_field_t *x = &mouse->x, *y = &mouse->y;
    if (length == 0 || (x->id && report[0] != x->id) || (uint32_t)x->at + x->bits > length * 8
        || (uint32_t)y->at + y->bits > length * 8) {
        return false;
    }

    *event = (mouse_event_t){ .x        = value_of(mouse, x, report, length),
                              .y        = value_of(mouse, y, report, length),
                              .absolute = !x->relative,
                              .wheel    = value_of(mouse, &mouse->wheel, report, length) };
    if (event->absolute) {
        event->x = fraction(x, event->x);
        event->y = fraction(y, event->y);
    }
    for (uint32_t i = 0; i < HID_BUTTONS; i++) {
        event->buttons |= (uint32_t)(value_of(mouse, &mouse->buttons[i], report, length) != 0) << i;
    }
    return true;
}
