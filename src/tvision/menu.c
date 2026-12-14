/*
 * Menus as data (TMenuItem, TMenu, TSubMenu): items in a list, each a
 * command, a submenu or a separator line, built front to back as Turbo
 * Vision's operator+ chains build them:
 *
 *     tv_menu_new(
 *         tv_sub_menu("~F~ile",
 *             tv_menu_item("~O~pen...", CM_OPEN, KEY_F3, "F3",
 *             tv_menu_line(
 *             tv_menu_item("E~x~it", TV_CM_QUIT, KEY_ALT('X'), "Alt+X", NULL))),
 *         NULL));
 *
 * Names and parameters are not copied: they are string constants.
 */
#include "tvision/tvision.h"

/**
 * Makes a menu item with a command (TMenuItem).
 *
 * @param name      its text, with ~ around its letter
 * @param command   the command it sends
 * @param key_code  a key that sends the command from anywhere, or 0
 * @param param     the key's name shown at the right, or NULL
 * @param next      the items after it, or NULL
 * @return          the item, or NULL without memory
 */
tv_menu_item_t *tv_menu_item(const char *name, uint16_t command, int key_code, const char *param,
                             tv_menu_item_t *next) {
    tv_menu_item_t *item = tv_alloc_zero(sizeof *item);
    if (item) {
        item->name     = name;
        item->command  = command;
        item->key_code = key_code;
        item->param    = param;
        item->next     = next;
        item->disabled = !tv_command_enabled(command);
    }
    return item;
}

/**
 * Makes a separator line in a menu box.
 *
 * @param next  the items after it, or NULL
 * @return      the item, or NULL without memory
 */
tv_menu_item_t *tv_menu_line(tv_menu_item_t *next) {
    tv_menu_item_t *item = tv_alloc_zero(sizeof *item);
    if (item) {
        item->next = next;
    }
    return item;
}

/**
 * Makes a menu of items (TMenu); the first is chosen first.
 *
 * @param items  the items
 * @return       the menu, or NULL without memory
 */
tv_menu_t *tv_menu_new(tv_menu_item_t *items) {
    tv_menu_t *menu = tv_alloc_zero(sizeof *menu);
    if (menu) {
        menu->items = items;
        menu->deflt = items;
    }
    return menu;
}

/**
 * Makes an item that opens a submenu (TSubMenu).
 *
 * @param name   its text, with ~ around its letter
 * @param items  the submenu's items
 * @param next   the items after it, or NULL
 * @return       the item, or NULL without memory
 */
tv_menu_item_t *tv_sub_menu(const char *name, tv_menu_item_t *items, tv_menu_item_t *next) {
    tv_menu_item_t *item = tv_alloc_zero(sizeof *item);
    if (item) {
        item->name     = name;
        item->sub_menu = tv_menu_new(items);
        item->next     = next;
    }
    return item;
}

/**
 * Frees a menu, its items and their submenus.
 *
 * @param menu  the menu; NULL does nothing
 */
void tv_menu_free(tv_menu_t *menu) {
    if (!menu) {
        return;
    }
    tv_menu_item_t *item = menu->items;
    while (item) {
        tv_menu_item_t *next = item->next;
        tv_menu_free(item->sub_menu);
        tv_free(item);
        item = next;
    }
    tv_free(menu);
}

/**
 * The item a letter chooses: the first enabled one with it between tildes
 * (TMenuView::findItem).
 *
 * @param menu  the menu
 * @param ch    the letter, either case; 0 finds nothing
 * @return      the item, or NULL
 */
tv_menu_item_t *tv_menu_find_item(const tv_menu_t *menu, char ch) {
    char upper = ch >= 'a' && ch <= 'z' ? (char)(ch - 'a' + 'A') : ch;
    for (tv_menu_item_t *p = menu->items; p && upper; p = p->next) {
        if (p->name && !p->disabled && tv_hot_key(p->name) == upper) {
            return p;
        }
    }
    return NULL;
}

/**
 * The item a key sends the command of, in a menu or its submenus
 * (TMenuView::hotKey).
 *
 * @param menu      the menu
 * @param key_code  the key
 * @return          the item, or NULL
 */
tv_menu_item_t *tv_menu_hot_key(const tv_menu_t *menu, int key_code) {
    for (tv_menu_item_t *p = menu->items; p; p = p->next) {
        if (!p->name) {
            continue;
        }
        if (p->sub_menu) {
            tv_menu_item_t *found = tv_menu_hot_key(p->sub_menu, key_code);
            if (found) {
                return found;
            }
        } else if (!p->disabled && p->key_code && p->key_code == key_code) {
            return p;
        }
    }
    return NULL;
}

/**
 * Marks the items whose commands are disabled (TMenuView::updateMenu).
 *
 * @param menu  the menu, with its submenus
 * @return      true if an item changed
 */
bool tv_menu_update(tv_menu_t *menu) {
    bool changed = false;
    for (tv_menu_item_t *p = menu->items; p; p = p->next) {
        if (p->sub_menu) {
            changed |= tv_menu_update(p->sub_menu);
        } else if (p->name && p->disabled == tv_command_enabled(p->command)) {
            p->disabled = !p->disabled;
            changed     = true;
        }
    }
    return changed;
}
