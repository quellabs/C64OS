/*
 * DRAW (docs/basic.md, "The screen"): a pen moved by the commands of a
 * string, drawing as it goes, as FreeBASIC's DRAW has them. BASIC's own
 * drawing, on the bitmap's surface; the KERNAL has no part in it.
 *
 * The pen starts at the last point and leaves it where it ends. U, D, L,
 * R and the slants E, F, G, H move it a number of steps (1 if no number
 * follows); M x,y moves it to a point, or by an offset if x has a sign.
 * B before a move moves without drawing, N moves back after drawing.
 * C n sets the colour (the foreground's, which stays), S n the scale (n
 * quarters of a pixel a step), A n and TA n the angle all moves turn by
 * (A in quarter turns, TA in degrees); scale and angle stay for the next
 * DRAW too. P n, b paints at the pen, as PAINT does; X n runs the string
 * at address n (VARPTR of a STRING) at that place.
 *
 * As in fbc, a character that is no command is passed over, and a
 * command lacking its number ends the string there: the pen's place is
 * then not kept as the last point.
 *
 * DRAW draws on an image or on the screen, cut to the view; as fbc's
 * manual says, a window does not change its coordinates, and they count
 * from the screen's corner, after VIEW too (VIEW SCREEN's).
 */
#include "basic/interpreter/number.h"
#include "basic/interpreter/runtime.h"

#define PI_DEGREES 0.017453292519943295769 /* pi / 180, in a double as fbc's */
#define NESTED_MAX 64                      /* strings X may run within each other */

/* A pen moving through a string's commands. */
typedef struct {
    interp_t       *in;
    const canvas_t *c;        /* what it draws on */
    const char     *at, *end; /* the commands still to run */
    float           x, y;     /* the pen */
    bool            draw;     /* B not given: the next move draws */
    bool            stay;     /* N given: the next move goes back */
    int             nested;   /* how many X's this string runs within */
    uint32_t        line;
} pen_t;

/**
 * Reads a command's number: signs and blanks before it (each - turning
 * it negative or back), then its digits.
 *
 * @param p  the pen, at the number
 * @param n  receives it
 * @return   false if no digit came
 */
static bool number(pen_t *p, int64_t *n) {
    bool negative = false;
    while (p->at < p->end && (*p->at == ' ' || *p->at == '\t' || *p->at == '+' || *p->at == '-')) {
        negative ^= *p->at++ == '-';
    }
    bool     digits = false;
    uint64_t v      = 0;
    for (; p->at < p->end && *p->at >= '0' && *p->at <= '9'; p->at++) {
        v      = v * 10 + (uint64_t)(*p->at - '0');
        digits = true;
    }
    *n = negative ? -(int64_t)v : (int64_t)v;
    return digits;
}

/**
 * The sine of an angle in whole degrees, as a SINGLE; exact at the
 * quarter turns.
 *
 * @param angle  the angle, 0 to 359
 * @return       its sine
 */
static float sine(int angle) {
    switch (angle) {
    case 0:
    case 180:
        return 0;
    case 90:
        return 1;
    case 270:
        return -1;
    default:
        return (float)number_sin((float)angle * PI_DEGREES);
    }
}

/**
 * The cosine of an angle in whole degrees, as a SINGLE; exact at the
 * quarter turns.
 *
 * @param angle  the angle, 0 to 359
 * @return       its cosine
 */
static float cosine(int angle) {
    switch (angle) {
    case 0:
        return 1;
    case 90:
    case 270:
        return 0;
    case 180:
        return -1;
    default:
        return (float)number_cos((float)angle * PI_DEGREES);
    }
}

/**
 * An angle in whole degrees brought to 0 to 359.
 *
 * @param angle  the angle
 * @return       it, turned by whole turns
 */
static int whole_turns(int angle) {
    int a = angle % 360;
    return a < 0 ? a + 360 : a;
}

/**
 * A pen's coordinate's pixel: rounded to the nearest, halves away from 0.
 *
 * @param v  the coordinate
 * @return   the pixel's column or row
 */
static int64_t nearest(float v) {
    return v > 0 ? (int64_t)(v + 0.5) : (int64_t)(v - 0.5);
}

/**
 * Moves the pen to a point, drawing a line there unless B came before,
 * and going back after it if N did: in the screen's pixels, the canvas's
 * corner taken off. A line beyond src/gfx's range is ILLEGAL FUNCTION
 * CALL.
 *
 * @param p   the pen
 * @param x2  the point's x
 * @param y2  its y
 */
