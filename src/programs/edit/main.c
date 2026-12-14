/*
 * EDIT.PRG: a full-screen text editor for BASIC programs and other text
 * files, a Turbo Vision program (src/tvision). Started from BASIC with
 * LOAD "EDIT.PRG" and RUN, it starts with an empty text; CTRL+O opens a
 * file with the file dialog. When it quits, the screen is put back as it
 * was.
 *
 * Keys: the arrows, HOME and END (the line), PAGE UP and PAGE DOWN move;
 * the cursor can go past a line's end, and typing there fills the line with
 * spaces up to it; RETURN starts a new line indented like the one before;
 * TAB inserts spaces to the next tab stop; BACKSPACE and DELETE delete;
 * INSERT switches between inserting and overwriting what is typed.
 * CTRL+O opens, CTRL+S saves, CTRL+W saves as, CTRL+N starts a new text,
 * CTRL+Q quits, F1 shows the keys; the menus (F10, ALT+F and the like)
 * and the status line have these commands too (window.c).
 */
#include "edit.h"
#include "lib/lib.h"
#include "tvision/tvision.h"

/* The distance between tab stops: 2, 4 or 8 (Options, Editor). */
size_t tab_width = 4;

/**
 * Inserts text at the cursor and moves the cursor past it.
 *
 * @param ed  the editor
 * @param s   the text
 * @param n   its length
 */
static void insert(editor_t *ed, const char *s, size_t n) {
    if (!buffer_insert(&ed->text, ed->cursor, s, n)) {
        text_append(ed->message, sizeof ed->message, tv_sixtyfour_error_text(KERNAL_ERR_NO_MEMORY));
        return;
    }
    ed->cursor += n;
    ed->changed = true;
}

/**
 * RETURN: ends the line at the cursor; with auto indent on, the new line
 * starts with the same spaces and tabs as the one it was split from.
 *
 * @param ed  the editor
 */
static void new_line(editor_t *ed) {
    char   indent[256] = { 0 };
    size_t line        = text_line_start(&ed->text, ed->cursor);
    size_t n           = ed->auto_indent ? text_indent(&ed->text, line) : 0;

    /* Only indentation left of the cursor is copied. */
    n = n < sizeof indent ? n : sizeof indent;
    n = line + n > ed->cursor ? ed->cursor - line : n;
    for (size_t i = 0; i < n; i++) {
        indent[i] = buffer_at(&ed->text, line + i);
    }
    insert(ed, "\n", 1);
    insert(ed, indent, n);
}

/**
 * Puts the column the cursor shows in back on its character, after a change
 * or a move along the text.
 *
 * @param ed  the editor
 */
static void column_from_cursor(editor_t *ed) {
    ed->col = text_column(&ed->text, ed->cursor);
}

/**
 * When the cursor stands past the end of its line, fills the line with
 * spaces up to the cursor, so that what is typed goes where the cursor is.
 *
 * @param ed  the editor
 */
static void fill_to_cursor(editor_t *ed) {
    static const char spaces[] = "                ";
    size_t            missing  = view_cursor_column(ed) - text_column(&ed->text, ed->cursor);

    while (missing > 0) {
        size_t n = missing < sizeof spaces - 1 ? missing : sizeof spaces - 1;
        insert(ed, spaces, n);
        missing -= n;
    }
}

/**
 * TAB: inserts spaces up to the next tab stop.
 *
 * @param ed  the editor
 */
static void tab(editor_t *ed) {
    fill_to_cursor(ed);
    size_t col = text_column(&ed->text, ed->cursor);
    insert(ed, "        ", tab_width - col % tab_width);
}

/**
 * BACKSPACE: in the empty space past a line's end it only moves the cursor
 * left; elsewhere it deletes the character before the cursor (at a line's
 * start, the line end before it, joining two lines).
 *
 * @param ed  the editor
 */
static void backspace(editor_t *ed) {
    if (view_cursor_column(ed) > text_column(&ed->text, ed->cursor)) {
        ed->col = view_cursor_column(ed) - 1;
        return;
    }
    if (ed->cursor > 0) {
        ed->cursor--;
        buffer_delete(&ed->text, ed->cursor, 1);
        ed->changed = true;
    }
    column_from_cursor(ed);
}

/**
 * DELETE: deletes the character at the cursor. At a line's end it joins the
 * next line on, at the cursor's column.
 *
 * @param ed  the editor
 */
static void delete_char(editor_t *ed) {
    if (ed->cursor >= buffer_length(&ed->text)) {
        return;
    }
    fill_to_cursor(ed);
    buffer_delete(&ed->text, ed->cursor, 1);
    ed->changed = true;
    column_from_cursor(ed);
}

/**
 * UP, DOWN, PAGE UP and PAGE DOWN: moves the cursor some lines, keeping its
 * column; on a shorter line it stands past the line's end.
 *
 * @param ed     the editor
 * @param lines  how many lines, negative for up
 */
