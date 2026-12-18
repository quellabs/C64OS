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

/* TScrollBar. chars: arrow back, arrow forward, page area, indicator,
 * page area of an empty range. */
typedef struct tv_scroll_bar {
    tv_view_t   view;
    int         value, min, max;
    int         pg_step, ar_step;
    const char *chars;
} tv_scroll_bar_t;

/* Options of tv_window_standard_scroll_bar (sbVertical and the like). */
#define TV_SB_HORIZONTAL      0x0000
#define TV_SB_VERTICAL        0x0001
#define TV_SB_HANDLE_KEYBOARD 0x0002

/* TInputLine: positions are bytes in data; the selection is from
 * sel_start up to sel_end; anchor is where SHIFT selecting began. */
typedef struct {
    tv_view_t view;
    char     *data;
    int       max_len;
    int       cur_pos, first_pos;
    int       sel_start, sel_end, anchor;
} tv_input_line_t;

/* TCluster: TCheckBoxes and TRadioButtons. */
typedef struct {
    tv_view_t    view;
    const char **items;
    int          count;
    uint16_t     value; /* a bit per check box; the radio button on */
    int          sel;   /* the item with the cursor */
} tv_cluster_t;

/* TLabel. */
typedef struct {
    tv_view_t  view;
    char      *text;
    tv_view_t *link;
    bool       light;
} tv_label_t;

/* TListViewer. get_text gives an item's text (TListViewer::getText);
 * is_selected, when set, marks items as selected besides the focus. */
struct tv_list_viewer;
typedef const char *tv_list_text_fn_t(struct tv_list_viewer *l, int item);
typedef bool        tv_list_test_fn_t(struct tv_list_viewer *l, int item);

typedef struct tv_list_viewer {
    tv_view_t          view;
    tv_scroll_bar_t   *h_bar, *v_bar;
    int                num_cols;
    int                top_item, focused, range;
    tv_list_text_fn_t *get_text;
    tv_list_test_fn_t *is_selected;
} tv_list_viewer_t;

/* TListBox and its data (TListBoxRec). */
typedef struct {
    tv_list_viewer_t   list;
    const char *const *items;
} tv_list_box_t;

typedef struct {
    const char *const *items;
    int                count;
    int                selection;
} tv_list_box_rec_t;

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
 * help context; NULL for none. A hint that changes (where the cursor is)
 * is drawn again when the program is idle. */
