/*
 * TEditor's keys and mouse (TEditor::handleEvent). The cursor keys move
 * (up and down keep the column), with SHIFT they select; typing replaces
 * the selection; RETURN indents like the line before when auto indent is
 * on; TAB puts spaces up to the next tab stop; INS switches overwriting.
 * CTRL+Z, X, C, V, A, F, R and L are Undo, Cut, Copy, Paste, Select all,
 * Find, Replace and Search again. A click puts the cursor, dragging
 * selects (beyond the edges it scrolls), a double click selects a word.
 */
#include "tvision/tvision.h"

/**
 * The position a cursor key moves to.
 *
 * @param e    the editor
 * @param key  the key, without SHIFT
 * @return     the position
 */
static size_t moved_to(tv_editor_t *e, int key) {
    size_t cur = e->cur_ptr, length = tv_buf_length(&e->buf);
    long   page  = e->view.size.y > 1 ? e->view.size.y - 1 : 1;
    long   lines = key == KEY_UP          ? -1
                   : key == KEY_DOWN      ? 1
                   : key == KEY_PAGE_UP   ? -page
                   : key == KEY_PAGE_DOWN ? page
                                          : 0;
    if (lines != 0) {
        size_t line = tv_line_move(&e->buf, tv_line_start(&e->buf, cur), lines);
        if (key == KEY_PAGE_UP || key == KEY_PAGE_DOWN) {
            e->top = tv_line_move(&e->buf, e->top, lines);
        }
        return tv_at_column(&e->buf, line, e->col, e->tab_width);
    }
    if (key == KEY_LEFT) {
        return cur > 0 ? cur - 1 : 0;
    }
    if (key == KEY_RIGHT) {
        return cur < length ? cur + 1 : length;
    }
    return key == KEY_HOME ? tv_line_start(&e->buf, cur) : tv_line_end(&e->buf, cur);
}

/**
 * A cursor key: the cursor moves; with SHIFT the selection reaches from
 * where selecting began to it, without SHIFT nothing is selected.
 *
 * @param e    the editor
 * @param key  the key
 * @return     false if it is not a cursor key
 */
static bool move_key(tv_editor_t *e, int key) {
    int plain = KEY_UNSHIFTED(key);
    if (!keys_is_cursor(plain)) {
        return false;
    }
    size_t anchor = e->cur_ptr;
    if (tv_editor_has_selection(e)) {
        anchor = e->cur_ptr == e->sel_start ? e->sel_end : e->sel_start;
    }
    size_t to = moved_to(e, plain);
    bool   vertical =
        plain == KEY_UP || plain == KEY_DOWN || plain == KEY_PAGE_UP || plain == KEY_PAGE_DOWN;
    size_t col = e->col;

    if (plain == key) {
        tv_editor_set_select(e, to, to, true);
    } else {
        tv_editor_set_select(e, anchor < to ? anchor : to, anchor < to ? to : anchor, to < anchor);
    }
    e->col = vertical ? col : e->col;
    return true;
}

/**
 * RETURN: a new line, with auto indent starting with the spaces and tabs
 * the line had left of the cursor.
 *
 * @param e  the editor
 */
static void new_line(tv_editor_t *e) {
    char   text[257] = "\n";
    size_t n         = 0;
    if (e->auto_indent) {
        size_t line = tv_line_start(&e->buf, e->cur_ptr);
        n           = tv_line_indent(&e->buf, line);
        n           = line + n > e->cur_ptr ? e->cur_ptr - line : n;
        n           = n < sizeof text - 1 ? n : sizeof text - 1;
        tv_buf_copy(&e->buf, line, n, text + 1);
    }
    tv_editor_insert_text(e, text, n + 1);
}

/**
 * TAB: spaces up to the next tab stop.
 *
 * @param e  the editor
 */
static void tab(tv_editor_t *e) {
    static const char spaces[] = "                ";
    size_t            col      = tv_column(&e->buf, e->cur_ptr, e->tab_width);
    size_t            n        = e->tab_width - col % e->tab_width;
    tv_editor_insert_text(e, spaces, n < sizeof spaces - 1 ? n : sizeof spaces - 1);
}

/**
 * BACKSPACE and DEL: the selection, or the character before or at the
 * cursor.
 *
 * @param e       the editor
 * @param before  BACKSPACE
 */
static void delete_key(tv_editor_t *e, bool before) {
    if (tv_editor_has_selection(e)) {
        tv_editor_delete_selection(e);
        return;
    }
    size_t cur = e->cur_ptr;
    if (before && cur > 0) {
        tv_editor_delete(e, cur - 1, 1);
    } else if (!before) {
        tv_editor_delete(e, cur, 1);
    }
    tv_editor_set_select(e, e->cur_ptr, e->cur_ptr, true);
}

/**
 * Types a character: in place of the selection, or over the one at the
 * cursor when overwriting (not over a line end).
 *
 * @param e   the editor
 * @param ch  the character
 */
static void type_char(tv_editor_t *e, char ch) {
    if (e->overwrite && !tv_editor_has_selection(e)
        && e->cur_ptr < tv_line_end(&e->buf, e->cur_ptr)) {
        tv_editor_delete(e, e->cur_ptr, 1);
    }
    tv_editor_insert_text(e, &ch, 1);
}

