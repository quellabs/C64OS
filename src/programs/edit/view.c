/*
 * The editing screen: the text fills the page down to an empty row and the
 * status bar under it. The bar shows the file, a star if it has changed, the
 * cursor's line and column, INS or OVR for the typing mode and where help
 * is; or a message or question instead. F1 shows the keys in place of the
 * text.
 */
#include "edit.h"
#include "lib/lib.h"

/* The help screen, one line per row; an empty string is an empty row. */
static const char *const HELP_LINES[] = {
    "MOVING",
    "  ARROWS          MOVE THE CURSOR; IT MAY GO PAST A LINE'S END",
    "  HOME / END      START / END OF THE LINE",
    "  PGUP / PGDN     A SCREEN UP / DOWN",
    "",
    "EDITING",
    "  RETURN          NEW LINE, INDENTED LIKE THE ONE BEFORE",
    "  TAB             SPACES UP TO THE NEXT TAB STOP",
    "  BACKSPACE / DEL DELETE BEFORE / AT THE CURSOR",
    "  INSERT          SWITCH BETWEEN INSERT (INS) AND OVERWRITE (OVR)",
    "",
    "FILES",
    "  CTRL+O          OPEN",
    "  CTRL+S          SAVE",
    "  CTRL+W          SAVE AS",
    "  CTRL+N          NEW",
    "  CTRL+Q          QUIT",
    "  F1              THIS HELP",
};

/**
 * How many rows show text: all but the empty row and the status bar.
 *
 * @return  rows
 */
uint32_t view_text_rows(void) {
    return screen_rows() - 2;
}

/**
 * Draws the status bar on the page's last row.
 *
 * @param s  what it says
 */
static void draw_bar(const char *s) {
    screen_text(0, screen_rows() - 1, s, screen_cols(), true);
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

    /* Sideways: the whole text moves, so the cursor's column is on screen. */
    size_t col = view_cursor_column(ed);
    if (col < ed->left) {
        ed->left = col;
    } else if (col >= ed->left + screen_cols()) {
        ed->left = col - screen_cols() + 1;
    }
}

/**
 * Draws one line of the text on a screen row, tabs as spaces, from the
 * window's left column on.
 *
 * @param ed     the editor
 * @param row    the screen row
 * @param start  the line's start, or NO_POSITION for a row past the end
 */
static void draw_line(const editor_t *ed, uint32_t row, size_t start) {
    size_t   length = buffer_length(&ed->text);
    size_t   col    = 0;
    uint32_t x      = 0;

    /* Each byte fills one column, a tab up to the next tab stop; only the
     * columns inside the window are drawn. */
    for (size_t pos = start; start != NO_POSITION && pos < length && x < screen_cols(); pos++) {
        char c = buffer_at(&ed->text, pos);
        if (c == '\n') {
            break;
        }
        size_t next = c == '\t' ? (col / TAB_WIDTH + 1) * TAB_WIDTH : col + 1;
        for (; col < next && x < screen_cols(); col++) {
            if (col >= ed->left) {
                screen_put(x++, row, c == '\t' ? ' ' : c, false);
            }
        }
    }

    /* The rest of the row is empty. */
    screen_text(x, row, "", screen_cols() - x, false);
}

/**
 * Appends a field of the status bar: the text, then spaces up to a width.
 *
 * @param bar    the bar's text so far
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
 * Draws the status bar with the file's name and a star if it has changed,
 * the cursor's line (L:) and column (C:), the typing mode and the help key.
 *
 * @param ed  the editor
 */
static void draw_status(const editor_t *ed) {
    char bar[PATH_SIZE + 64] = "";
    char name[PATH_SIZE + 2] = "";
    text_append(name, sizeof name, document_name(ed));
    text_append(name, sizeof name, ed->changed ? "*" : "");
    add_field(bar, sizeof bar, name, strlen(name) + 4 > 20 ? strlen(name) + 4 : 20);

    /* L:n and C:n count from 1. */
    char field[24] = "L:";
    format_number(field + 2, text_line_number(&ed->text, ed->cursor));
    add_field(bar, sizeof bar, field, 10);
    format_number(field + 2, view_cursor_column(ed) + 1);
    field[0] = 'C';
    add_field(bar, sizeof bar, field, 8);

    add_field(bar, sizeof bar, ed->overwrite ? "OVR" : "INS", 8);
    add_field(bar, sizeof bar, "F1 = HELP", 0);
    draw_bar(bar);
}

/**
 * Draws the whole screen and puts the cursor at its place in the text. The
 * status bar shows the message if there is one, the status fields if not.
 *
 * @param ed  the editor
 */
void view_draw(editor_t *ed) {
    scroll(ed);

    /* The text, one line per row, from the window's first line. */
    size_t line = ed->top;
    for (uint32_t row = 0; row < view_text_rows(); row++) {
        draw_line(ed, row, line);
        line = line == NO_POSITION ? line : text_next_line(&ed->text, line);
    }
    screen_text(0, view_text_rows(), "", screen_cols(), false);

    if (ed->message[0]) {
        draw_bar(ed->message);
    } else {
        draw_status(ed);
    }
    size_t col = view_cursor_column(ed) - ed->left;
    size_t row = text_lines_between(&ed->text, ed->top, ed->cursor);
    screen_cursor((uint32_t)col, (uint32_t)row);
}

/**
 * Asks a question in the status line and waits for the answer.
 *
 * @param ed        the editor (its screen is redrawn first)
 * @param question  the question, such as "SAVE CHANGES? (Y/N)"
 * @return          the key pressed, letters in upper case
 */
int view_ask(editor_t *ed, const char *question) {
    ed->message[0] = 0;
    view_draw(ed);

    uint32_t width = (uint32_t)strlen(question) + 1;
    draw_bar(question);
    screen_cursor(width < screen_cols() ? width : screen_cols() - 1, screen_rows() - 1);

    int key = k_getkey();
    return key >= 'a' && key <= 'z' ? key - 'a' + 'A' : key;
}

/**
 * F1: shows the keys in place of the text until a key is pressed. The key
 * only closes the help; it does nothing else.
 */
void view_help(void) {
    const char    *bar   = "HELP: PRESS ANY KEY TO GO BACK";
    const uint32_t count = sizeof HELP_LINES / sizeof HELP_LINES[0];

    for (uint32_t row = 0; row < view_text_rows(); row++) {
        screen_text(0, row, row < count ? HELP_LINES[row] : "", screen_cols(), false);
    }
    draw_bar(bar);
    screen_cursor((uint32_t)strlen(bar) + 1, screen_rows() - 1);
    k_getkey();
}
