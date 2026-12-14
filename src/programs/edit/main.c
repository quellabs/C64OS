/*
 * EDIT.PRG: a full-screen text editor for BASIC programs and other text
 * files, a Turbo Vision program (src/tvision). Started from BASIC with
 * LOAD "EDIT.PRG" and RUN, it starts with an empty text; F3 or CTRL+O
 * opens a file with the file dialog. When it quits, the screen is put
 * back as it was.
 *
 * The editing is Turbo Vision's editor: the cursor keys move, with SHIFT
 * they select; CTRL+X, C and V cut, copy and paste; CTRL+Z undoes; CTRL+F
 * finds and CTRL+R replaces. The menus (F10, ALT+F and the like) and the
 * status line have the file commands (window.c); F1 shows the keys.
 */
#include "edit.h"
#include "lib/lib.h"
#include "tvision/tvision.h"

/**
 * Runs the editor until it quits.
 *
 * @return  0, or 1 if there was no memory for the text or the views
 */
int main(void) {
    static editor_t     ed;
    static tv_program_t app;
    int64_t             start_drive = k_drive_get();

    /* An empty text on a desktop in the Workbench style. */
    tv_set_style(&tv_style_workbench);
    bool ok = tv_program_init(&app, tv_sixtyfour()) && view_create(&app, &ed);
    if (ok) {
        document_new(&ed);
        window_changed(&ed);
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
