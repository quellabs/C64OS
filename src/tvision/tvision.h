/*
 * Turbo Vision for SIXTYFOUR OS: a library for text-mode programs with
 * windows, dialogs, menus and controls, in the design of Borland's Turbo
 * Vision 2.0, written anew in C. tv_core.h has the views, groups and
 * events; this header adds the program, its desktop and the platform.
 *
 * A program:
 *
 *     static tv_program_t app;
 *     if (tv_program_init(&app, tv_sixtyfour())) {
 *         ... insert views into tv_desk_top ...
 *         tv_program_run(&app);
 *     }
 *     tv_program_done(&app);
 */
#ifndef SIXTYFOUR_TVISION_H
#define SIXTYFOUR_TVISION_H

#include "tvision/tv_core.h"

/* TBackground: the desktop's pattern. */
typedef struct {
    tv_view_t view;
    uint8_t   pattern;
} tv_background_t;

/* TDeskTop: where the windows are. */
typedef struct {
    tv_group_t group;
    tv_view_t *background;
} tv_desk_top_t;

/* TProgram (and TApplication): the root of all views. */
typedef struct {
    tv_group_t group;
} tv_program_t;

extern tv_program_t  *tv_application;
extern tv_desk_top_t *tv_desk_top;
extern tv_view_t     *tv_menu_bar;
extern tv_view_t     *tv_status_line;

/* desktop.c */
extern const tv_vtable_t tv_background_vtable;
extern const tv_vtable_t tv_desk_top_vtable;
tv_view_t               *tv_background_new(const tv_rect_t *bounds, uint8_t pattern);
tv_desk_top_t           *tv_desk_top_new(const tv_rect_t *bounds);

/* program.c and input.c */
extern const tv_vtable_t tv_program_vtable;
bool                     tv_program_init(tv_program_t *p, const tv_platform_t *platform);
void                     tv_program_run(tv_program_t *p);
void                     tv_program_done(tv_program_t *p);
void                     tv_program_redraw(void);
void                     tv_program_get_event(tv_event_t *e);
void                     tv_program_put_event(const tv_event_t *e);

/* TWindow's flags (what the user can do with it), palettes and numbers. */
#define TV_WF_MOVE        0x01
#define TV_WF_GROW        0x02
#define TV_WF_CLOSE       0x04
#define TV_WF_ZOOM        0x08
#define TV_WP_BLUE_WINDOW 0
#define TV_WP_CYAN_WINDOW 1
#define TV_WP_GRAY_WINDOW 2
#define TV_WN_NO_NUMBER   0

/* TWindow. */
typedef struct {
    tv_group_t group;
    uint8_t    flags;
    tv_rect_t  zoom_rect; /* where it was before it was zoomed */
    int        number;
    int        palette;
    tv_view_t *frame;
    char      *title;
} tv_window_t;

/* TDialog. */
typedef struct {
    tv_window_t window;
} tv_dialog_t;

/* TStaticText. */
typedef struct {
    tv_view_t view;
    char     *text;
} tv_static_text_t;

/* TButton's flags. */
#define TV_BF_NORMAL     0x00
#define TV_BF_DEFAULT    0x01 /* RETURN presses it, unless another button is focused */
#define TV_BF_LEFT_JUST  0x02
#define TV_BF_BROADCAST  0x04 /* its command goes to its owner as a broadcast */
#define TV_BF_GRAB_FOCUS 0x08 /* a click selects it */

/* TButton. */
typedef struct {
    tv_view_t view;
    char     *title;
    uint16_t  command;
    uint8_t   flags;
    bool      am_default;
    bool      down; /* shown pressed, while the mouse holds it */
} tv_button_t;

/* messageBox's options: the title, and the buttons. */
#define TV_MF_WARNING       0x0000
#define TV_MF_ERROR         0x0001
#define TV_MF_INFORMATION   0x0002
#define TV_MF_CONFIRMATION  0x0003
#define TV_MF_YES_BUTTON    0x0100
#define TV_MF_NO_BUTTON     0x0200
#define TV_MF_OK_BUTTON     0x0400
#define TV_MF_CANCEL_BUTTON 0x0800
#define TV_MF_YES_NO_CANCEL (TV_MF_YES_BUTTON | TV_MF_NO_BUTTON | TV_MF_CANCEL_BUTTON)
#define TV_MF_OK_CANCEL     (TV_MF_OK_BUTTON | TV_MF_CANCEL_BUTTON)

/* TMenuItem: a command, a submenu, or (name NULL) a line. */
typedef struct tv_menu_item {
    struct tv_menu_item *next;
    const char          *name; /* with ~ around the letter that chooses it */
    uint16_t             command;
    int                  key_code; /* a key that sends the command anywhere, or 0 */
    const char          *param;    /* that key's name, shown at the right */
    struct tv_menu      *sub_menu;
    bool                 disabled;
} tv_menu_item_t;

/* TMenu. */
typedef struct tv_menu {
    tv_menu_item_t *items;
    tv_menu_item_t *deflt; /* the item current when it opens */
} tv_menu_t;

