/*
 * EDIT.PRG, the text editor: shared declarations of its modules.
 *
 *   buffer.c   the text, in a gap buffer on the program's heap
 *   text.c     lines and columns in the text
 *   screen.c   the whole screen for the file dialog, and small helpers
 *   view.c     the text view, and the help (Turbo Vision)
 *   window.c   the window, menus, status line and questions (Turbo Vision)
 *   document.c the file being edited: new, load, save
 *   dialog.c   the file dialog for opening and saving
 *   commands.c the file commands (CTRL+O, CTRL+S, ...)
 *   main.c     the editing keys, and the program
 *
 * The text is kept with LF line ends; positions are byte offsets into it.
 * Columns are screen columns, with tabs shown up to the next multiple of
 * tab_width.
 */
#ifndef EDIT_H
#define EDIT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sdk/sixtyfour.h"
#include "tvision/tvision.h"

#define PATH_SIZE   (KERNAL_NAME_MAX + 1)
#define NO_POSITION ((size_t)-1)

/* ---- buffer.c ---- */

typedef struct {
    char  *data;
    size_t capacity;  /* bytes at data */
    size_t gap_start; /* the gap is data[gap_start .. gap_end) */
    size_t gap_end;
} buffer_t;

bool   buffer_init(buffer_t *b);
void   buffer_clear(buffer_t *b);
size_t buffer_length(const buffer_t *b);
char   buffer_at(const buffer_t *b, size_t pos);
bool   buffer_reserve(buffer_t *b, size_t free_bytes);
bool   buffer_insert(buffer_t *b, size_t pos, const char *s, size_t n);
void   buffer_delete(buffer_t *b, size_t pos, size_t n);
char  *buffer_fill_begin(buffer_t *b, size_t size);
void   buffer_fill_end(buffer_t *b, size_t size);
void   buffer_halves(const buffer_t *b, const char **first, size_t *first_len, const char **second,
                     size_t *second_len);

/* ---- text.c ---- */

size_t text_line_start(const buffer_t *b, size_t pos);
size_t text_line_end(const buffer_t *b, size_t pos);
size_t text_next_line(const buffer_t *b, size_t pos);
size_t text_prev_line(const buffer_t *b, size_t pos);
size_t text_column(const buffer_t *b, size_t pos);
size_t text_at_column(const buffer_t *b, size_t line, size_t col);
size_t text_line_number(const buffer_t *b, size_t pos);
size_t text_lines_between(const buffer_t *b, size_t from, size_t to);
size_t text_indent(const buffer_t *b, size_t line);

/* ---- screen.c ---- */

uint32_t screen_cols(void);
uint32_t screen_rows(void);
void     screen_put(uint32_t col, uint32_t row, char c, bool bar);
void     screen_text(uint32_t col, uint32_t row, const char *s, uint32_t width, bool bar);
void     screen_cursor(uint32_t col, uint32_t row);
int      screen_getkey(void);
size_t   format_number(char *out, uint64_t value);
void     text_append(char *dst, size_t size, const char *src);

/* ---- the editor's state ---- */

typedef struct {
    buffer_t text;
    size_t   cursor;          /* position of the cursor in the text */
    size_t   top;             /* start of the first line on screen */
    size_t   left;            /* first column on screen */
    size_t   col;             /* the cursor's column; at a line's end it may be past it */
    bool     changed;         /* changed since loaded or saved */
    bool     overwrite;       /* typing replaces the character at the cursor */
    bool     auto_indent;     /* RETURN indents the new line like the one before */
    int      drive;           /* the file's drive: its device number */
    char     path[PATH_SIZE]; /* the file's path from the drive's root; "" for a new text */
    char     message[128];    /* shown in the status line until the next key */
} editor_t;

/* ---- view.c ---- */

tv_view_t *view_new(editor_t *ed, const tv_rect_t *bounds, tv_scroll_bar_t *h_bar,
                    tv_scroll_bar_t *v_bar);
void       view_follow_cursor(editor_t *ed);
uint32_t   view_text_rows(void);
size_t     view_cursor_column(const editor_t *ed);
bool       view_showing_help(void);
void       view_help(void);

/* ---- window.c ---- */

/* The menus' commands; Turbo Vision's own start below 100. */
enum {
    CM_NEW = 100,
    CM_OPEN,
    CM_SAVE,
    CM_SAVE_AS,
    CM_OVERWRITE,
    CM_ABOUT,
    CM_GO_TO_LINE,
    CM_OPTIONS,
};

bool view_create(tv_program_t *app, editor_t *ed);
void window_changed(editor_t *ed);
int  view_ask(editor_t *ed, const char *question, bool cancel);

/* ---- main.c ---- */

extern size_t tab_width;

bool editor_key(editor_t *ed, int key);

/* ---- document.c ---- */

void        document_new(editor_t *ed);
bool        document_load(editor_t *ed, int drive, const char *path);
bool        document_save(editor_t *ed, int drive, const char *path);
bool        document_exists(int drive, const char *path);
void        device_text(char *out, int device);
const char *document_name(const editor_t *ed);
const char *error_text(int64_t code);

/* ---- dialog.c ---- */

typedef enum {
    DIALOG_OPEN,
    DIALOG_SAVE
} dialog_kind_t;

bool dialog_choose(dialog_kind_t kind, int *drive, char *path);

/* ---- commands.c ---- */

bool command_save_as(editor_t *ed);
bool command_save(editor_t *ed);
void command_open(editor_t *ed);
void command_new(editor_t *ed);
bool command_quit(editor_t *ed);

#endif
