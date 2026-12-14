/*
 * TMenuView: what the menu bar and the menu boxes share. While a menu is
 * open it runs modally (tv_menu_view_execute): the arrows move between
 * its items, RETURN or a click chooses one, a letter chooses the item it
 * marks, ESC goes back; an item with a submenu opens a menu box below or
 * beside it, which runs in its turn. The command chosen comes back to the
 * menu bar, which sends it.
 */
#include "tvision/tvision.h"

typedef enum {
    DO_NOTHING,
    DO_SELECT,
    DO_RETURN
} action_t;

/* A menu running: its event and what it is to do next. */
typedef struct {
    tv_menu_view_t *m;
    tv_event_t      e;
    action_t        action;
    bool            auto_select;  /* open the current item's submenu at once */
    bool            mouse_active; /* the mouse has been on an item */
    uint16_t        result;
} run_t;

/**
 * The menu bar a menu belongs to: the top of its parents.
 *
 * @param m  the menu
 * @return   the topmost
 */
static tv_menu_view_t *top_menu(tv_menu_view_t *m) {
    while (m->parent_menu) {
        m = m->parent_menu;
    }
    return m;
}

/**
 * Whether a menu is the bar: one row high, its items side by side.
 *
 * @param m  the menu
 * @return   true for the bar
 */
static bool is_bar(const tv_menu_view_t *m) {
    return m->view.size.y == 1;
}

/**
 * Where an item is in its menu (TMenuView::getItemRect): its cells in
 * the bar, after the style's separators, or its row inside the box's
 * frame.
 *
 * @param m     the menu
 * @param item  the item
 * @return      its rectangle in the menu
 */
tv_rect_t tv_menu_item_rect(const tv_menu_view_t *m, const tv_menu_item_t *item) {
    int at  = 1;
    int sep = tv_style()->separator ? 1 : 0;
    for (const tv_menu_item_t *p = m->menu->items; p && p != item; p = p->next) {
        at += is_bar(m) ? (p->name ? (int)tv_cstr_len(p->name) + 2 + sep : 0) : 1;
    }
    if (is_bar(m)) {
        return tv_rect(at, 0, at + (item->name ? (int)tv_cstr_len(item->name) + 2 : 0), 1);
    }
    return tv_rect(2, at, m->view.size.x - 2, at + 1);
}

/**
 * Makes the item under the mouse the current one, or none
 * (TMenuView::trackMouse).
 *
 * @param r  the running menu
 */
static void track_mouse(run_t *r) {
    tv_point_t mouse = tv_make_local(&r->m->view, r->e.mouse.where);
    for (r->m->current = r->m->menu->items; r->m->current; r->m->current = r->m->current->next) {
        tv_rect_t rect = tv_menu_item_rect(r->m, r->m->current);
        if (tv_rect_contains(&rect, mouse)) {
            r->mouse_active = true;
            return;
        }
    }
}

/**
 * The item before another in a menu; the first's is the last.
 *
 * @param menu  the menu
 * @param item  the item
 * @return      the one before it
 */
static tv_menu_item_t *prev_item(const tv_menu_t *menu, const tv_menu_item_t *item) {
    tv_menu_item_t *p = menu->items;
    if (p == item) {
        while (p->next) {
            p = p->next;
        }
        return p;
    }
    while (p->next != item) {
        p = p->next;
    }
    return p;
}

/**
 * Moves to the next or previous item that is not a line, round the end
 * (TMenuView::trackKey).
 *
 * @param m        the menu
 * @param forward  to the next one
 */
static void track_key(tv_menu_view_t *m, bool forward) {
    if (!m->current) {
        return;
    }
    do {
        if (forward) {
            m->current = m->current->next ? m->current->next : m->menu->items;
        } else {
            m->current = prev_item(m->menu, m->current);
        }
    } while (!m->current->name);
}

/**
 * Whether the mouse is on the bar's item this box opened from
 * (TMenuView::mouseInOwner).
 *
 * @param m  the box
 * @param e  the mouse event
 * @return   true if it is
 */
static bool mouse_in_owner(const tv_menu_view_t *m, const tv_event_t *e) {
    const tv_menu_view_t *parent = m->parent_menu;
    if (!parent || !is_bar(parent) || !parent->current) {
        return false;
    }
    tv_rect_t rect = tv_menu_item_rect(parent, parent->current);
    return tv_rect_contains(&rect, tv_make_local(&parent->view, e->mouse.where));
}

/**
 * Whether the mouse is in a menu this one opened from (mouseInMenus).
 *
 * @param m  the menu
 * @param e  the mouse event
 * @return   true if it is
 */
