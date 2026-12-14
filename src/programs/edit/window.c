/*
 * The editor's window and bars (Turbo Vision, src/tvision): a blue window
 * filling the desktop with the text in it, titled with the file's name; a
 * bar at the top with the program's name; and the status line at the
 * bottom, with the file, a star if it has changed, the cursor's line and
 * column, INS or OVR for the typing mode and where help is, or a message
 * instead. Questions are message boxes. Closing the window quits, as
 * CTRL+Q does.
 */
#include "edit.h"
#include "lib/lib.h"
#include "tvision/tvision.h"

/* The editor's window: a TWindow that knows the editor. */
typedef struct {
    tv_window_t window;
    editor_t   *ed;
} edit_window_t;

/* The status line, and the bar at the top: the status line's colours. */
typedef struct {
    tv_view_t view;
    editor_t *ed;
} bar_view_t;

static const char bar_palette[] = "\x02\x03\x04\x05\x06\x07"; /* as TStatusLine's */

static edit_window_t *window;

/**
 * Appends a field of the status line: the text, then spaces up to a width.
 *
 * @param bar    the line's text so far
 * @param size   size of bar in bytes
 * @param text   the field
 * @param width  the cells it takes at least, the spaces after it included
 */
static void add_field(char *bar, size_t size, const char *text, size_t width) {
    size_t end = strlen(bar) + width;
    text_append(bar, size, text);
    for (size_t len = strlen(bar); len < end && len + 1 < size; len++) {
        bar[len]     = ' ';
        bar[len + 1] = 0;
    }
}

/**
 * The status line's fields: the file's name and a star if it has changed,
 * the cursor's line (L:) and column (C:) and the typing mode.
 *
 * @param ed    the editor
 * @param bar   receives the fields
 * @param size  size of bar in bytes
 */
static void status_fields(const editor_t *ed, char *bar, size_t size) {
    char name[PATH_SIZE + 2] = " ";
    text_append(name, sizeof name, document_name(ed));
    text_append(name, sizeof name, ed->changed ? "*" : "");
    bar[0] = 0;
    add_field(bar, size, name, strlen(name) + 4 > 21 ? strlen(name) + 4 : 21);

    /* L:n and C:n count from 1. */
    char field[24] = "L:";
    format_number(field + 2, text_line_number(&ed->text, ed->cursor));
    add_field(bar, size, field, 10);
    format_number(field + 2, view_cursor_column(ed) + 1);
    field[0] = 'C';
    add_field(bar, size, field, 8);

    add_field(bar, size, ed->overwrite ? "OVR" : "INS", 8);
}

/**
 * Draws the status line: the help's hint while the help shows, else the
 * message, else the fields and the help key, F1 in the shortcut colour.
 *
 * @param v  the status line
 */
static void status_draw(tv_view_t *v) {
    const bar_view_t *s      = (const bar_view_t *)v;
    tv_color_t        normal = tv_get_color(v, 1);
    tv_draw_buffer_t  b;
    tv_move_char(&b, 0, ' ', normal, v->size.x);

    if (view_showing_help()) {
        tv_move_str(&b, 1, "Help: press any key to go back", normal);
    } else if (s->ed->message[0]) {
        tv_move_str(&b, 1, s->ed->message, normal);
    } else {
        char line[PATH_SIZE + 64];
        status_fields(s->ed, line, sizeof line);
        int n = tv_move_str(&b, 0, line, normal);
        tv_move_cstr(&b, n, "~F1~ Help", normal, tv_get_color(v, 3));
    }
    tv_write_line(v, 0, 0, v->size.x, 1, &b);
}

/**
 * Draws the bar at the top: the program's name.
 *
 * @param v  the bar
 */
static void title_draw(tv_view_t *v) {
    tv_draw_buffer_t b;
    tv_move_char(&b, 0, ' ', tv_get_color(v, 1), v->size.x);
    tv_move_str(&b, 1, "SIXTYFOUR EDIT", tv_get_color(v, 1));
    tv_write_line(v, 0, 0, v->size.x, 1, &b);
}

/**
 * The bars' palette: the status line's colours.
 *
 * @param v  the bar
 * @return   its palette
 */
