/*
 * Searching in an editor: the Find and Replace dialogs (Turbo Vision's
 * editor dialogs, with the same views and options) and Search again. A
 * search goes forward from the cursor and selects what it finds; replacing
 * puts the new text in its place, asking first if Prompt on replace is
 * on, and Replace all goes on to the end. What was searched for and the
 * options stay for the next time, for all editors (TEditor::findStr).
 */
#include "tvision/tvision.h"
#include "lib/lib.h"

#define FIND_SIZE 80

/* The options (TEditor::editorFlags). */
#define EF_CASE_SENSITIVE 0x01
#define EF_WHOLE_WORDS    0x02
#define EF_PROMPT         0x04
#define EF_REPLACE_ALL    0x08
#define EF_DO_REPLACE     0x10

/* The Find dialog's data (TFindDialogRec). */
typedef struct {
    char     find[FIND_SIZE];
    uint16_t options;
} find_rec_t;

/* The Replace dialog's data (TReplaceDialogRec). */
typedef struct {
    char     find[FIND_SIZE];
    char     replace[FIND_SIZE];
    uint16_t options;
} replace_rec_t;

static char     find_str[FIND_SIZE];
static char     replace_str[FIND_SIZE];
static uint16_t flags = EF_PROMPT;

/**
 * Adds an input line with its label above it.
 *
 * @param g      the dialog's group
 * @param y      the label's row; the line is under it
 * @param width  the line's width
 * @param text   the label's text
 */
static void add_input(tv_group_t *g, int y, int width, const char *text) {
    tv_rect_t        r  = tv_rect(3, y + 1, 3 + width, y + 2);
    tv_input_line_t *in = tv_input_line_new(&r, FIND_SIZE - 1);
    if (!in) {
        return;
    }
    tv_insert(g, &in->view);
    r = tv_rect(2, y, 3 + (int)tv_cstr_len(text), y + 1);
    tv_insert(g, tv_label_new(&r, text, &in->view));
}

/**
 * Makes a search dialog: the text to find, the new text when replacing,
 * the options and OK and Cancel (TFindDialog and TReplaceDialog).
 *
 * @param replace  the Replace dialog, else the Find dialog
 * @return         the dialog, or NULL without memory
 */
static tv_dialog_t *search_dialog(bool replace) {
    static const char *const options[] = { "~C~ase sensitive", "~W~hole words only",
                                           "~P~rompt on replace", "~R~eplace all" };
    int                      width     = replace ? 40 : 38;
    int                      height    = replace ? 16 : 12;
    tv_rect_t                r         = tv_rect(0, 0, width, height);
    tv_dialog_t             *d         = tv_dialog_new(&r, replace ? "Replace" : "Find");
    if (!d) {
        return NULL;
    }
    tv_group_t *g = &d->window.group;
    d->window.group.view.options |= TV_OF_CENTERED;
    add_input(g, 2, width - 6, "~T~ext to find");
    if (replace) {
        add_input(g, 5, width - 6, "~N~ew text");
    }
    r = replace ? tv_rect(3, 8, 37, 12) : tv_rect(3, 5, 35, 7);
    tv_insert(g, tv_check_boxes_new(&r, options, replace ? 4 : 2));
    r = tv_rect(width - 24, height - 3, width - 14, height - 1);
    tv_insert(g, tv_button_new(&r, "O~K~", TV_CM_OK, TV_BF_DEFAULT));
    r = tv_rect(width - 12, height - 3, width - 2, height - 1);
    tv_insert(g, tv_button_new(&r, "Cancel", TV_CM_CANCEL, 0));
    tv_select_next(g, false);
    return d;
}

/**
 * Whether the text to find is at a position, with the options.
 *
 * @param e    the editor
 * @param pos  the position
 * @param len  the length of the text to find
 * @return     true if it is
 */