static bool mouse_in_menus(const tv_menu_view_t *m, const tv_event_t *e) {
    const tv_menu_view_t *p = m->parent_menu;
    while (p && !tv_mouse_in_view(&p->view, e->mouse.where)) {
        p = p->parent_menu;
    }
    return p != NULL;
}

/**
 * The mouse in a running menu: pressing, letting go and dragging over the
 * items choose them; outside the menus it goes back.
 *
 * @param r  the running menu
 */
static void on_mouse(run_t *r) {
    tv_menu_view_t *m  = r->m;
    bool            in = tv_mouse_in_view(&m->view, r->e.mouse.where) || mouse_in_owner(m, &r->e);
    if (r->e.what == TV_EV_MOUSE_DOWN) {
        if (!in) {
            r->action = DO_RETURN;
            return;
        }
        track_mouse(r);
        r->auto_select |= is_bar(m);
    } else if (r->e.what == TV_EV_MOUSE_UP) {
        track_mouse(r);
        if (mouse_in_owner(m, &r->e)) {
            m->current = m->menu->deflt;
        } else if (m->current && m->current->name) {
            r->action = DO_SELECT;
        } else if (r->mouse_active) {
            r->action = DO_RETURN;
        } else {
            m->current = m->menu->deflt ? m->menu->deflt : m->menu->items;
        }
    } else if (r->e.what == TV_EV_MOUSE_MOVE && r->e.mouse.buttons) {
        track_mouse(r);
        if (!in && mouse_in_menus(m, &r->e)) {
            r->action = DO_RETURN;
        }
    }
}

/**
 * A letter, or ALT with one, in a running menu: the item it marks here is
 * chosen; one of the bar's goes back to the bar; a hot key sends its
 * command.
 *
 * @param r  the running menu
 */
static void on_letter(run_t *r) {
    tv_menu_view_t *m      = r->m;
    tv_menu_view_t *target = m;
    int             key    = r->e.key.key_code;
    char            ch     = (char)r->e.key.char_code;
    if (KEY_IS_ALT(key)) {
        ch     = (char)(key - KEY_ALT_BASE);
        target = top_menu(m);
    }

    tv_menu_item_t *p = tv_menu_find_item(target->menu, ch);
    if (!p) {
        p = tv_menu_hot_key(top_menu(m)->menu, key);
        if (p && tv_command_enabled(p->command)) {
            r->result = p->command;
            r->action = DO_RETURN;
        }
    } else if (target == m) {
        r->auto_select |= is_bar(m);
        r->action  = DO_SELECT;
        m->current = p;
    } else if (m->parent_menu != target || m->parent_menu->current != p) {
        r->action = DO_RETURN;
    }
}

/**
 * A key in a running menu: the arrows move (LEFT and RIGHT in a box go
 * back to the bar, which moves on), HOME and END go to the ends, RETURN
 * chooses, ESC goes back; anything else is a letter.
 *
 * @param r  the running menu
 */
static void on_key(run_t *r) {
    tv_menu_view_t *m   = r->m;
    int             key = keys_without_shift(r->e.key.key_code);
    if (key == KEY_UP || key == KEY_DOWN) {
        if (!is_bar(m)) {
            track_key(m, key == KEY_DOWN);
        } else if (key == KEY_DOWN) {
            r->auto_select = true;
        }
    } else if (key == KEY_LEFT || key == KEY_RIGHT) {
        if (!m->parent_menu) {
            track_key(m, key == KEY_RIGHT);
        } else {
            r->action = DO_RETURN;
        }
    } else if ((key == KEY_HOME || key == KEY_END) && !is_bar(m)) {
        m->current = m->menu->items;
        if (key == KEY_END) {
            track_key(m, false);
        }
    } else if (key == KEY_RETURN) {
        r->auto_select |= is_bar(m);
        r->action = DO_SELECT;
    } else if (key == KEY_CLEAR) {
        r->action = DO_RETURN;
        if (!m->parent_menu || !is_bar(m->parent_menu)) {
            tv_clear_event(&m->view, &r->e);
        }
    } else {
        on_letter(r);
    }
}

/**
 * Opens the current item's submenu in a menu box below it (from the bar)
 * or beside it, and runs it.
 *
 * @param r  the running menu
 */
