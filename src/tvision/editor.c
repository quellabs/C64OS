/*
 * TEditor: a text editor view. It shows its text from a first line and a
 * left column, with the selection in the selected colour and the cursor
 * at cur_ptr; it keeps the cursor in view and its scroll bars up to date,
 * and moving them moves the view. Every change goes through
 * tv_editor_insert_at and tv_editor_delete, which keep what Undo needs:
 * one group of changes, as Turbo Vision's editor does (typing a word,
 * deleting it again, or replacing a selection).
 *
 * Its keys and mouse are in edkeys.c, the clipboard and commands in
 * edclip.c, searching in edfind.c.
 */
#include "tvision/tvision.h"
#include "lib/lib.h"

/* cpEditor: normal text, selected text. */
static const char editor_palette[] = "\x06\x07";

/**
 * Draws one line of the text on a row, from the left column shown on; the
 * selection in the selected colour (TEditor::drawLines).
 *
 * @param e      the editor
 * @param row    the row
 * @param start  the line's start, or TV_NO_POS for a row past the end
 */
static void draw_line(const tv_editor_t *e, int row, size_t start) {
    const tv_view_t *v      = &e->view;
    tv_color_t       normal = tv_get_color(v, 1), selected = tv_get_color(v, 2);
    size_t           length = tv_buf_length(&e->buf);
    size_t           col    = 0;
    tv_draw_buffer_t b;
    tv_move_char(&b, 0, ' ', normal, v->size.x);

    /* Each byte fills its columns, a tab up to the next tab stop; only the
     * columns inside the view are drawn. */
    for (size_t pos = start; start != TV_NO_POS && pos < length; pos++) {
        char c = tv_buf_at(&e->buf, pos);
        if (c == '\n' || col >= e->left + (size_t)v->size.x) {
            break;
        }
        size_t     next  = tv_next_column(col, c, e->tab_width);
        tv_color_t color = pos >= e->sel_start && pos < e->sel_end ? selected : normal;
        for (; col < next; col++) {
            if (col >= e->left && col < e->left + (size_t)v->size.x) {
                tv_move_char(&b, (int)(col - e->left), c == '\t' ? ' ' : c, color, 1);
            }
        }
    }
    tv_write_line(v, 0, row, v->size.x, 1, &b);
}

/**
 * TEditor::draw: the lines shown, and the cursor at its place (hidden
 * when it is out of view).
 *
 * @param v  the editor
 */
static void editor_draw(tv_view_t *v) {
    const tv_editor_t *e    = (const tv_editor_t *)v;
    size_t             line = e->top;
    for (int row = 0; row < v->size.y; row++) {
        draw_line(e, row, line);
        line = line == TV_NO_POS ? line : tv_next_line(&e->buf, line);
    }

    int col   = (int)tv_column(&e->buf, e->cur_ptr, e->tab_width) - (int)e->left;
    int row   = e->cur_ptr < e->top ? -1 : (int)tv_lines_between(&e->buf, e->top, e->cur_ptr);
    v->cursor = tv_point(col, row);
}

/**
 * How big the text is: its lines, and its widest line's columns.
 *
 * @param e      the editor
 * @param lines  receives the lines
 * @param width  receives the columns
 */
static void text_size(const tv_editor_t *e, size_t *lines, size_t *width) {
    size_t length = tv_buf_length(&e->buf), col = 0;
    *lines = 1;
    *width = 0;
    for (size_t pos = 0; pos < length; pos++) {
        char c = tv_buf_at(&e->buf, pos);
        if (c == '\n') {
            (*lines)++;
            col = 0;
        } else {
            col    = tv_next_column(col, c, e->tab_width);
            *width = col > *width ? col : *width;
        }
    }
}

/**
 * Sets the scroll bars for the text's size and the view's place in it
 * (TEditor::setLimit and scrollTo): the vertical bar counts lines from 0,
 * the horizontal one columns.
 *
 * @param e  the editor
 */
static void update_bars(tv_editor_t *e) {
    size_t lines, width;
    text_size(e, &lines, &width);
    int rows = e->view.size.y, cols = e->view.size.x;
    if (e->v_bar) {
        int top = (int)tv_lines_between(&e->buf, 0, e->top);
        tv_scroll_bar_set_params(e->v_bar, top, 0, (int)lines - rows, rows - 1, 1);
    }
    if (e->h_bar) {
        int left = (int)e->left, max = (int)width - cols + 1;
        tv_scroll_bar_set_params(e->h_bar, left, 0, max > left ? max : left, cols / 2, 1);
    }
}