static void move_to(pen_t *p, float x2, float y2) {
    if (p->draw) {
        int64_t a = nearest(p->x) - p->c->x, b = nearest(p->y) - p->c->y;
        int64_t c = nearest(x2) - p->c->x, d = nearest(y2) - p->c->y;
        bool    in_range = a >= -GFX_COORD_MAX && a <= GFX_COORD_MAX && b >= -GFX_COORD_MAX
                           && b <= GFX_COORD_MAX && c >= -GFX_COORD_MAX && c <= GFX_COORD_MAX
                           && d >= -GFX_COORD_MAX && d <= GFX_COORD_MAX;
        if (!in_range) {
            interp_raise(p->in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, p->line);
        }
        gfx_line(&p->c->s, (int32_t)a, (int32_t)b, (int32_t)c, (int32_t)d, p->in->fg);
    }
    if (!p->stay) {
        p->x = x2;
        p->y = y2;
    }
    p->draw = true;
    p->stay = false;
}

/**
 * Runs U, D, L, R, E, F, G or H: a move in a direction, turned by the
 * angle, of a number of steps times the scale. A slant moves as far
 * across as down.
 *
 * @param p        the pen, after the letter
 * @param quarter  the quarter turns from the right the letter points
 *                 (R and E 0, U and H 1, L and G 2, D and F 3)
 * @param slant    whether it is a slant (E, F, G or H)
 */
static void direction(pen_t *p, int quarter, bool slant) {
    int64_t steps;
    if (!number(p, &steps)) {
        steps = 1;
    }
    int   angle = whole_turns(quarter * 90 + p->in->graphics.draw_angle);
    float dx    = (float)steps * p->in->graphics.draw_scale * cosine(angle);
    float dy    = (float)steps * p->in->graphics.draw_scale * -sine(angle);
    if (slant) {
        move_to(p, p->x + (dx + dy), p->y + (dy - dx));
    } else {
        move_to(p, p->x + dx, p->y + dy);
    }
}

/**
 * Runs M x,y: to a point, or with a sign before x by an offset from the
 * pen, turned by the angle and times the scale.
 *
 * @param p  the pen, after the M
 * @return   false if a number or the comma is missing
 */
static bool move_command(pen_t *p) {
    while (p->at < p->end && (*p->at == ' ' || *p->at == '\t')) {
        p->at++;
    }
    bool    offset = p->at < p->end && (*p->at == '+' || *p->at == '-');
    int64_t mx, my;
    if (!number(p, &mx) || p->at >= p->end || *p->at++ != ',' || !number(p, &my)) {
        return false;
    }

    /* An offset turns with the angle: x along it, y across it. */
    float x2 = (float)mx, y2 = (float)my;
    if (offset) {
        float scale = p->in->graphics.draw_scale;
        float ax = cosine(p->in->graphics.draw_angle), ay = -sine(p->in->graphics.draw_angle);
        float dx = x2, dy = y2;
        x2 = ((dx * ax) - (dy * ay)) * scale + p->x;
        y2 = ((dy * ax) + (dx * ay)) * scale + p->y;
    }
    move_to(p, x2, y2);
    return true;
}

static bool run_commands(pen_t *p);

/**
 * Runs X n: the commands of the STRING whose descriptor is at address n,
 * from the pen's place, which they move on. A pointer's checks apply to
 * the address.
 *
 * @param p  the pen, after the X
 * @return   false if the number is missing
 */
static bool run_string(pen_t *p) {
    int64_t address;
    if (!number(p, &address)) {
        return false;
    }
    if (p->nested >= NESTED_MAX) {
        interp_raise(p->in, BASIC_ERR_OUT_OF_MEMORY, p->line);
    }
    pointer_check(p->in, (uint64_t)address, sizeof(fb_string_t), p->line);
    const fb_string_t *d = descriptor_at(p->in->heap, (uint8_t *)(uintptr_t)address);

    /* The string runs as a DRAW of its own, with the pen's place. */
    p->in->graphics.x = p->x;
    p->in->graphics.y = p->y;
    graphics_draw(p->in, p->c, d->data ? d->data : "", d->data ? (size_t)d->length : 0,
                  p->nested + 1, p->line);
    p->x = p->in->graphics.x;
    p->y = p->in->graphics.y;
    return true;
}

