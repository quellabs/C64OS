/*
 * The editor's window, menus and status line (Turbo Vision, src/tvision):
 * a blue window filling the desktop with the text in it, titled with the
 * file's name, with scroll bars; the menu bar (File, Edit, Options,
 * Window, Help); and the status line with the keys and, as its hint, the
 * cursor's line and column, the typing mode and whether the text has
 * changed, or a message instead. The window carries out the menus'
 * commands: Go to line and the editor's options are dialogs, questions
 * are message boxes. Quitting (ALT+X, CTRL+Q, the close box) asks about unsaved
 * changes as the program ends.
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
    return tv_sub_menu(
        "~F~ile",
        tv_menu_item("~N~ew", CM_NEW, KEY_CTRL('N'), "Ctrl+N",
                     tv_menu_item("~O~pen...", CM_OPEN, KEY_F(3), "F3",
                                  tv_menu_item("~S~ave", CM_SAVE, KEY_F(2), "F2",
                                               tv_menu_item("Save ~a~s...", CM_SAVE_AS,
                                                            KEY_CTRL('W'), "Ctrl+W",
                                                            tv_menu_line(tv_menu_item(
                                                                "E~x~it", TV_CM_QUIT, KEY_ALT('X'),
                                                                "Alt+X", NULL)))))),
        next);
}

/**
 * The Edit menu. Undo and the clipboard are not there yet: their commands
 * are disabled.
 *
 * @param next  the menus after it
 * @return      its item in the bar
 */
static tv_menu_item_t *edit_menu(tv_menu_item_t *next) {
    tv_menu_item_t *overwrite = tv_menu_item("~O~verwrite", CM_OVERWRITE, KEY_INSERT, "Ins", NULL);
    tv_menu_item_t *clipboard = tv_menu_item(
        "Cu~t~", TV_CM_CUT, 0, "Ctrl+X",
        tv_menu_item("~C~opy", TV_CM_COPY, 0, "Ctrl+C",
                     tv_menu_item("~P~aste", TV_CM_PASTE, 0, "Ctrl+V",
                                  tv_menu_line(tv_menu_item("~G~o to line...", CM_GO_TO_LINE,
                                                            KEY_CTRL('G'), "Ctrl+G", overwrite)))));
    return tv_sub_menu(
        "~E~dit", tv_menu_item("~U~ndo", TV_CM_UNDO, 0, "Ctrl+Z", tv_menu_line(clipboard)), next);
}

/**
 * The menu bar's menus. CTRL+O, CTRL+S and CTRL+Q work as well, in the
 * text (main.c).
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
    return tv_menu_new(file_menu(edit_menu(options)));
}

/**
 * The status line's keys.
 *
 * @return  its definitions, or NULL without memory
 */
static tv_status_def_t *status_keys(void) {
    tv_status_item_t *keys =
        tv_status_item("~Alt+X~ Exit", KEY_ALT('X'), TV_CM_QUIT,
                       tv_status_item("~F10~ Menu", KEY_F(10), TV_CM_MENU, NULL));
    keys = tv_status_item("~F2~ Save", KEY_F(2), CM_SAVE,
                          tv_status_item("~F3~ Open", KEY_F(3), CM_OPEN, keys));
    return tv_status_def(0, 0xFFFF, tv_status_item("~F1~ Help", KEY_F1, TV_CM_HELP, keys), NULL);
}

/**
 * The status line's hint: the help's, a message, or where the cursor is,
 * the typing mode and whether the text has changed.
 *
 * @param s    the status line
 * @param ctx  the help context
 * @return     the hint
 */
static const char *hint(tv_status_line_t *s, uint16_t ctx) {
    static char     text[160];
    const editor_t *ed = window ? window->ed : NULL;
    (void)s;
    (void)ctx;
    if (view_showing_help()) {
        return "Press any key to go back";
    }
    if (!ed || ed->message[0]) {
        return ed ? ed->message : "";
    }

    char number[24];
    text[0] = 0;
    text_append(text, sizeof text, "Line ");
    format_number(number, text_line_number(&ed->text, ed->cursor));
    text_append(text, sizeof text, number);
    text_append(text, sizeof text, " Col ");
    format_number(number, view_cursor_column(ed) + 1);
    text_append(text, sizeof text, number);
    text_append(text, sizeof text, ed->overwrite ? " OVR" : " INS");
    text_append(text, sizeof text, ed->changed ? " Modified" : "");
    return text;
}