/**
 * Moves the view so that the cursor is in it: whole lines up and down,
 * columns sideways (TEditor::trackCursor).
 *
 * @param e  the editor
 */
static void track_cursor(tv_editor_t *e) {
    size_t line = tv_line_start(&e->buf, e->cur_ptr);
    if (line < e->top) {
        e->top = line;
    } else {
        size_t below = tv_lines_between(&e->buf, e->top, line);
        if (below >= (size_t)e->view.size.y) {
            e->top = tv_line_move(&e->buf, e->top, (long)(below - (size_t)e->view.size.y + 1));
        }
    }
    size_t col = tv_column(&e->buf, e->cur_ptr, e->tab_width);
    if (col < e->left) {
        e->left = col;
    } else if (col >= e->left + (size_t)e->view.size.x) {
        e->left = col - (size_t)e->view.size.x + 1;
    }
}

/**
 * After the cursor moved or the text changed: the view follows the
 * cursor, the scroll bars and the commands follow the text.
 *
 * @param e  the editor
 */
void tv_editor_update(tv_editor_t *e) {
    track_cursor(e);
    update_bars(e);
    tv_draw_view(&e->view);
    if (tv_editor_active(&e->view)) {
        tv_editor_update_commands(e, true);
    }
}

/**
 * A scroll bar moved: the view shows the text from its line or column on;
 * the cursor stays where it is.
 *
 * @param e    the editor
 * @param bar  the scroll bar
 */
void tv_editor_bar_moved(tv_editor_t *e, const tv_scroll_bar_t *bar) {
    if (bar == e->v_bar) {
        e->top = tv_line_move(&e->buf, 0, bar->value);
    } else if (bar == e->h_bar) {
        e->left = (size_t)bar->value;
    }
    tv_draw_view(&e->view);
}

/**
 * Selects from one position to another; the cursor goes to one end
 * (TEditor::setSelect).
 *
 * @param e             the editor
 * @param start         the selection's start
 * @param end           its end
 * @param cursor_start  the cursor goes to the start, else the end
 */
void tv_editor_set_select(tv_editor_t *e, size_t start, size_t end, bool cursor_start) {
    e->sel_start = start;
    e->sel_end   = end;
    e->cur_ptr   = cursor_start ? start : end;
    e->col       = tv_column(&e->buf, e->cur_ptr, e->tab_width);
}

/**
 * Whether text is selected.
 *
 * @param e  the editor
 * @return   true if it is
 */
bool tv_editor_has_selection(const tv_editor_t *e) {
    return e->sel_end > e->sel_start;
}

/**
 * The cursor's line, from 1.
 *
 * @param e  the editor
 * @return   the line
 */
size_t tv_editor_line(const tv_editor_t *e) {
    return tv_lines_between(&e->buf, 0, e->cur_ptr) + 1;
}

/**
 * The cursor's column, from 1.
 *
 * @param e  the editor
 * @return   the column
 */
size_t tv_editor_column(const tv_editor_t *e) {
    return tv_column(&e->buf, e->cur_ptr, e->tab_width) + 1;
}

/**
 * Makes room in the undo group's deleted text.
 *
 * @param u     the undo group
 * @param more  bytes to add
 * @return      false without memory
 */
static bool undo_room(tv_undo_t *u, size_t more) {
    if (u->del_len + more <= u->del_room) {
        return true;
    }
    size_t room = (u->del_len + more) * 2;
    char  *del  = tv_alloc(room);
    if (!del) {
        return false;
    }
    if (u->del) {
        memcpy(del, u->del, u->del_len);
        tv_free(u->del);
    }
    u->del      = del;
    u->del_room = room;
    return true;
}

/**
 * Starts a new undo group at a position.
 *
 * @param u    the undo group
 * @param pos  where its changes are
 */
static void undo_start(tv_undo_t *u, size_t pos) {
    u->valid   = true;
    u->pos     = pos;
    u->ins     = 0;
    u->del_len = 0;
}