/**
 * Runs P n [, b]: PAINT at the pen with colour n, as far as colour b (n
 * if left out). The pen's pixel is the one the lines take; fbc's goes
 * through a window, which the lines do not (see "Where fbc has a bug").
 *
 * @param p  the pen, after the P
 * @return   false if a number is missing
 */
static bool paint_command(pen_t *p) {
    int64_t colour, border;
    if (!number(p, &colour)) {
        return false;
    }
    border = colour;
    if (p->at < p->end && *p->at == ',') {
        p->at++;
        if (!number(p, &border)) {
            return false;
        }
    }

    /* PAINT's point is the last point, while the string goes on. */
    p->in->graphics.x = p->x;
    p->in->graphics.y = p->y;
    graphics_paint(p->in, p->c, (int32_t)(nearest(p->x) - p->c->x),
                   (int32_t)(nearest(p->y) - p->c->y), graphics_mask(p->in, (uint32_t)colour),
                   graphics_mask(p->in, (uint32_t)border), NULL, p->line);
    return true;
}

/**
 * Runs C, S, A or TA: the colour, the scale or the angle.
 *
 * @param p       the pen, after the letter (and the A of TA)
 * @param letter  C, S, A, or T for TA
 * @return        false if the number is missing
 */
static bool setting(pen_t *p, char letter) {
    int64_t n;
    if (!number(p, &n)) {
        return false;
    }
    graphics_t *g = &p->in->graphics;
    if (letter == 'C') {
        p->in->fg = graphics_mask(p->in, (uint32_t)n);
        graphics_colors(p->in);
    } else if (letter == 'S') {
        g->draw_scale = (float)((float)n / 4.0);
    } else if (letter == 'A') {
        g->draw_angle = (int)(n & 3) * 90;
    } else {
        g->draw_angle = whole_turns((int)n);
    }
    return true;
}

/**
 * Runs one command, from its letter.
 *
 * @param p  the pen, after the letter
 * @param c  the letter, in capitals
 * @return   false if the string ends here: a number is missing
 */
static bool command(pen_t *p, char c) {
    static const char directions[] = "RUL"
                                     "D"
                                     "EHGF";
    switch (c) {
    case 'B':
        p->draw = false;
        return true;
    case 'N':
        p->stay = true;
        return true;
    case 'C':
    case 'S':
    case 'A':
        return setting(p, c);
    case 'T':
        return p->at < p->end && (*p->at++ | 0x20) == 'a' && setting(p, 'T');
    case 'M':
        return move_command(p);
    case 'P':
        return paint_command(p);
    case 'X':
        return run_string(p);
    default:
        break;
    }

    /* The directions; anything else is passed over. */
    for (int i = 0; i < 8; i++) {
        if (directions[i] == c) {
            direction(p, i % 4, i >= 4);
        }
    }
    return true;
}

/**
 * Runs a string's commands in turn.
 *
 * @param p  the pen
 * @return   false if one lacked its number, which ends the string
 */
static bool run_commands(pen_t *p) {
    while (p->at < p->end && *p->at) {
        char c = *p->at++;
        if (!command(p, (char)(c >= 'a' && c <= 'z' ? c - 32 : c))) {
            return false;
        }
    }
    return true;
}

/**
 * Runs a DRAW string, the pen starting at the last point and leaving it
 * where it ends; a string cut short by a missing number leaves the last
 * point as it was. It ends at a NUL, as fbc's does.
 *
 * @param in      the interpreter
 * @param c       what it draws on
 * @param text    the commands
 * @param length  their length
 * @param nested  how many X's it runs within
 * @param line    the program line, for errors
 */
void graphics_draw(interp_t *in, const canvas_t *c, const char *text, size_t length, int nested,
                   uint32_t line) {
    pen_t p = { .in     = in,
                .c      = c,
                .at     = text,
                .end    = text + length,
                .x      = in->graphics.x,
                .y      = in->graphics.y,
                .draw   = true,
                .nested = nested,
                .line   = line };
    if (run_commands(&p)) {
        in->graphics.x = p.x;
        in->graphics.y = p.y;
    }
}

/**
 * Runs DRAW [image,] commands: a string of the pen's commands. Only in a
 * graphics mode.
 *
 * @param in    the interpreter
 * @param node  the DRAW
 */
void exec_draw(interp_t *in, const ast_node_t *node) {
    canvas_t c;
    graphics_canvas(in, node->body, &c, node->line);
    basic_string_t *text = eval_string(in, node->a);
    if (text) {
        graphics_draw(in, &c, text->text, text->length, 0, node->line);
    }
    string_release(in->heap, text);
}