static tv_palette_t bar_get_palette(const tv_view_t *v) {
    (void)v;
    return tv_palette(bar_palette, sizeof bar_palette - 1);
}

static const tv_vtable_t status_vtable = {
    .base        = &tv_view_vtable,
    .name        = "EditStatus",
    .draw        = status_draw,
    .get_palette = bar_get_palette,
};

static const tv_vtable_t title_vtable = {
    .base        = &tv_view_vtable,
    .name        = "EditTitle",
    .draw        = title_draw,
    .get_palette = bar_get_palette,
};

/**
 * Makes a bar of the program's top or bottom row.
 *
 * @param vt   its type
 * @param ed   the editor
 * @param row  the row
 * @return     the bar, or NULL without memory
 */
static bar_view_t *bar_new(const tv_vtable_t *vt, editor_t *ed, int row) {
    tv_rect_t   r   = tv_rect(0, row, tv_screen.cols, row + 1);
    bar_view_t *bar = tv_alloc_zero(sizeof *bar);
    if (bar) {
        tv_view_init(&bar->view, &r);
        bar->view.vt = vt;
        bar->ed      = ed;
        tv_insert(&tv_application->group, &bar->view);
    }
    return bar;
}

/**
 * Closing the window quits, after asking about unsaved changes; anything
 * else is a window's.
 *
 * @param v  the window
 * @param e  the event
 */
static void window_handle_event(tv_view_t *v, tv_event_t *e) {
    edit_window_t *w = (edit_window_t *)v;
    if (e->what == TV_EV_COMMAND && e->message.command == TV_CM_CLOSE
        && (e->message.info == NULL || e->message.info == v)) {
        tv_clear_event(v, e);
        if (command_quit(w->ed)) {
            tv_event_t quit      = { .what = TV_EV_COMMAND };
            quit.message.command = TV_CM_QUIT;
            tv_put_event(v, &quit);
        }
        return;
    }
    tv_window_handle_event(v, e);
}

static const tv_vtable_t window_vtable = {
    .base         = &tv_window_vtable,
    .name         = "EditWindow",
    .handle_event = window_handle_event,
};

/**
 * Makes the editor's views: the window with the text, filling the desktop,
 * and the bars at the top and bottom.
 *
 * @param ed  the editor
 * @return    false without memory for them
 */
bool view_create(editor_t *ed) {
    tv_rect_t r = tv_get_extent(&tv_desk_top->group.view);
    window      = tv_alloc_zero(sizeof *window);
    if (!window || !bar_new(&status_vtable, ed, tv_screen.rows - 1)
        || !bar_new(&title_vtable, ed, 0)) {
        return false;
    }
    tv_window_init(&window->window, &r, document_name(ed), 1);
    window->window.group.view.vt = &window_vtable;
    window->ed                   = ed;

    tv_rect_t  inside = tv_window_interior(&window->window);
    tv_view_t *text   = view_new(ed, &inside);
    if (!text) {
        return false;
    }
    tv_insert(&window->window.group, text);
    tv_insert(&tv_desk_top->group, &window->window.group.view);
    return true;
}

/**
 * After a change: the window's title follows the file's name, and the
 * screen is drawn again.
 *
 * @param ed  the editor
 */
void window_changed(const editor_t *ed) {
    const char *name = document_name(ed);
    if (window && (!window->window.title || strcmp(window->window.title, name) != 0)) {
        tv_window_set_title(&window->window, name);
    }
    tv_draw_view(&window->window.group.view);
}

/**
 * Asks a question in a message box.
 *
 * @param ed        the editor
 * @param question  the question, such as "Save changes?"
 * @param cancel    offer Cancel besides Yes and No
 * @return          'Y' or 'N', or 0 for Cancel (also ESC)
 */
int view_ask(editor_t *ed, const char *question, bool cancel) {
    uint16_t buttons = TV_MF_YES_BUTTON | TV_MF_NO_BUTTON | (cancel ? TV_MF_CANCEL_BUTTON : 0);
    ed->message[0]   = 0;
    uint16_t answer  = tv_message_box(question, TV_MF_CONFIRMATION | buttons);
    return answer == TV_CM_YES ? 'Y' : answer == TV_CM_NO ? 'N' : 0;
}