typedef struct tv_status_line {
    tv_view_t         view;
    tv_status_def_t  *defs;
    tv_status_item_t *items;   /* the definition's for the context now */
    tv_status_item_t *pressed; /* shown pressed while the mouse holds it */
    uint16_t          help_ctx;
    const char       *(*hint)(struct tv_status_line *s, uint16_t help_ctx);
    char              shown_hint[TV_MAX_VIEW_WIDTH + 1]; /* the hint last drawn */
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

/* scrollbar.c */
extern const tv_vtable_t tv_scroll_bar_vtable;
tv_scroll_bar_t         *tv_scroll_bar_new(const tv_rect_t *bounds);
void tv_scroll_bar_set_params(tv_scroll_bar_t *s, int value, int min, int max, int pg_step,
                              int ar_step);
void tv_scroll_bar_set_value(tv_scroll_bar_t *s, int value);
tv_scroll_bar_t *tv_window_standard_scroll_bar(tv_window_t *w, uint16_t options);

/* inputln.c */
extern const tv_vtable_t tv_input_line_vtable;
tv_input_line_t         *tv_input_line_new(const tv_rect_t *bounds, int max_len);
void                     tv_input_line_select_all(tv_input_line_t *in, bool enable);
void                     tv_input_line_set_text(tv_input_line_t *in, const char *text);

/* cluster.c */
extern const tv_vtable_t tv_cluster_vtable;
extern const tv_vtable_t tv_check_boxes_vtable;
extern const tv_vtable_t tv_radio_buttons_vtable;
tv_view_t *tv_check_boxes_new(const tv_rect_t *bounds, const char *const *items, int count);
tv_view_t *tv_radio_buttons_new(const tv_rect_t *bounds, const char *const *items, int count);

/* label.c */
extern const tv_vtable_t tv_label_vtable;
tv_view_t               *tv_label_new(const tv_rect_t *bounds, const char *text, tv_view_t *link);

/* listview.c */
extern const tv_vtable_t tv_list_viewer_vtable;
extern const tv_vtable_t tv_list_box_vtable;
void           tv_list_viewer_init(tv_list_viewer_t *l, const tv_rect_t *bounds, int num_cols,
                                   tv_scroll_bar_t *h_bar, tv_scroll_bar_t *v_bar);
void           tv_list_viewer_handle_event(tv_view_t *v, tv_event_t *e);
void           tv_list_viewer_focus_item(tv_list_viewer_t *l, int item);
void           tv_list_viewer_set_range(tv_list_viewer_t *l, int range);
tv_list_box_t *tv_list_box_new(const tv_rect_t *bounds, int num_cols, tv_scroll_bar_t *v_bar);
void           tv_list_box_new_list(tv_list_box_t *lb, const char *const *items, int count);

/* TEditor's text: a gap buffer, data[0 .. gap_start) then
 * data[gap_end .. capacity). TV_NO_POS: no such position. */
typedef struct {
    char  *data;
    size_t capacity, gap_start, gap_end;
} tv_edit_buffer_t;

#define TV_NO_POS ((size_t)-1)

/* The editor's commands besides TV_CM_CUT, _COPY, _PASTE, _UNDO and
 * _CLEAR (Turbo Vision's numbers; Select all is SIXTYFOUR's). */
enum {
    TV_CM_FIND         = 82,
    TV_CM_REPLACE      = 83,
    TV_CM_SEARCH_AGAIN = 84,
    TV_CM_SELECT_ALL   = 85,
};

/* The last group of changes, to undo: at pos, ins bytes were inserted
 * after the del_len bytes at del were deleted. */
typedef struct {
    bool   valid;
    size_t pos, ins;
    char  *del;
    size_t del_len, del_room;
} tv_undo_t;

/* TEditor. top is the first line shown (its start), left the first
 * column; col is the column the cursor keeps going up and down. */
typedef struct {
    tv_view_t        view;
    tv_scroll_bar_t *h_bar, *v_bar;
    tv_edit_buffer_t buf;
    size_t           cur_ptr, sel_start, sel_end;
    size_t           top, left, col;
    size_t           tab_width;
    bool             overwrite, auto_indent, modified;
    tv_undo_t        undo;
} tv_editor_t;

/* edbuf.c */
bool   tv_buf_init(tv_edit_buffer_t *b);
void   tv_buf_clear(tv_edit_buffer_t *b);
size_t tv_buf_length(const tv_edit_buffer_t *b);
char   tv_buf_at(const tv_edit_buffer_t *b, size_t pos);
bool   tv_buf_insert(tv_edit_buffer_t *b, size_t pos, const char *s, size_t n);
void   tv_buf_delete(tv_edit_buffer_t *b, size_t pos, size_t n);
void   tv_buf_copy(const tv_edit_buffer_t *b, size_t pos, size_t n, char *out);
char  *tv_buf_fill_begin(tv_edit_buffer_t *b, size_t size);
void   tv_buf_fill_end(tv_edit_buffer_t *b, size_t size);
void   tv_buf_halves(const tv_edit_buffer_t *b, const char **first, size_t *first_len,
                     const char **second, size_t *second_len);

/* edline.c */
size_t tv_line_start(const tv_edit_buffer_t *b, size_t pos);
size_t tv_line_end(const tv_edit_buffer_t *b, size_t pos);
size_t tv_next_line(const tv_edit_buffer_t *b, size_t pos);
size_t tv_prev_line(const tv_edit_buffer_t *b, size_t pos);
size_t tv_line_move(const tv_edit_buffer_t *b, size_t line, long count);
size_t tv_next_column(size_t col, char c, size_t tab);
size_t tv_column(const tv_edit_buffer_t *b, size_t pos, size_t tab);
size_t tv_at_column(const tv_edit_buffer_t *b, size_t line, size_t col, size_t tab);
size_t tv_lines_between(const tv_edit_buffer_t *b, size_t from, size_t to);
size_t tv_line_indent(const tv_edit_buffer_t *b, size_t line);

/* editor.c, edkeys.c, edclip.c, edfind.c */
extern const tv_vtable_t tv_editor_vtable;
tv_editor_t *tv_editor_new(const tv_rect_t *bounds, tv_scroll_bar_t *h_bar, tv_scroll_bar_t *v_bar);
void         tv_editor_handle_event(tv_view_t *v, tv_event_t *e);
void         tv_editor_update(tv_editor_t *e);
void         tv_editor_bar_moved(tv_editor_t *e, const tv_scroll_bar_t *bar);
void         tv_editor_set_select(tv_editor_t *e, size_t start, size_t end, bool cursor_start);
bool         tv_editor_has_selection(const tv_editor_t *e);
bool         tv_editor_active(const tv_view_t *v);
size_t       tv_editor_line(const tv_editor_t *e);
size_t       tv_editor_column(const tv_editor_t *e);
bool         tv_editor_insert_at(tv_editor_t *e, size_t pos, const char *s, size_t n);
void         tv_editor_delete(tv_editor_t *e, size_t pos, size_t n);
void         tv_editor_delete_selection(tv_editor_t *e);
bool         tv_editor_insert_text(tv_editor_t *e, const char *s, size_t n);
void         tv_editor_undo(tv_editor_t *e);
void         tv_editor_clear(tv_editor_t *e);
void         tv_editor_set_overwrite(tv_editor_t *e, bool on);
bool         tv_editor_command(tv_editor_t *e, uint16_t command);
void         tv_editor_update_commands(const tv_editor_t *e, bool focused);
bool         tv_editor_search_command(tv_editor_t *e, uint16_t command);
bool         tv_is_word_char(char c);

/* filedlg.c: the file dialog, and where it gets its files. Drives are
 * device numbers, paths go from the root ("/GAMES/BRICKS.BAS"), errors
 * are negative numbers whose words error_text gives. read_dir calls add
 * for each entry of a directory; kind is 1 for a directory, 0 for a
 * file, negative if there is nothing. */
#define TV_PATH_SIZE 256

typedef void tv_dir_add_fn_t(void *ctx, const char *name, uint64_t size, bool directory);

typedef struct {
    int         (*drives)(int *devices, int max);
    int         (*current_dir)(int drive, char *path, size_t size);
    int         (*read_dir)(int drive, const char *dir, tv_dir_add_fn_t *add, void *ctx);
    int         (*kind)(int drive, const char *path);
    const char *(*error_text)(int code);
} tv_file_system_t;

bool tv_file_dialog(const tv_file_system_t *fs, const char *title, const char *button, int *drive,
                    char *path);

/* sixtyfs.c: SIXTYFOUR OS's drives. */
const tv_file_system_t *tv_sixtyfour_files(void);
const char             *tv_sixtyfour_error_text(int code);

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