/**
 * The command CTRL with a letter gives (TEditor's key map).
 *
 * @param key  the key
 * @return     the command, or 0
 */
static uint16_t ctrl_command(int key) {
    switch (key) {
    case KEY_CTRL('Z'):
        return TV_CM_UNDO;
    case KEY_CTRL('X'):
        return TV_CM_CUT;
    case KEY_CTRL('C'):
        return TV_CM_COPY;
    case KEY_CTRL('V'):
        return TV_CM_PASTE;
    case KEY_CTRL('A'):
        return TV_CM_SELECT_ALL;
    case KEY_CTRL('F'):
        return TV_CM_FIND;
    case KEY_CTRL('R'):
        return TV_CM_REPLACE;
    case KEY_CTRL('L'):
        return TV_CM_SEARCH_AGAIN;
    default:
        return 0;
    }
}

/**
 * Handles a key.
 *
 * @param e  the editor
 * @param k  the key event
 * @return   false for a key it does not take
 */
static bool editor_key(tv_editor_t *e, const tv_event_t *k) {
    int      key     = k->key.key_code;
    uint16_t command = ctrl_command(key);
    if (command != 0) {
        return tv_command_enabled(command) && tv_editor_command(e, command);
    }
    if (move_key(e, key)) {
        return true;
    }
    if (key == KEY_RETURN) {
        new_line(e);
    } else if (key == KEY_TAB) {
        tab(e);
    } else if (key == KEY_BACKSPACE || key == KEY_DELETE) {
        delete_key(e, key == KEY_BACKSPACE);
    } else if (key == KEY_INSERT) {
        tv_editor_set_overwrite(e, !e->overwrite);
    } else if (k->key.char_code >= ' ') {
        type_char(e, (char)k->key.char_code);
    } else {
        return false;
    }
    return true;
}

/**
 * The text position at a cell of the view, or beyond its edges.
 *
 * @param e      the editor
 * @param where  the cell, in the view
 * @return       the position
 */
static size_t position_at(const tv_editor_t *e, tv_point_t where) {
    size_t line = tv_line_move(&e->buf, e->top, where.y);
    long   col  = (long)e->left + where.x;
    return tv_at_column(&e->buf, line, col < 0 ? 0 : (size_t)col, e->tab_width);
}

/**
 * Whether a character is part of a word.
 *
 * @param c  the character
 * @return   true for letters, digits and _
 */
bool tv_is_word_char(char c) {
    unsigned letter = (unsigned)((c | 0x20) - 'a'); /* the letter's place, either case */
    unsigned digit  = (unsigned)(c - '0');
    return letter < 26 || digit < 10 || c == '_';
}

/**
 * Selects the word at a position.
 *
 * @param e    the editor
 * @param pos  the position
 */
static void select_word(tv_editor_t *e, size_t pos) {
    size_t start = pos, end = pos, length = tv_buf_length(&e->buf);
    while (start > 0 && tv_is_word_char(tv_buf_at(&e->buf, start - 1))) {
        start--;
    }
    while (end < length && tv_is_word_char(tv_buf_at(&e->buf, end))) {
        end++;
    }
    tv_editor_set_select(e, start, end, false);
}

/**
 * A click: the cursor goes there and dragging selects from there; past
 * the edges the view scrolls along. A double click selects a word.
 *
 * @param e  the editor
 * @param m  the mouse-down event
 */
static void editor_click(tv_editor_t *e, tv_event_t *m) {
    size_t anchor = position_at(e, tv_make_local(&e->view, m->mouse.where));
    if (m->mouse.double_click) {
        select_word(e, anchor);
        tv_editor_update(e);
        return;
    }
    do {
        size_t pos = position_at(e, tv_make_local(&e->view, m->mouse.where));
        tv_editor_set_select(e, anchor < pos ? anchor : pos, anchor < pos ? pos : anchor,
                             pos < anchor);
        tv_editor_update(e);
    } while (tv_mouse_event(&e->view, m, TV_EV_MOUSE_MOVE | TV_EV_MOUSE_AUTO));
}

/**
 * TEditor::handleEvent: clicks, keys, the editing commands, and its
 * scroll bars.
 *
 * @param v  the editor
 * @param e  the event
 */
void tv_editor_handle_event(tv_view_t *v, tv_event_t *e) {
    tv_editor_t *ed = (tv_editor_t *)v;
    tv_view_handle_event(v, e);
    if (e->what == TV_EV_BROADCAST && e->message.command == TV_CM_SCROLL_BAR_CHANGED) {
        tv_editor_bar_moved(ed, e->message.info);
        return;
    }
    if (e->what == TV_EV_MOUSE_DOWN) {
        editor_click(ed, e);
    } else if (e->what == TV_EV_KEYDOWN && editor_key(ed, e)) {
        tv_editor_update(ed);
    } else if (e->what == TV_EV_COMMAND && tv_editor_command(ed, e->message.command)) {
        tv_editor_update(ed);
    } else {
        return;
    }
    tv_clear_event(v, e);
}