static void move_lines(editor_t *ed, int64_t lines) {
    size_t line = text_line_start(&ed->text, ed->cursor);
    ed->col     = view_cursor_column(ed);

    /* Stop at the first or last line. */
    for (; lines < 0; lines++) {
        size_t prev = text_prev_line(&ed->text, line);
        if (prev == NO_POSITION) {
            break;
        }
        line = prev;
    }
    for (; lines > 0; lines--) {
        size_t next = text_next_line(&ed->text, line);
        if (next == NO_POSITION) {
            break;
        }
        line = next;
    }
    ed->cursor = text_at_column(&ed->text, line, ed->col);
}

/**
 * LEFT and RIGHT. RIGHT at a line's end goes on into the empty space after
 * it, as on the C64's screen; LEFT comes back through that space, and from
 * a line's start goes to the end of the line before.
 *
 * @param ed     the editor
 * @param right  true for RIGHT
 */
static void move_sideways(editor_t *ed, bool right) {
    size_t shown  = view_cursor_column(ed);
    bool   at_end = ed->cursor == text_line_end(&ed->text, ed->cursor);

    if (right && at_end) {
        ed->col = shown + 1;
    } else if (right) {
        ed->cursor++;
        column_from_cursor(ed);
    } else if (shown > text_column(&ed->text, ed->cursor)) {
        ed->col = shown - 1;
    } else if (ed->cursor > 0) {
        ed->cursor--;
        column_from_cursor(ed);
    }
}

/**
 * Handles a key that moves the cursor.
 *
 * @param ed   the editor
 * @param key  the key
 * @return     false if it is not such a key
 */
static bool move_key(editor_t *ed, int key) {
    int64_t page = (int64_t)view_text_rows() - 1;

    switch (key) {
    case KEY_UP:
    case KEY_DOWN:
    case KEY_PAGE_UP:
    case KEY_PAGE_DOWN:
        move_lines(ed, key == KEY_UP        ? -1
                       : key == KEY_DOWN    ? 1
                       : key == KEY_PAGE_UP ? -page
                                            : page);
        return true;
    case KEY_LEFT:
    case KEY_RIGHT:
        move_sideways(ed, key == KEY_RIGHT);
        return true;
    case KEY_HOME:
        ed->cursor = text_line_start(&ed->text, ed->cursor);
        break;
    case KEY_END:
        ed->cursor = text_line_end(&ed->text, ed->cursor);
        break;
    default:
        return false;
    }
    column_from_cursor(ed);
    return true;
}

/**
 * Types a character at the cursor. Past a line's end the line is filled
 * with spaces up to the cursor first; when overwriting, the character
 * replaces the one at the cursor, but never the line's end.
 *
 * @param ed  the editor
 * @param c   the character
 */
static void type_char(editor_t *ed, char c) {
    fill_to_cursor(ed);
    if (ed->overwrite && ed->cursor < text_line_end(&ed->text, ed->cursor)) {
        buffer_delete(&ed->text, ed->cursor, 1);
    }
    insert(ed, &c, 1);
}

/**
 * Handles a key that changes the text. Typing past a line's end fills the
 * line with spaces up to the cursor first; RETURN there does not.
 *
 * @param ed   the editor
 * @param key  the key
 */
static void edit_key(editor_t *ed, int key) {
    if (key == KEY_RETURN) {
        new_line(ed);
    } else if (key == KEY_TAB) {
        tab(ed);
    } else if (key == KEY_BACKSPACE) {
        backspace(ed);
        return;
    } else if (key == KEY_DELETE) {
        delete_char(ed);
    } else if (key >= 0x20 && key < 0x7F) {
        type_char(ed, (char)key);
    } else {
        return;
    }
    column_from_cursor(ed);
}

/**
 * Handles one key.
 *
 * @param ed   the editor
 * @param key  the key
 * @return     false when the editor is to end: CTRL+Q
 */
bool editor_key(editor_t *ed, int key) {
    switch (key) {
    case KEY_CTRL('O'):
        command_open(ed);
        break;
    case KEY_CTRL('S'):
        command_save(ed);
        break;
    case KEY_CTRL('W'):
        command_save_as(ed);
        break;
    case KEY_CTRL('N'):
        command_new(ed);
        break;
    case KEY_CTRL('Q'):
        return false; /* the program asks about changes as it ends (window.c) */
    case KEY_INSERT:
        ed->overwrite = !ed->overwrite;
        break;
    case KEY_F1:
        view_help();
        break;
    default:
        if (!move_key(ed, key)) {
            edit_key(ed, key);
        }
        break;
    }
    return true;
}

/**
 * Runs the editor until CTRL+Q.
 *
 * @return  0, or 1 if there was no memory for the text or the views
 */
int main(void) {
    static editor_t     ed;
    static tv_program_t app;
    int64_t             start_drive = k_drive_get();

    /* An empty text on the classic desktop. */
    bool ok = tv_program_init(&app, tv_sixtyfour()) && buffer_init(&ed.text);
    if (ok) {
        document_new(&ed);
        ed.auto_indent = true;
        ok             = view_create(&app, &ed);
    }
    if (ok) {
        tv_program_run(&app);
    }

    /* BASIC gets its drive and its screen back as they were. */
    if (start_drive > 0) {
        k_drive_set((int)start_drive);
    }
    tv_program_done(&app);
    if (!ok) {
        k_puts("?OUT OF MEMORY\n");
        return 1;
    }
    return 0;
}