/**
 * Adds a button to a dialog.
 *
 * @param d        the dialog
 * @param x        its left column
 * @param y        its row
 * @param title    its title
 * @param command  its command
 */
static void add_button(tv_dialog_t *d, int x, int y, const char *title, uint16_t command) {
    tv_rect_t r = tv_rect(x, y, x + 10, y + 2);
    tv_insert(&d->window.group,
              tv_button_new(&r, title, command, command == TV_CM_OK ? TV_BF_DEFAULT : 0));
}

/**
 * Makes a dialog in the middle of the desktop, with OK and Cancel at the
 * bottom.
 *
 * @param width   its width
 * @param height  its height
 * @param title   its title
 * @return        the dialog, or NULL without memory
 */
static tv_dialog_t *centred_dialog(int width, int height, const char *title) {
    tv_rect_t    r = tv_rect(0, 0, width, height);
    tv_dialog_t *d = tv_dialog_new(&r, title);
    if (d) {
        d->window.group.view.options |= TV_OF_CENTERED;
        add_button(d, width / 2 - 11, height - 3, "O~K~", TV_CM_OK);
        add_button(d, width / 2 + 1, height - 3, "Cancel", TV_CM_CANCEL);
    }
    return d;
}

/**
 * Edit, Go to line: asks for a line's number in a dialog and puts the
 * cursor at its start (the last line's for a number past the end).
 *
 * @param ed  the editor
 */
static void go_to_line(editor_t *ed) {
    tv_dialog_t *d = centred_dialog(34, 8, "Go to Line");
    if (!d) {
        return;
    }
    tv_rect_t        r  = tv_rect(18, 2, 28, 3);
    tv_input_line_t *in = tv_input_line_new(&r, 8);
    tv_insert(&d->window.group, &in->view);
    r = tv_rect(3, 2, 17, 3);
    tv_insert(&d->window.group, tv_label_new(&r, "~L~ine number", &in->view));
    tv_select(&in->view);

    char number[9] = "";
    if (tv_execute_dialog(d, number) != TV_CM_OK) {
        return;
    }
    size_t wanted = 0, line = 0;
    for (const char *p = number; *p >= '0' && *p <= '9'; p++) {
        wanted = wanted * 10 + (size_t)(*p - '0');
    }
    for (size_t i = 1; i < wanted && text_next_line(&ed->text, line) != NO_POSITION; i++) {
        line = text_next_line(&ed->text, line);
    }
    ed->cursor = line;
    ed->col    = 0;
}

/* The options dialog's data: in the order its views were inserted. */
typedef struct {
    uint16_t checks; /* 1: auto indent, 2: overwrite */
    uint16_t tab;    /* 0, 1, 2: tab width 2, 4, 8 */
} options_t;

/**
 * Options, Editor: auto indent, overwrite and the tab width in a dialog
 * with check boxes and radio buttons.
 *
 * @param ed  the editor
 */