static bool matches(const tv_editor_t *e, size_t pos, size_t len) {
    for (size_t i = 0; i < len; i++) {
        char a = tv_buf_at(&e->buf, pos + i), b = find_str[i];
        if (!(flags & EF_CASE_SENSITIVE)) {
            a = a >= 'a' && a <= 'z' ? (char)(a - 32) : a;
            b = b >= 'a' && b <= 'z' ? (char)(b - 32) : b;
        }
        if (a != b) {
            return false;
        }
    }
    if (!(flags & EF_WHOLE_WORDS)) {
        return true;
    }
    bool left = pos == 0 || !tv_is_word_char(tv_buf_at(&e->buf, pos - 1));
    bool right =
        pos + len >= tv_buf_length(&e->buf) || !tv_is_word_char(tv_buf_at(&e->buf, pos + len));
    return left && right;
}

/**
 * Finds the text from the cursor on and selects it (TEditor::search).
 *
 * @param e  the editor
 * @return   false if it is not there
 */
static bool search(tv_editor_t *e) {
    size_t len = strlen(find_str), length = tv_buf_length(&e->buf);
    for (size_t pos = e->cur_ptr; len > 0 && pos + len <= length; pos++) {
        if (matches(e, pos, len)) {
            tv_editor_set_select(e, pos, pos + len, false);
            tv_editor_update(e);
            return true;
        }
    }
    return false;
}

/**
 * Searches, and replaces when replacing: once, or to the end with Replace
 * all; asking at each place with Prompt on replace
 * (TEditor::doSearchReplace).
 *
 * @param e  the editor
 */
static void search_replace(tv_editor_t *e) {
    bool     all = (flags & (EF_REPLACE_ALL | EF_DO_REPLACE)) == (EF_REPLACE_ALL | EF_DO_REPLACE);
    bool     any = false;
    uint16_t answer;
    do {
        answer = TV_CM_CANCEL;
        if (!search(e)) {
            if (!all || !any) {
                tv_message_box("Search string not found.", TV_MF_ERROR | TV_MF_OK_BUTTON);
            }
        } else if (flags & EF_DO_REPLACE) {
            any    = true;
            answer = TV_CM_YES;
            if (flags & EF_PROMPT) {
                answer = tv_message_box("Replace this occurrence?",
                                        TV_MF_CONFIRMATION | TV_MF_YES_NO_CANCEL);
            }
            if (answer == TV_CM_YES) {
                tv_editor_insert_text(e, replace_str, strlen(replace_str));
                tv_editor_update(e);
            }
        }
    } while (answer != TV_CM_CANCEL && all);
}

/**
 * Find: asks for the text and the options, then searches.
 *
 * @param e  the editor
 */
static void find(tv_editor_t *e) {
    find_rec_t rec = { .options = flags & (EF_CASE_SENSITIVE | EF_WHOLE_WORDS) };
    memcpy(rec.find, find_str, FIND_SIZE);
    if (tv_execute_dialog(search_dialog(false), &rec) != TV_CM_OK) {
        return;
    }
    memcpy(find_str, rec.find, FIND_SIZE);
    flags = (uint16_t)((flags & EF_PROMPT) | (rec.options & ~EF_DO_REPLACE));
    search_replace(e);
}

/**
 * Replace: asks for the texts and the options, then replaces.
 *
 * @param e  the editor
 */
static void replace(tv_editor_t *e) {
    replace_rec_t rec = { .options = flags & ~EF_DO_REPLACE };
    memcpy(rec.find, find_str, FIND_SIZE);
    memcpy(rec.replace, replace_str, FIND_SIZE);
    if (tv_execute_dialog(search_dialog(true), &rec) != TV_CM_OK) {
        return;
    }
    memcpy(find_str, rec.find, FIND_SIZE);
    memcpy(replace_str, rec.replace, FIND_SIZE);
    flags = (uint16_t)(rec.options | EF_DO_REPLACE);
    search_replace(e);
}

/**
 * Carries out a search command.
 *
 * @param e        the editor
 * @param command  TV_CM_FIND, TV_CM_REPLACE or TV_CM_SEARCH_AGAIN
 * @return         false for any other command
 */
bool tv_editor_search_command(tv_editor_t *e, uint16_t command) {
    if (command == TV_CM_FIND) {
        find(e);
    } else if (command == TV_CM_REPLACE) {
        replace(e);
    } else if (command == TV_CM_SEARCH_AGAIN) {
        search_replace(e);
    } else {
        return false;
    }
    return true;
}