/**
 * Inserts text at a position, kept for Undo; the cursor and the selection
 * move with the text after it.
 *
 * @param e    the editor
 * @param pos  the position
 * @param s    the text
 * @param n    its length
 * @return     false without memory
 */
bool tv_editor_insert_at(tv_editor_t *e, size_t pos, const char *s, size_t n) {
    if (!tv_buf_insert(&e->buf, pos, s, n)) {
        return false;
    }
    tv_undo_t *u = &e->undo;
    if (!u->valid || pos != u->pos + u->ins) {
        undo_start(u, pos);
    }
    u->ins += n;
    e->cur_ptr += e->cur_ptr >= pos ? n : 0;
    e->sel_start += e->sel_start >= pos ? n : 0;
    e->sel_end += e->sel_end >= pos ? n : 0;
    e->modified = true;
    return true;
}

/**
 * Keeps deleted text for Undo: text typed in this group is simply not
 * inserted any more; text before or after the group's place joins what
 * it deleted; anything else starts a new group.
 *
 * @param e    the editor
 * @param pos  the deleted text's position
 * @param n    its length
 */
static void undo_delete(tv_editor_t *e, size_t pos, size_t n) {
    tv_undo_t *u      = &e->undo;
    bool       typed  = u->valid && pos + n == u->pos + u->ins && n <= u->ins;
    bool       before = u->valid && u->ins == 0 && pos + n == u->pos;
    bool       after  = u->valid && u->ins == 0 && pos == u->pos;
    if (typed) {
        u->ins -= n;
        return;
    }
    if (!before && !after) {
        undo_start(u, pos);
    }
    if (!undo_room(u, n)) {
        u->valid = false;
        return;
    }
    if (before) {
        memmove(u->del + n, u->del, u->del_len);
        u->pos = pos;
    }
    tv_buf_copy(&e->buf, pos, n, u->del + (before ? 0 : u->del_len));
    u->del_len += n;
}

/**
 * Moves a position for text deleted before it.
 *
 * @param p    the position
 * @param pos  where the text was
 * @param n    its length
 * @return     the position afterwards
 */
static size_t shift_back(size_t p, size_t pos, size_t n) {
    return p >= pos + n ? p - n : p > pos ? pos : p;
}

/**
 * Deletes text, kept for Undo; the cursor and selection move with it.
 *
 * @param e    the editor
 * @param pos  the position
 * @param n    how many bytes
 */
void tv_editor_delete(tv_editor_t *e, size_t pos, size_t n) {
    size_t length = tv_buf_length(&e->buf);
    n             = pos >= length ? 0 : n > length - pos ? length - pos : n;
    if (n == 0) {
        return;
    }
    undo_delete(e, pos, n);
    tv_buf_delete(&e->buf, pos, n);
    e->cur_ptr   = shift_back(e->cur_ptr, pos, n);
    e->sel_start = shift_back(e->sel_start, pos, n);
    e->sel_end   = shift_back(e->sel_end, pos, n);
    e->top       = tv_line_start(&e->buf, shift_back(e->top, pos, n));
    e->modified  = true;
}

/**
 * Deletes the selection, if there is one.
 *
 * @param e  the editor
 */
void tv_editor_delete_selection(tv_editor_t *e) {
    if (tv_editor_has_selection(e)) {
        size_t start = e->sel_start;
        tv_editor_delete(e, start, e->sel_end - start);
        tv_editor_set_select(e, start, start, true);
    }
}

/**
 * Puts text in place of the selection at the cursor, and the cursor after
 * it (TEditor::insertText).
 *
 * @param e  the editor
 * @param s  the text
 * @param n  its length
 * @return   false without memory
 */
bool tv_editor_insert_text(tv_editor_t *e, const char *s, size_t n) {
    tv_editor_delete_selection(e);
    size_t at = e->cur_ptr;
    if (!tv_editor_insert_at(e, at, s, n)) {
        return false;
    }
    tv_editor_set_select(e, at + n, at + n, true);
    return true;
}

/**
 * Undoes the last group of changes (TEditor::undo): what it inserted goes,
 * what it deleted comes back. Once only: there is no redo.
 *
 * @param e  the editor
 */