/* TMenuView: TMenuBar and TMenuBox. */
typedef struct tv_menu_view {
    tv_view_t            view;
    tv_menu_t           *menu;
    struct tv_menu_view *parent_menu;
    tv_menu_item_t      *current;
} tv_menu_view_t;

/* TStatusItem and TStatusDef. */
typedef struct tv_status_item {
    struct tv_status_item *next;
    const char            *text; /* with ~ around the key's name; NULL: not shown */
    int                    key_code;
    uint16_t               command;
} tv_status_item_t;

typedef struct tv_status_def {
    struct tv_status_def *next;
    uint16_t              min, max; /* the help contexts it is for */
    tv_status_item_t     *items;
} tv_status_def_t;

/* TStatusLine. hint is TStatusLine::hint: the text after the items for a
 * help context; NULL for none. */
typedef struct tv_status_line {
    tv_view_t         view;
    tv_status_def_t  *defs;
    tv_status_item_t *items;   /* the definition's for the context now */
    tv_status_item_t *pressed; /* shown pressed while the mouse holds it */
    uint16_t          help_ctx;
    const char       *(*hint)(struct tv_status_line *s, uint16_t help_ctx);
} tv_status_line_t;

/* menu.c */
tv_menu_item_t *tv_menu_item(const char *name, uint16_t command, int key_code, const char *param,
                             tv_menu_item_t *next);
tv_menu_item_t *tv_menu_line(tv_menu_item_t *next);
tv_menu_item_t *tv_sub_menu(const char *name, tv_menu_item_t *items, tv_menu_item_t *next);
tv_menu_t      *tv_menu_new(tv_menu_item_t *items);
void            tv_menu_free(tv_menu_t *menu);
tv_menu_item_t *tv_menu_find_item(const tv_menu_t *menu, char ch);
tv_menu_item_t *tv_menu_hot_key(const tv_menu_t *menu, int key_code);
bool            tv_menu_update(tv_menu_t *menu);

/* menuview.c and menubar.c */
extern const tv_vtable_t tv_menu_view_vtable;
extern const tv_vtable_t tv_menu_bar_vtable;
extern const tv_vtable_t tv_menu_box_vtable;
tv_rect_t                tv_menu_item_rect(const tv_menu_view_t *m, const tv_menu_item_t *item);
uint16_t                 tv_menu_view_execute(tv_view_t *v);
void                     tv_menu_view_handle_event(tv_view_t *v, tv_event_t *e);
tv_menu_view_t          *tv_menu_bar_new(const tv_rect_t *bounds, tv_menu_t *menu);
tv_menu_view_t *tv_menu_box_new(const tv_rect_t *bounds, tv_menu_t *menu, tv_menu_view_t *parent);

/* statusln.c */
extern const tv_vtable_t tv_status_line_vtable;
tv_status_item_t        *tv_status_item(const char *text, int key_code, uint16_t command,
                                        tv_status_item_t *next);
tv_status_def_t         *tv_status_def(uint16_t min, uint16_t max, tv_status_item_t *items,
                                       tv_status_def_t *next);
tv_status_line_t        *tv_status_line_new(const tv_rect_t *bounds, tv_status_def_t *defs);
void                     tv_status_line_update(tv_status_line_t *s);

/* program.c: the bars of a program. */
bool tv_program_init_menu_bar(tv_program_t *p, tv_menu_t *menu);
bool tv_program_init_status_line(tv_program_t *p, tv_status_def_t *defs);

/* frame.c */
extern const tv_vtable_t tv_frame_vtable;
tv_view_t               *tv_frame_new(const tv_rect_t *bounds);

/* window.c */
extern const tv_vtable_t tv_window_vtable;
void         tv_window_init(tv_window_t *w, const tv_rect_t *bounds, const char *title, int number);
tv_window_t *tv_window_new(const tv_rect_t *bounds, const char *title, int number);
void         tv_window_close(tv_window_t *w);
void         tv_window_zoom(tv_window_t *w);
void         tv_window_set_title(tv_window_t *w, const char *title);
tv_rect_t    tv_window_interior(const tv_window_t *w);
void         tv_window_handle_event(tv_view_t *v, tv_event_t *e);
void         tv_window_set_state(tv_view_t *v, uint16_t state, bool enable);
void         tv_window_shutdown(tv_view_t *v);

/* dialog.c */
extern const tv_vtable_t tv_dialog_vtable;
void                     tv_dialog_init(tv_dialog_t *d, const tv_rect_t *bounds, const char *title);
tv_dialog_t             *tv_dialog_new(const tv_rect_t *bounds, const char *title);
uint16_t                 tv_execute_dialog(tv_dialog_t *d, void *data);

/* stattext.c */
extern const tv_vtable_t tv_static_text_vtable;
tv_view_t               *tv_static_text_new(const tv_rect_t *bounds, const char *text);

/* button.c */
extern const tv_vtable_t tv_button_vtable;
tv_view_t               *tv_button_new(const tv_rect_t *bounds, const char *title, uint16_t command,
                                       uint8_t flags);
void                     tv_button_press(tv_button_t *b);

/* msgbox.c */
uint16_t tv_message_box(const char *text, uint16_t options);

/* sixtyfour.c: the platform for SIXTYFOUR OS programs. */
const tv_platform_t *tv_sixtyfour(void);

#endif