static void open_sub_menu(run_t *r) {
    tv_menu_view_t *m = r->m;
    if (r->e.what & (TV_EV_MOUSE_DOWN | TV_EV_MOUSE_MOVE)) {
        tv_put_event(&m->view, &r->e);
    }
    tv_rect_t rect = tv_menu_item_rect(m, m->current);
    tv_rect_t box =
        tv_rect(rect.a.x + m->view.origin.x - (is_bar(m) ? 1 : 0), rect.b.y + m->view.origin.y,
                m->view.owner->view.size.x, m->view.owner->view.size.y);
    tv_menu_view_t *sub = tv_menu_box_new(&box, m->current->sub_menu, m);
    if (sub) {
        r->result = tv_exec_view(m->view.owner, &sub->view);
        tv_destroy(&sub->view);
    }
}

/**
 * Handles one event of a running menu.
 *
 * @param r  the running menu
 */
static void run_event(run_t *r) {
    tv_menu_view_t *m = r->m;
    if (r->e.what & TV_EV_MOUSE) {
        on_mouse(r);
    } else if (r->e.what == TV_EV_KEYDOWN) {
        on_key(r);
    } else if (r->e.what == TV_EV_COMMAND) {
        if (r->e.message.command == TV_CM_MENU) {
            r->auto_select = false;
            r->action      = m->parent_menu ? DO_RETURN : r->action;
        } else {
            r->action = DO_RETURN;
        }
    }
}

/**
 * Runs a menu until an item is chosen or it is left (TMenuView::execute).
 *
 * @param v  the menu
 * @return   the command chosen, or 0
 */
uint16_t tv_menu_view_execute(tv_view_t *v) {
    run_t r      = { .m = (tv_menu_view_t *)v };
    r.m->current = r.m->menu->deflt;
    do {
        r.action = DO_NOTHING;
        tv_get_event(v, &r.e);
        run_event(&r);
        tv_draw_view(v);

        /* A submenu opens; a command is chosen. */
        bool choose = r.action == DO_SELECT || (r.action == DO_NOTHING && r.auto_select);
        if (choose && r.m->current && r.m->current->name) {
            if (r.m->current->sub_menu) {
                open_sub_menu(&r);
            } else if (r.action == DO_SELECT) {
                r.result = r.m->current->command;
            }
        }
        if (r.result != 0 && tv_command_enabled(r.result)) {
            r.action = DO_RETURN;
            tv_clear_event(v, &r.e);
        } else {
            r.result = 0;
        }
    } while (r.action != DO_RETURN);

    /* What made a box go back may be for the menu it came from. */
    if (r.e.what != TV_EV_NOTHING && (r.m->parent_menu || r.e.what == TV_EV_COMMAND)) {
        tv_put_event(v, &r.e);
    }
    if (r.m->current) {
        r.m->menu->deflt = r.m->current;
        r.m->current     = NULL;
    }
    return r.result;
}

/**
 * Runs a menu with the event that opened it, and sends the command chosen
 * (do_a_select).
 *
 * @param m  the menu
 * @param e  the event
 */
static void select_from(tv_menu_view_t *m, tv_event_t *e) {
    tv_put_event(&m->view, e);
    uint16_t command = tv_exec_view(m->view.owner, &m->view);
    tv_clear_event(&m->view, e);
    if (command != 0 && tv_command_enabled(command)) {
        tv_event_t c      = { .what = TV_EV_COMMAND };
        c.message.command = command;
        tv_put_event(&m->view, &c);
    }
}

/**
 * TMenuView::handleEvent: a click or ALT with an item's letter opens the
 * menu, TV_CM_MENU (F10) too; an item's hot key sends its command; the
 * items follow their commands being enabled.
 *
 * @param v  the menu
 * @param e  the event
 */
void tv_menu_view_handle_event(tv_view_t *v, tv_event_t *e) {
    tv_menu_view_t *m = (tv_menu_view_t *)v;
    if (!m->menu) {
        return;
    }
    if (e->what == TV_EV_MOUSE_DOWN
        || (e->what == TV_EV_COMMAND && e->message.command == TV_CM_MENU)) {
        select_from(m, e);
    } else if (e->what == TV_EV_KEYDOWN) {
        int key = e->key.key_code;
        if (KEY_IS_ALT(key) && tv_menu_find_item(m->menu, (char)(key - KEY_ALT_BASE))) {
            select_from(m, e);
            return;
        }
        const tv_menu_item_t *p = tv_menu_hot_key(m->menu, key);
        if (p && tv_command_enabled(p->command)) {
            tv_event_t c      = { .what = TV_EV_COMMAND };
            c.message.command = p->command;
            tv_put_event(v, &c);
            tv_clear_event(v, e);
        }
    } else if (e->what == TV_EV_BROADCAST && e->message.command == TV_CM_COMMAND_SET_CHANGED) {
        if (tv_menu_update(m->menu)) {
            tv_draw_view(v);
        }
    }
}
