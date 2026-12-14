/*
 * EDIT.PRG, the text editor: shared declarations of its modules.
 *
 *   window.c   the window with Turbo Vision's editor in it, the menus and
 *              the status line
 *   dialogs.c  Go to line, the editor's options, the keys, questions
 *   document.c the file being edited: new, load, save
 *   commands.c the file commands (open, save, save as, new, quit)
 *   strings.c  small text helpers
 *   main.c     the program
 *
 * The text itself, its editing keys, the clipboard and searching are Turbo
 * Vision's editor (src/tvision/editor.c and the files next to it).
 */
#ifndef EDIT_H
#define EDIT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sdk/sixtyfour.h"
#include "tvision/tvision.h"

#define PATH_SIZE (KERNAL_NAME_MAX + 1)

/* ---- strings.c ---- */

size_t format_number(char *out, uint64_t value);
void   text_append(char *dst, size_t size, const char *src);

/* ---- the editor's state ---- */

typedef struct {
    tv_editor_t *text;            /* the text, in Turbo Vision's editor */
    int          drive;           /* the file's drive: its device number */
    char         path[PATH_SIZE]; /* the file's path from the drive's root; "" for a new text */
    char         message[128];    /* shown in the status line until the next key */
} editor_t;

/* ---- window.c ---- */

/* The menus' commands; Turbo Vision's own are below 100. */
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

/* ---- dialogs.c ---- */

void show_keys(void);
void show_about(void);
void go_to_line(editor_t *ed);
void editor_options(editor_t *ed);
int  view_ask(editor_t *ed, const char *question, bool cancel);

/* ---- document.c ---- */

void        document_new(editor_t *ed);
bool        document_load(editor_t *ed, int drive, const char *path);
bool        document_save(editor_t *ed, int drive, const char *path);
bool        document_exists(int drive, const char *path);
void        device_text(char *out, int device);
const char *document_name(const editor_t *ed);

/* ---- commands.c ---- */

bool command_save_as(editor_t *ed);
bool command_save(editor_t *ed);
void command_open(editor_t *ed);
void command_new(editor_t *ed);
bool command_quit(editor_t *ed);

#endif
