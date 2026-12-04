/*
 * The editing screen: a title line at the top (the file, whether it has
 * changed, the cursor's line and column), the text below it, and a status
 * line at the bottom with the command keys or a message.
 */
#include "edit.h"
#include "lib/lib.h"

#define HELP "^O OPEN  ^S SAVE  ^W SAVE AS  ^N NEW  ^Q QUIT"

/**
 * How many rows show text: all but the title and status lines.
 *
 * @return  rows
 */
uint32_t view_text_rows(void) {
    return screen_rows() - 2;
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
 * Draws the title line: the drive and path of the file (or NEW FILE), a
 * star if it has changed, and the cursor's line and column on the right.
 *
 * @param ed  the editor
 */
static void draw_title(const editor_t *ed) {
    char title[PATH_SIZE + 16] = " EDIT  ";
    text_append(title, sizeof title, document_name(ed));
    text_append(title, sizeof title, ed->changed ? " *" : "");
    screen_text(0, 0, title, screen_cols(), true);

    /* LINE n COL n, right-aligned, over whatever the title left free. */
    char place[64] = "LINE ";
    char number[21];
    format_number(number, text_line_number(&ed->text, ed->cursor));
    text_append(place, sizeof place, number);
    text_append(place, sizeof place, "  COL ");
    format_number(number, view_cursor_column(ed) + 1);
    text_append(place, sizeof place, number);
    text_append(place, sizeof place, " ");

    uint32_t width = (uint32_t)strlen(place);
    if (strlen(title) + width < screen_cols()) {
        screen_text(screen_cols() - width, 0, place, width, true);
    }
}

/**
 * Draws the whole screen and puts the cursor at its place in the text. The
 * status line shows the message if there is one, the command keys if not.
 *
 * @param ed  the editor
 */
void view_draw(editor_t *ed) {
    scroll(ed);
    draw_title(ed);

    /* The text, one line per row, from the window's first line. */
    size_t line = ed->top;
    for (uint32_t row = 0; row < view_text_rows(); row++) {
        draw_line(ed, row + 1, line);
        line = line == NO_POSITION ? line : text_next_line(&ed->text, line);
    }

    screen_text(0, screen_rows() - 1, ed->message[0] ? ed->message : HELP, screen_cols(), true);
    size_t col = view_cursor_column(ed) - ed->left;
    size_t row = text_lines_between(&ed->text, ed->top, ed->cursor) + 1;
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
    screen_text(0, screen_rows() - 1, question, screen_cols(), true);
    screen_cursor(width < screen_cols() ? width : screen_cols() - 1, screen_rows() - 1);

    int key = k_getkey();
    return key >= 'a' && key <= 'z' ? key - 'a' + 'A' : key;
}
