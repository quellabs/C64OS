/*
 * The editor's window, menus and status line (Turbo Vision, src/tvision):
 * a blue window filling the desktop with Turbo Vision's editor in it,
 * titled with the file's name, with scroll bars; the menu bar (File, Edit,
 * Search, Options, Window, Help); and the status line with the keys and,
 * as its hint, the cursor's line and column, the typing mode and whether
 * the text has changed, or a message instead. The window carries out the
 * file commands and opens the dialogs (dialogs.c); the editor does the
 * editing, the clipboard and searching itself. Quitting (ALT+X, CTRL+Q,
 * the close box) asks about unsaved changes as the program ends.
 */
#include "edit.h"
#include "lib/lib.h"
#include "tvision/tvision.h"

/* The editor's window: a TWindow that knows the editor. */
typedef struct {
    tv_window_t window;
    editor_t   *ed;
} edit_window_t;

static edit_window_t *window;

/**
 * The File menu.
 *
 * @param next  the menus after it
 * @return      its item in the bar
 */
static tv_menu_item_t *file_menu(tv_menu_item_t *next) {
    tv_menu_item_t *items =
        tv_menu_item("Save ~a~s...", CM_SAVE_AS, KEY_CTRL('W'), "Ctrl+W",
                     tv_menu_line(tv_menu_item("E~x~it", TV_CM_QUIT, KEY_ALT('X'), "Alt+X", NULL)));
    items = tv_menu_item("~O~pen...", CM_OPEN, KEY_F(3), "F3",
                         tv_menu_item("~S~ave", CM_SAVE, KEY_F(2), "F2", items));
    return tv_sub_menu("~F~ile", tv_menu_item("~N~ew", CM_NEW, KEY_CTRL('N'), "Ctrl+N", items),
                       next);
}

/**
 * The Edit menu: the editor's commands, which it enables while it has the
 * focus and they can be done.
 *
 * @param next  the menus after it
 * @return      its item in the bar
 */
static tv_menu_item_t *edit_menu(tv_menu_item_t *next) {
    tv_menu_item_t *items = tv_menu_line(
        tv_menu_item("~G~o to line...", CM_GO_TO_LINE, KEY_CTRL('G'), "Ctrl+G",
                     tv_menu_item("~O~verwrite", CM_OVERWRITE, KEY_INSERT, "Ins", NULL)));
    items = tv_menu_item("C~l~ear", TV_CM_CLEAR, 0, "Del",
                         tv_menu_item("Select ~a~ll", TV_CM_SELECT_ALL, 0, "Ctrl+A", items));
    items = tv_menu_item("~C~opy", TV_CM_COPY, 0, "Ctrl+C",
                         tv_menu_item("~P~aste", TV_CM_PASTE, 0, "Ctrl+V", items));
    items = tv_menu_item("~U~ndo", TV_CM_UNDO, 0, "Ctrl+Z",
                         tv_menu_line(tv_menu_item("Cu~t~", TV_CM_CUT, 0, "Ctrl+X", items)));
    return tv_sub_menu("~E~dit", items, next);
}

/**
 * The menu bar's menus. The editor's keys (CTRL+X and the others) are the
 * editor's own; the menus only show them.
 *
 * @return  the menu, or NULL without memory
 */
static tv_menu_t *menus(void) {
    tv_menu_item_t *help =
        tv_sub_menu("~H~elp",
                    tv_menu_item("~K~eys", TV_CM_HELP, KEY_F1, "F1",
                                 tv_menu_item("~A~bout...", CM_ABOUT, 0, NULL, NULL)),
                    NULL);
    tv_menu_item_t *windows =
        tv_sub_menu("~W~indow",
                    tv_menu_item("~Z~oom", TV_CM_ZOOM, KEY_F(5), "F5",
                                 tv_menu_item("~S~ize/Move", TV_CM_RESIZE, 0, NULL, NULL)),
                    help);
    tv_menu_item_t *options =
        tv_sub_menu("~O~ptions", tv_menu_item("~E~ditor...", CM_OPTIONS, 0, NULL, NULL), windows);
    tv_menu_item_t *search = tv_menu_item(
        "~F~ind...", TV_CM_FIND, 0, "Ctrl+F",
        tv_menu_item("~R~eplace...", TV_CM_REPLACE, 0, "Ctrl+R",
                     tv_menu_item("~S~earch again", TV_CM_SEARCH_AGAIN, 0, "Ctrl+L", NULL)));
    return tv_menu_new(file_menu(edit_menu(tv_sub_menu("~S~earch", search, options))));
}

/**
 * The status line's keys; CTRL+O, CTRL+S and CTRL+Q work without showing.
 *
 * @return  its definitions, or NULL without memory
 */
static tv_status_def_t *status_keys(void) {
    tv_status_item_t *keys =
        tv_status_item(NULL, KEY_CTRL('O'), CM_OPEN,
                       tv_status_item(NULL, KEY_CTRL('S'), CM_SAVE,
                                      tv_status_item(NULL, KEY_CTRL('Q'), TV_CM_QUIT, NULL)));
    keys = tv_status_item("~Alt+X~ Exit", KEY_ALT('X'), TV_CM_QUIT,
                          tv_status_item("~F10~ Menu", KEY_F(10), TV_CM_MENU, keys));
    keys = tv_status_item("~F2~ Save", KEY_F(2), CM_SAVE,
                          tv_status_item("~F3~ Open", KEY_F(3), CM_OPEN, keys));
    return tv_status_def(0, 0xFFFF, tv_status_item("~F1~ Help", KEY_F1, TV_CM_HELP, keys), NULL);
}