static void editor_options(editor_t *ed) {
    static const char *const checks[] = { "~A~uto indent", "~O~verwrite" };
    static const char *const tabs[]   = { "~2~", "~4~", "~8~" };
    tv_dialog_t             *d        = centred_dialog(42, 10, "Editor Options");
    if (!d) {
        return;
    }
    tv_group_t *g  = &d->window.group;
    tv_rect_t   r  = tv_rect(3, 3, 22, 5);
    tv_view_t  *cb = tv_check_boxes_new(&r, checks, 2);
    tv_insert(g, cb);
    r = tv_rect(2, 2, 12, 3);
    tv_insert(g, tv_label_new(&r, "~E~diting", cb));
    r             = tv_rect(25, 3, 37, 6);
    tv_view_t *rb = tv_radio_buttons_new(&r, tabs, 3);
    tv_insert(g, rb);
    r = tv_rect(24, 2, 36, 3);
    tv_insert(g, tv_label_new(&r, "~T~ab width", rb));
    tv_select(cb);

    options_t o = { (uint16_t)((ed->auto_indent ? 1 : 0) | (ed->overwrite ? 2 : 0)),
                    (uint16_t)(tab_width == 2   ? 0
                               : tab_width == 8 ? 2
                                                : 1) };
    if (tv_execute_dialog(d, &o) == TV_CM_OK) {
        ed->auto_indent = (o.checks & 1) != 0;
        ed->overwrite   = (o.checks & 2) != 0;
        tab_width       = o.tab == 0 ? 2 : o.tab == 2 ? 8 : 4;
    }
}

/**
 * Carries out one of the menus' commands.
 *
 * @param ed       the editor
 * @param command  the command
 * @return         false if it is not one of them
 */
static bool edit_command(editor_t *ed, uint16_t command) {
    ed->message[0] = 0;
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
        ed->overwrite = !ed->overwrite;
        break;
    case TV_CM_HELP:
        view_help();
        break;
    case CM_ABOUT:
        tv_message_box("\x03SIXTYFOUR EDIT\n\n\x03The text editor of SIXTYFOUR OS",
                       TV_MF_INFORMATION | TV_MF_OK_BUTTON);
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
 * The menus' commands; closing the window quits.
 *
 * @param v  the window
 * @param e  the event
 */
static void window_handle_event(tv_view_t *v, tv_event_t *e) {
    edit_window_t *w = (edit_window_t *)v;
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
 * with the text, filling the desktop.
 *
 * @param app  the program
 * @param ed   the editor
 * @return     false without memory for them
 */
bool view_create(tv_program_t *app, editor_t *ed) {
    static const uint16_t later[] = { TV_CM_UNDO, TV_CM_CUT, TV_CM_COPY, TV_CM_PASTE };
    tv_disable_commands(later, sizeof later / sizeof later[0]);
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
    tv_window_init(&window->window, &r, document_name(ed), 1);
    window->window.group.view.vt = &window_vtable;
    window->ed                   = ed;

    tv_scroll_bar_t *h_bar  = tv_window_standard_scroll_bar(&window->window, TV_SB_HORIZONTAL);
    tv_scroll_bar_t *v_bar  = tv_window_standard_scroll_bar(&window->window, TV_SB_VERTICAL);
    tv_rect_t        inside = tv_window_interior(&window->window);
    tv_view_t       *text   = view_new(ed, &inside, h_bar, v_bar);
    if (!text) {
        return false;
    }
    tv_insert(&window->window.group, text);
    tv_insert(&tv_desk_top->group, &window->window.group.view);
    return true;
}

/**
 * After a change: the window's title follows the file's name, and the
 * text view follows the cursor.
 *
 * @param ed  the editor
 */
void window_changed(editor_t *ed) {
    const char *name = document_name(ed);
    if (window && (!window->window.title || strcmp(window->window.title, name) != 0)) {
        tv_window_set_title(&window->window, name);
    }
    view_follow_cursor(ed);
    tv_draw_view(&window->window.group.view);
}

/**
 * Asks a question in a message box.
 *
 * @param ed        the editor
 * @param question  the question, such as "Save changes?"
 * @param cancel    offer Cancel besides Yes and No
 * @return          'Y' or 'N', or 0 for Cancel (also ESC)
 */
int view_ask(editor_t *ed, const char *question, bool cancel) {
    uint16_t buttons = TV_MF_YES_BUTTON | TV_MF_NO_BUTTON | (cancel ? TV_MF_CANCEL_BUTTON : 0);
    ed->message[0]   = 0;
    uint16_t answer  = tv_message_box(question, TV_MF_CONFIRMATION | buttons);
    return answer == TV_CM_YES ? 'Y' : answer == TV_CM_NO ? 'N' : 0;
}
