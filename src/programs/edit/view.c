/*
 * The editor's views (Turbo Vision, src/tvision): the text on the desktop,
 * a bar at the top with the program's name, and the status line at the
 * bottom. The status line shows the file, a star if it has changed, the
 * cursor's line and column, INS or OVR for the typing mode and where help
 * is; or a message or question instead. F1 shows the keys in place of the
 * text.
 *
 * Keys and clicks come to the text view as events; a key goes to
 * editor_key (main.c), a click puts the cursor where it was.
 */
#include "edit.h"
#include "lib/lib.h"
#include "tvision/tvision.h"

/* The text: its colours are the classic blue window's text (palette.c). */
typedef struct {
    tv_view_t view;
    editor_t *ed;
    bool      help; /* the keys are shown instead of the text */
} text_view_t;

/* The status line, and the bar at the top: the status line's colours. */
typedef struct {
    tv_view_t   view;
    editor_t   *ed;
    const char *question; /* shown instead of the fields while asked */
} bar_view_t;

static const char text_palette[] = "\x0D\x0E";                 /* normal, selected */
static const char bar_palette[]  = "\x02\x03\x04\x05\x06\x07"; /* as TStatusLine's */

static text_view_t *text_view;
static bar_view_t  *status_view;

/* The help, one line per row; an empty string is an empty row. */
static const char *const HELP_LINES[] = {
    "Moving",
    "  Arrows          move the cursor; it may go past a line's end",
    "  Home / End      start / end of the line",
    "  PgUp / PgDn     a screen up / down",
    "  Mouse           click to put the cursor there",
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
    tv_draw_view(v);
    tv_draw_view(&status_view->view);
}

/**
 * The text's palette: the blue window's text colours.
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
 * Draws the status line: the question, else the message, else the fields
 * and the help key, F1 in the shortcut colour.
 *
 * @param v  the status line
 */
static void status_draw(tv_view_t *v) {
    const bar_view_t *s      = (const bar_view_t *)v;
    tv_color_t        normal = tv_get_color(v, 1);
    tv_draw_buffer_t  b;
    tv_move_char(&b, 0, ' ', normal, v->size.x);

    if (s->question || s->ed->message[0]) {
        tv_move_str(&b, 1, s->question ? s->question : s->ed->message, normal);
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
 * Makes the editor's views: the text on the desktop, with a margin where
 * the desktop shows and a shadow, and the bars at the top and bottom.
 *
 * @param ed  the editor
 * @return    false without memory for them
 */
bool view_create(editor_t *ed) {
    tv_rect_t r = tv_get_extent(&tv_desk_top->group.view);
    r           = tv_rect(r.a.x + 1, r.a.y + 1, r.b.x - 2, r.b.y - 1);
    text_view   = tv_alloc_zero(sizeof *text_view);
    status_view = bar_new(&status_vtable, ed, tv_screen.rows - 1);
    if (!text_view || !status_view || !bar_new(&title_vtable, ed, 0)) {
        return false;
    }

    tv_view_init(&text_view->view, &r);
    text_view->view.vt = &text_vtable;
    text_view->view.options |= TV_OF_SELECTABLE;
    text_view->view.state |= TV_SF_SHADOW;
    text_view->view.grow_mode = TV_GF_GROW_HI_X | TV_GF_GROW_HI_Y;
    text_view->ed             = ed;
    tv_insert(&tv_desk_top->group, &text_view->view);
    tv_show_cursor(&text_view->view);
    return true;
}

/**
 * Asks a question in the status line and waits for the answer.
 *
 * @param ed        the editor
 * @param question  the question, such as "Save changes? (Y/N)"
 * @return          the key pressed, letters in upper case
 */
int view_ask(editor_t *ed, const char *question) {
    tv_event_t e;
    ed->message[0]        = 0;
    status_view->question = question;
    tv_draw_view(&status_view->view);
    tv_key_event(&status_view->view, &e);
    status_view->question = NULL;
    tv_draw_view(&status_view->view);

    int key = e.key.key_code;
    return key >= 'a' && key <= 'z' ? key - 'a' + 'A' : key;
}

/**
 * F1: shows the keys in place of the text until a key is pressed. The key
 * only closes the help; it does nothing else.
 */
void view_help(void) {
    tv_event_t e;
    text_view->help       = true;
    status_view->question = "Help: press any key to go back";
    tv_hide_cursor(&text_view->view);
    tv_key_event(&text_view->view, &e);
    text_view->help       = false;
    status_view->question = NULL;
    tv_show_cursor(&text_view->view);
}