/**
 * The status line's hint: a message, or where the cursor is, the typing
 * mode and whether the text has changed.
 *
 * @param s    the status line
 * @param ctx  the help context
 * @return     the hint
 */
static const char *hint(tv_status_line_t *s, uint16_t ctx) {
    static char        text[160];
    const editor_t    *ed = window ? window->ed : NULL;
    const tv_editor_t *e  = ed ? ed->text : NULL;
    (void)s;
    (void)ctx;
    if (!e || ed->message[0]) {
        return ed ? ed->message : "";
    }

    char number[24];
    text[0] = 0;
    text_append(text, sizeof text, "Line ");
    format_number(number, tv_editor_line(e));
    text_append(text, sizeof text, number);
    text_append(text, sizeof text, " Col ");
    format_number(number, tv_editor_column(e));
    text_append(text, sizeof text, number);
    text_append(text, sizeof text, e->overwrite ? " OVR" : " INS");
    text_append(text, sizeof text, e->modified ? " Modified" : "");
    return text;
}

/**
 * Carries out one of the menus' commands that are not the editor's.
 *
 * @param ed       the editor
 * @param command  the command
 * @return         false if it is not one of them
 */
static bool edit_command(editor_t *ed, uint16_t command) {
    switch (command) {
    case CM_NEW:
        command_new(ed);
        break;
    case CM_OPEN:
        command_open(ed);
        break;
    case CM_SAVE:
        command_save(ed);
        break;
    case CM_SAVE_AS:
        command_save_as(ed);
        break;
    case CM_OVERWRITE:
        tv_editor_set_overwrite(ed->text, !ed->text->overwrite);
        break;
    case TV_CM_HELP:
        show_keys();
        break;
    case CM_ABOUT:
        show_about();
        break;
    case CM_GO_TO_LINE:
        go_to_line(ed);
        break;
    case CM_OPTIONS:
        editor_options(ed);
        break;
    default:
        return false;
    }
    return true;
}

/**
 * The menus' commands; closing the window quits. A key or command clears
 * the status line's message.
 *
 * @param v  the window
 * @param e  the event
 */
static void window_handle_event(tv_view_t *v, tv_event_t *e) {
    edit_window_t *w = (edit_window_t *)v;
    if (e->what & (TV_EV_KEYDOWN | TV_EV_COMMAND | TV_EV_MOUSE_DOWN)) {
        w->ed->message[0] = 0;
    }
    if (e->what == TV_EV_COMMAND && e->message.command == TV_CM_CLOSE
        && (e->message.info == NULL || e->message.info == v)) {
        tv_event_t quit      = { .what = TV_EV_COMMAND };
        quit.message.command = TV_CM_QUIT;
        tv_put_event(v, &quit);
        tv_clear_event(v, e);
        return;
    }
    if (e->what == TV_EV_COMMAND && edit_command(w->ed, e->message.command)) {
        tv_clear_event(v, e);
        window_changed(w->ed);
        return;
    }
    tv_window_handle_event(v, e);
}

/**
 * Before the program ends: asks about unsaved changes.
 *
 * @param v        the window
 * @param command  the command
 * @return         false to stay
 */
static bool window_valid(tv_view_t *v, uint16_t command) {
    if (command == TV_CM_QUIT) {
        return command_quit(((edit_window_t *)v)->ed);
    }
    return tv_group_valid(v, command);
}

static const tv_vtable_t window_vtable = {
    .base         = &tv_window_vtable,
    .name         = "EditWindow",
    .handle_event = window_handle_event,
    .valid        = window_valid,
};

/**
 * Makes the editor's views: the menu bar, the status line, and the window
 * with Turbo Vision's editor, filling the desktop.
 *
 * @param app  the program
 * @param ed   the editor; gets its text
 * @return     false without memory for them
 */
bool view_create(tv_program_t *app, editor_t *ed) {
    if (!tv_program_init_status_line(app, status_keys())
        || !tv_program_init_menu_bar(app, menus())) {
        return false;
    }
    ((tv_status_line_t *)tv_status_line)->hint = hint;

    tv_rect_t r = tv_get_extent(&tv_desk_top->group.view);
    window      = tv_alloc_zero(sizeof *window);
    if (!window) {
        return false;
    }
    tv_window_init(&window->window, &r, "Untitled", 1);
    window->window.group.view.vt = &window_vtable;
    window->ed                   = ed;

    tv_scroll_bar_t *h_bar  = tv_window_standard_scroll_bar(&window->window, TV_SB_HORIZONTAL);
    tv_scroll_bar_t *v_bar  = tv_window_standard_scroll_bar(&window->window, TV_SB_VERTICAL);
    tv_rect_t        inside = tv_window_interior(&window->window);
    ed->text                = tv_editor_new(&inside, h_bar, v_bar);
    if (!ed->text) {
        return false;
    }
    tv_insert(&window->window.group, &ed->text->view);
    tv_insert(&tv_desk_top->group, &window->window.group.view);
    return true;
}

/**
 * After a command: the window's title follows the file's name, and the
 * editor shows the text and the cursor as they are now.
 *
 * @param ed  the editor
 */
void window_changed(editor_t *ed) {
    const char *name = document_name(ed);
    if (window && (!window->window.title || strcmp(window->window.title, name) != 0)) {
        tv_window_set_title(&window->window, name);
    }
    tv_editor_update(ed->text);
    tv_draw_view(&window->window.group.view);
}
