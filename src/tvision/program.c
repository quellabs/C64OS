/*
 * TProgram: the root of the views. It takes the screen and the platform,
 * holds the desktop (and the menu bar and status line a program puts in),
 * makes events of the keys and the mouse, and draws the screen whenever a
 * view asked for that, before it waits for the next event.
 */
#include "tvision/tvision.h"

tv_screen_t          tv_screen;
const tv_platform_t *tv_platform;
tv_view_t           *tv_the_top_view;
tv_program_t        *tv_application;
tv_desk_top_t       *tv_desk_top;
tv_view_t           *tv_menu_bar;
tv_view_t           *tv_status_line;

/**
 * TProgram::handleEvent: ALT+1 to ALT+9 select a window by its number;
 * TV_CM_QUIT ends the program.
 *
 * @param v  the program
 * @param e  the event
 */
static void program_handle_event(tv_view_t *v, tv_event_t *e) {
    if (e->what == TV_EV_KEYDOWN) {
        int key = e->key.key_code;
        if (key >= KEY_ALT('1') && key <= KEY_ALT('9')) {
            void *number = (void *)(uintptr_t)(key - KEY_ALT('0'));
            if (tv_message(&tv_desk_top->group.view, TV_EV_BROADCAST, TV_CM_SELECT_WINDOW_NUM,
                           number)) {
                tv_clear_event(v, e);
            }
        }
    }

    tv_group_handle_event(v, e);
    if (e->what == TV_EV_COMMAND && e->message.command == TV_CM_QUIT) {
        tv_end_modal(v, TV_CM_QUIT);
        tv_clear_event(v, e);
    }
}

const tv_vtable_t tv_program_vtable = {
    .base         = &tv_group_vtable,
    .name         = "TProgram",
    .handle_event = program_handle_event,
};

/**
 * Sets the program up: memory, colours, the screen, and an empty desktop
 * between the top and bottom rows, which are the menu bar's and the
 * status line's (TProgram's constructor).
 *
 * @param p         the program
 * @param platform  the system it runs on
 * @return          false without memory for the screen or the desktop
 */
bool tv_program_init(tv_program_t *p, const tv_platform_t *platform) {
    tv_platform = platform;
    tv_memory_init(platform->grow);
    tv_style()->theme();
    platform->begin(&tv_screen.cols, &tv_screen.rows);
    tv_screen.cells =
        tv_alloc_zero((size_t)tv_screen.cols * (size_t)tv_screen.rows * sizeof(tv_cell_t));

    /* All of the screen is to be drawn first. */
    tv_rect_t r           = tv_rect(0, 0, tv_screen.cols, tv_screen.rows);
    tv_screen.dirty[0]    = r;
    tv_screen.dirty_count = 1;
    tv_screen.paint_area  = r;

    /* The program is the root: modal, focused, the whole screen. */
    *p = (tv_program_t){ 0 };
    tv_group_init(&p->group, &r);
    p->group.view.vt = &tv_program_vtable;
    p->group.view.state =
        TV_SF_VISIBLE | TV_SF_SELECTED | TV_SF_FOCUSED | TV_SF_MODAL | TV_SF_EXPOSED;
    p->group.view.options = 0;
    tv_application        = p;

    r.a.y++;
    r.b.y--;
    tv_desk_top = tv_desk_top_new(&r);
    if (!tv_screen.cells || !tv_desk_top) {
        return false;
    }
    tv_insert(&p->group, &tv_desk_top->group.view);
    return true;
}

/**
 * Runs the program until TV_CM_QUIT (TProgram::run).
 *
 * @param p  the program
 */
void tv_program_run(tv_program_t *p) {
    tv_execute(&p->group.view);
}

/**
 * Ends the program: its views go, and the platform gets the screen back
 * as it was (TProgram's destructor).
 *
 * @param p  the program
 */
void tv_program_done(tv_program_t *p) {
    tv_group_shutdown(&p->group.view);
    tv_platform->end();
    tv_application  = NULL;
    tv_desk_top     = NULL;
    tv_menu_bar     = NULL;
    tv_status_line  = NULL;
    tv_the_top_view = NULL;
}

/**
 * Draws one part of the screen again: it is blanked (what no view covers
 * is black), then the views over it are drawn, cut to it.
 *
 * @param root  the program's view
 * @param a     the part
 */
static void paint_part(tv_view_t *root, const tv_rect_t *a) {
    tv_screen.paint_area = *a;
    for (int y = a->a.y; y < a->b.y; y++) {
        for (int x = a->a.x; x < a->b.x; x++) {
            tv_screen.cells[y * tv_screen.cols + x] = (tv_cell_t){ ' ', 0xAAAAAA, 0x000000, 0 };
        }
    }
    tv_paint(root);
}

/**
 * Draws again the parts of the screen views asked for, if they did, and
 * puts the cursor again if it may have moved; then shows those parts.
 * Views that ask while being drawn are drawn the next time.
 */
void tv_program_redraw(void) {
    if ((!tv_screen.dirty_count && !tv_screen.cursor_moved) || !tv_application
        || !tv_screen.cells) {
        return;
    }
    tv_view_t *root = &tv_application->group.view;

    /* Take the parts asked for, so that new ones wait, and draw each. */
    tv_rect_t parts[TV_DIRTY_PARTS];
    int       count = tv_screen.dirty_count;
    for (int i = 0; i < count; i++) {
        parts[i] = tv_screen.dirty[i];
    }
    tv_screen.dirty_count = 0;
    for (int i = 0; i < count; i++) {
        paint_part(root, &parts[i]);
    }

    /* Show what was drawn, and the cursor (with nothing drawn, only that).
     * Outside a redraw writes are not cut to a part. */
    tv_screen.cursor_moved = false;
    tv_place_cursor(root);
    tv_rect_t none = tv_rect(0, 0, 0, 0);
    for (int i = 0; i < (count ? count : 1); i++) {
        tv_platform->show(tv_screen.cells, tv_screen.cols, tv_screen.rows, count ? parts[i] : none,
                          tv_screen.cursor, tv_screen.cursor_on);
    }
    tv_screen.paint_area = tv_rect(0, 0, tv_screen.cols, tv_screen.rows);
}

/**
 * Puts a menu bar with a menu on the program's top row
 * (TProgram::initMenuBar).
 *
 * @param p     the program
 * @param menu  the menu, which the bar frees
 * @return      false without memory
 */
bool tv_program_init_menu_bar(tv_program_t *p, tv_menu_t *menu) {
    tv_rect_t       r   = tv_rect(0, 0, tv_screen.cols, 1);
    tv_menu_view_t *bar = menu ? tv_menu_bar_new(&r, menu) : NULL;
    if (!bar) {
        return false;
    }
    tv_menu_bar = &bar->view;
    tv_insert(&p->group, tv_menu_bar);
    return true;
}

/**
 * Puts a status line on the program's bottom row
 * (TProgram::initStatusLine).
 *
 * @param p     the program
 * @param defs  its definitions, which it frees
 * @return      false without memory
 */
bool tv_program_init_status_line(tv_program_t *p, tv_status_def_t *defs) {
    tv_rect_t         r = tv_rect(0, tv_screen.rows - 1, tv_screen.cols, tv_screen.rows);
    tv_status_line_t *s = defs ? tv_status_line_new(&r, defs) : NULL;
    if (!s) {
        return false;
    }
    tv_status_line = &s->view;
    tv_insert(&p->group, tv_status_line);
    return true;
}