void tv_editor_undo(tv_editor_t *e) {
    tv_undo_t *u = &e->undo;
    if (!u->valid) {
        return;
    }
    size_t pos = u->pos, ins = u->ins;
    tv_buf_delete(&e->buf, pos, ins);
    bool ok = tv_buf_insert(&e->buf, pos, u->del ? u->del : "", u->del_len);
    tv_editor_set_select(e, pos, pos + (ok ? u->del_len : 0), false);
    e->top      = tv_line_start(&e->buf, e->top > tv_buf_length(&e->buf) ? pos : e->top);
    u->valid    = false;
    e->modified = true;
}

/**
 * Empties the text, as for a new file.
 *
 * @param e  the editor
 */
void tv_editor_clear(tv_editor_t *e) {
    tv_buf_clear(&e->buf);
    e->cur_ptr = e->sel_start = e->sel_end = 0;
    e->top = e->left = e->col = 0;
    e->modified               = false;
    e->undo.valid             = false;
    tv_editor_update(e);
}

/**
 * TEditor::getPalette.
 *
 * @param v  the editor
 * @return   its palette
 */
static tv_palette_t editor_get_palette(const tv_view_t *v) {
    (void)v;
    return tv_palette(editor_palette, sizeof editor_palette - 1);
}

/**
 * Whether the editor's commands are on: while its window is active and it
 * is the window's selected view (TEditor's sfActive), also while a menu
 * has the focus.
 *
 * @param v  the editor
 * @return   true if they are
 */
bool tv_editor_active(const tv_view_t *v) {
    return (v->state & (TV_SF_ACTIVE | TV_SF_SELECTED)) == (TV_SF_ACTIVE | TV_SF_SELECTED);
}

/**
 * TEditor::setState: the editor's commands are enabled while it is
 * active.
 *
 * @param v       the editor
 * @param state   the flags
 * @param enable  set or clear them
 */
static void editor_set_state(tv_view_t *v, uint16_t state, bool enable) {
    tv_view_set_state(v, state, enable);
    if (state & (TV_SF_ACTIVE | TV_SF_SELECTED | TV_SF_FOCUSED)) {
        tv_editor_update_commands((tv_editor_t *)v, tv_editor_active(v));
    }
}

/**
 * TEditor::changeBounds: the scroll bars' pages with the size.
 *
 * @param v       the editor
 * @param bounds  its new place
 */
static void editor_change_bounds(tv_view_t *v, const tv_rect_t *bounds) {
    tv_view_change_bounds(v, bounds);
    tv_editor_update((tv_editor_t *)v);
}

/**
 * TEditor::shutDown: frees the text.
 *
 * @param v  the editor
 */
static void editor_shutdown(tv_view_t *v) {
    tv_editor_t *e = (tv_editor_t *)v;
    tv_editor_update_commands(e, false);
    tv_free(e->buf.data);
    tv_free(e->undo.del);
}

const tv_vtable_t tv_editor_vtable = {
    .base          = &tv_view_vtable,
    .name          = "TEditor",
    .draw          = editor_draw,
    .handle_event  = tv_editor_handle_event,
    .get_palette   = editor_get_palette,
    .set_state     = editor_set_state,
    .change_bounds = editor_change_bounds,
    .shutdown      = editor_shutdown,
};

/**
 * Makes an editor, empty, in insert mode with auto indent and tabs of 4
 * (TEditor's constructor).
 *
 * @param bounds  its place
 * @param h_bar   its horizontal scroll bar, or NULL
 * @param v_bar   its vertical one, or NULL
 * @return        the editor, or NULL without memory
 */
tv_editor_t *tv_editor_new(const tv_rect_t *bounds, tv_scroll_bar_t *h_bar,
                           tv_scroll_bar_t *v_bar) {
    tv_editor_t *e = tv_alloc_zero(sizeof *e);
    if (!e || !tv_buf_init(&e->buf)) {
        tv_free(e);
        return NULL;
    }
    tv_view_init(&e->view, bounds);
    e->view.vt        = &tv_editor_vtable;
    e->view.grow_mode = TV_GF_GROW_HI_X | TV_GF_GROW_HI_Y;
    e->view.options |= TV_OF_SELECTABLE;
    e->view.event_mask |= TV_EV_BROADCAST;
    e->h_bar       = h_bar;
    e->v_bar       = v_bar;
    e->tab_width   = 4;
    e->auto_indent = true;
    tv_show_cursor(&e->view);
    update_bars(e);
    return e;
}
