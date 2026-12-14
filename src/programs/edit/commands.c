/*
 * The file commands: CTRL+O open, CTRL+S save, CTRL+W save as, CTRL+N new,
 * CTRL+Q quit. Each that would drop unsaved changes asks first.
 */
#include "edit.h"
#include "lib/lib.h"

/**
 * Saves the text under a name chosen in the file dialog. Replacing another
 * file that exists is asked first.
 *
 * @param ed  the editor
 * @return    true if it was saved
 */
bool command_save_as(editor_t *ed) {
    int  drive = ed->drive;
    char path[PATH_SIZE];
    memcpy(path, ed->path, strlen(ed->path) + 1);
    if (!tv_file_dialog(tv_sixtyfour_files(), "Save File As", "~S~ave", &drive, path)) {
        return false;
    }

    /* Another file by that name: ask before overwriting it. */
    bool same = drive == ed->drive && strcmp(path, ed->path) == 0;
    if (!same && document_exists(drive, path)) {
        char question[PATH_SIZE + 32] = "Replace ";
        text_append(question, sizeof question, path);
        text_append(question, sizeof question, "?");
        if (view_ask(ed, question, false) != 'Y') {
            return false;
        }
    }
    return document_save(ed, drive, path);
}

/**
 * Saves the text to its file, or asks for a name if it has none.
 *
 * @param ed  the editor
 * @return    true if it was saved
 */
bool command_save(editor_t *ed) {
    if (!ed->path[0]) {
        return command_save_as(ed);
    }
    return document_save(ed, ed->drive, ed->path);
}

/**
 * Makes sure unsaved changes are not lost by accident: asks whether to save
 * them, and saves if so.
 *
 * @param ed  the editor
 * @return    true to go on (saved, or the changes may go), false to stay
 */
static bool may_discard(editor_t *ed) {
    if (!ed->text->modified) {
        return true;
    }
    char question[PATH_SIZE + 32] = "Save changes to ";
    text_append(question, sizeof question, document_name(ed));
    text_append(question, sizeof question, "?");
    int answer = view_ask(ed, question, true);
    if (answer == 'Y') {
        return command_save(ed);
    }
    return answer == 'N';
}

/**
 * Opens another file chosen in the file dialog.
 *
 * @param ed  the editor
 */
void command_open(editor_t *ed) {
    if (!may_discard(ed)) {
        return;
    }
    int  drive = ed->drive;
    char path[PATH_SIZE];
    memcpy(path, ed->path, strlen(ed->path) + 1);
    if (tv_file_dialog(tv_sixtyfour_files(), "Open a File", "~O~pen", &drive, path)) {
        document_load(ed, drive, path);
    }
}

/**
 * Starts a new, empty text.
 *
 * @param ed  the editor
 */
void command_new(editor_t *ed) {
    if (may_discard(ed)) {
        int drive = ed->drive;
        document_new(ed);
        ed->drive = drive;
    }
}

/**
 * Whether the editor may end: asks about unsaved changes.
 *
 * @param ed  the editor
 * @return    true to quit
 */
bool command_quit(editor_t *ed) {
    return may_discard(ed);
}
