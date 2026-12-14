/*
 * The text view (Turbo Vision, src/tvision): the text in the editor's
 * window, from the window's first line and left column on. Keys and clicks
 * come to it as events; a key goes to editor_key (main.c), a click puts
 * the cursor where it was. F1 shows the keys in place of the text.
 */
#include "edit.h"
#include "lib/lib.h"
#include "tvision/tvision.h"

/* The text: its colours are its window's (TEditor's palette). */
typedef struct {
    tv_view_t view;
    editor_t *ed;
    bool      help; /* the keys are shown instead of the text */
} text_view_t;

static const char text_palette[] = "\x06\x07"; /* the window's text: normal, selected */

static text_view_t *text_view;

/* The help, one line per row; an empty string is an empty row. */
static const char *const HELP_LINES[] = {
    "Moving",
    "  Arrows          move the cursor; it may go past a line's end",
    "  Home / End      start / end of the line",
    "  PgUp / PgDn     a screen up / down",
    "  Mouse           click to put the cursor there; drag the window's",
    "                  top line to move it, its corner to size it",
    "",
    "Editing",
    "  Return          new line, indented like the one before",
    "  Tab             spaces up to the next tab stop",
    "  Backspace / Del delete before / at the cursor",
    "  Insert          switch between insert (INS) and overwrite (OVR)",
    "",
    "Files",
    "  Ctrl+O          open",
    "  Ctrl+S          save",
    "  Ctrl+W          save as",
    "  Ctrl+N          new",
    "  Ctrl+Q          quit",
    "  F1              this help",
};

/**
 * How many rows show text.
 *
 * @return  rows
 */
uint32_t view_text_rows(void) {
    return (uint32_t)text_view->view.size.y;
}

/**
 * How many columns show text.
 *
 * @return  columns
 */
static uint32_t text_cols(void) {
    return (uint32_t)text_view->view.size.x;
}

/**
 * The screen column the cursor shows in. At the end of a line the cursor
 * may stand past the line's last character, in empty space; anywhere else
 * it is at its character.
 *
 * @param ed  the editor
 * @return    the column, from 0
 */
size_t view_cursor_column(const editor_t *ed) {
    size_t at = text_column(&ed->text, ed->cursor);
    if (ed->cursor == text_line_end(&ed->text, ed->cursor) && ed->col > at) {
        return ed->col;
    }
    return at;
}

/**
 * Moves the window on the text so that the cursor is in it: whole lines up
 * and down, columns left and right.
 *
 * @param ed  the editor
 */
static void scroll(editor_t *ed) {
    size_t line = text_line_start(&ed->text, ed->cursor);

    /* Up: the cursor's line becomes the first; down: the last. */
    if (line < ed->top) {
        ed->top = line;
    } else {
        size_t below = text_lines_between(&ed->text, ed->top, line);
        for (; below >= view_text_rows(); below--) {
            ed->top = text_next_line(&ed->text, ed->top);
        }
    }

    /* Sideways: the whole text moves, so the cursor's column is in view. */
    size_t col = view_cursor_column(ed);
    if (col < ed->left) {
        ed->left = col;
    } else if (col >= ed->left + text_cols()) {
        ed->left = col - text_cols() + 1;
    }
}

/**
 * Draws one line of the text on a row of the view, tabs as spaces, from
 * the window's left column on.
 *
 * @param v      the text view
 * @param row    the row
 * @param start  the line's start, or NO_POSITION for a row past the end
 */
static void draw_line(const tv_view_t *v, int row, size_t start) {
    const editor_t  *ed     = ((const text_view_t *)v)->ed;
    size_t           length = buffer_length(&ed->text);
    size_t           col    = 0;
    int              x      = 0;
    tv_draw_buffer_t b;
    tv_move_char(&b, 0, ' ', tv_get_color(v, 1), v->size.x);

    /* Each byte fills one column, a tab up to the next tab stop; only the
     * columns inside the window are drawn. */
    for (size_t pos = start; start != NO_POSITION && pos < length && x < v->size.x; pos++) {
        char c = buffer_at(&ed->text, pos);
        if (c == '\n') {
            break;
        }
        size_t next = c == '\t' ? (col / TAB_WIDTH + 1) * TAB_WIDTH : col + 1;
        for (; col < next && x < v->size.x; col++) {
            if (col >= ed->left) {
                tv_put_char(&b, x++, c == '\t' ? ' ' : c);
            }
        }
    }
    tv_write_line(v, 0, row, v->size.x, 1, &b);
}

/**
 * Draws the help in place of the text.
 *
 * @param v  the text view
 */
static void draw_help(const tv_view_t *v) {
    const int count = (int)(sizeof HELP_LINES / sizeof HELP_LINES[0]);
    for (int row = 0; row < v->size.y; row++) {
        tv_draw_buffer_t b;
        tv_move_char(&b, 0, ' ', tv_get_color(v, 1), v->size.x);
        tv_move_str(&b, 1, row < count ? HELP_LINES[row] : "", tv_get_color(v, 1));
        tv_write_line(v, 0, row, v->size.x, 1, &b);
    }
}

/**
 * Draws the text from the window's first line, or the help, and puts the
 * cursor at its place in the text.
 *
 * @param v  the text view
 */
static void text_draw(tv_view_t *v) {
    text_view_t *t = (text_view_t *)v;
    if (t->help) {
        draw_help(v);
        return;
    }
    editor_t *ed = t->ed;
    scroll(ed);

    size_t line = ed->top;
    for (int row = 0; row < v->size.y; row++) {
        draw_line(v, row, line);
        line = line == NO_POSITION ? line : text_next_line(&ed->text, line);
    }
    size_t col = view_cursor_column(ed) - ed->left;
    v->cursor  = tv_point((int)col, (int)text_lines_between(&ed->text, ed->top, ed->cursor));
}

/**
 * Puts the cursor where the mouse was clicked: on the line of that row (or
 * the last line), at that column, even past the line's end.
 *
 * @param ed     the editor
 * @param where  the cell in the text view
 */
static void click(editor_t *ed, tv_point_t where) {
    size_t line = ed->top;
    for (int row = 0; row < where.y; row++) {
        size_t next = text_next_line(&ed->text, line);
        if (next == NO_POSITION) {
            break;
        }
        line = next;
    }
    ed->col    = ed->left + (size_t)where.x;
    ed->cursor = text_at_column(&ed->text, line, ed->col);
}

/**
 * Keys go to the editor, clicks put the cursor; when the editor is to end
 * the program gets TV_CM_QUIT.
 *
 * @param v  the text view
 * @param e  the event
 */
static void text_handle_event(tv_view_t *v, tv_event_t *e) {
    editor_t *ed = ((text_view_t *)v)->ed;
    tv_view_handle_event(v, e);
    if (e->what == TV_EV_MOUSE_DOWN) {
        click(ed, tv_make_local(v, e->mouse.where));
    } else if (e->what == TV_EV_KEYDOWN) {
        ed->message[0] = 0;
        if (!editor_key(ed, keys_without_shift(e->key.key_code))) { /* no selection yet */
            tv_event_t quit      = { .what = TV_EV_COMMAND };
            quit.message.command = TV_CM_QUIT;
            tv_put_event(v, &quit);
        }
    } else {
        return;
    }
    tv_clear_event(v, e);
    window_changed(ed);
}

/**
 * The text's palette: its window's text colours.
 *
 * @param v  the text view
 * @return   its palette
 */
static tv_palette_t text_get_palette(const tv_view_t *v) {
    (void)v;
    return tv_palette(text_palette, sizeof text_palette - 1);
}

static const tv_vtable_t text_vtable = {
    .base         = &tv_view_vtable,
    .name         = "EditText",
    .draw         = text_draw,
    .handle_event = text_handle_event,
    .get_palette  = text_get_palette,
};

/**
 * Makes the text view.
 *
 * @param ed      the editor
 * @param bounds  its place in the window
 * @return        the view, or NULL without memory
 */
tv_view_t *view_new(editor_t *ed, const tv_rect_t *bounds) {
    text_view = tv_alloc_zero(sizeof *text_view);
    if (!text_view) {
        return NULL;
    }
    tv_view_init(&text_view->view, bounds);
    text_view->view.vt = &text_vtable;
    text_view->view.options |= TV_OF_SELECTABLE;
    text_view->view.grow_mode = TV_GF_GROW_HI_X | TV_GF_GROW_HI_Y;
    text_view->ed             = ed;
    tv_show_cursor(&text_view->view);
    return &text_view->view;
}

/**
 * Whether the help is shown in place of the text.
 *
 * @return  true if it is
 */
bool view_showing_help(void) {
    return text_view && text_view->help;
}

/**
 * F1: shows the keys in place of the text until a key is pressed. The key
 * only closes the help; it does nothing else.
 */
void view_help(void) {
    tv_event_t e;
    text_view->help = true;
    tv_hide_cursor(&text_view->view);
    tv_key_event(&text_view->view, &e);
    text_view->help = false;
    tv_show_cursor(&text_view->view);
}
