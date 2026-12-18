/*
 * Turbo Vision for SIXTYFOUR OS, the core: geometry, events, colours,
 * views, groups and the program. The design is Turbo Vision 2.0's (TView,
 * TGroup, TProgram, events and commands, palettes), written anew in C;
 * the names follow Borland's guides, so TView::handleEvent is
 * tv_view_handle_event and evKeyDown is TV_EV_KEYDOWN.
 *
 * A view is a struct whose first member is its base type's struct, and
 * whose vt points at a table of its virtual functions; a table's NULL
 * entries are taken from its base table (tv_vtable_t.base). tv_draw,
 * tv_handle_event and the like call through the table; tv_view_draw and
 * the like are TView's own versions, which an override calls for the
 * base's behaviour.
 *
 * Drawing: a view's draw writes its cells (tv_write_line and the like),
 * which are clipped to the view and its owners. tv_draw_view does not
 * draw at once: it marks the view's part of the screen (tv_mark_view),
 * and before the program waits for the next event it draws the views over
 * each part marked, back to front, into the screen buffer and shows those
 * parts (tv_program_redraw). So a view never draws over the views in front
 * of it, and a view hidden behind one that covers all of a part is not
 * drawn there: a view's draw writes every cell of the view. A view over
 * two parts is drawn once for each, cut to it.
 *
 * Colours are pairs of RGB colours. A view's palette maps its colour
 * numbers onto its owner's, as in Turbo Vision, up to the program's, which
 * is the theme. The style (tv_set_style) picks the theme and the
 * characters views are drawn with: Turbo Vision's classic look, or Amiga
 * Workbench 1.3's.
 */
#ifndef SIXTYFOUR_TV_CORE_H
#define SIXTYFOUR_TV_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "shared/keys.h"

/* View state flags (TView::state). */
#define TV_SF_VISIBLE    0x0001
#define TV_SF_CURSOR_VIS 0x0002
#define TV_SF_CURSOR_INS 0x0004
#define TV_SF_SHADOW     0x0008
#define TV_SF_ACTIVE     0x0010
#define TV_SF_SELECTED   0x0020
#define TV_SF_FOCUSED    0x0040
#define TV_SF_DRAGGING   0x0080
#define TV_SF_DISABLED   0x0100
#define TV_SF_MODAL      0x0200
#define TV_SF_DEFAULT    0x0400
#define TV_SF_EXPOSED    0x0800

/* View option flags (TView::options). */
#define TV_OF_SELECTABLE   0x0001
#define TV_OF_TOP_SELECT   0x0002
#define TV_OF_FIRST_CLICK  0x0004
#define TV_OF_FRAMED       0x0008
#define TV_OF_PRE_PROCESS  0x0010
#define TV_OF_POST_PROCESS 0x0020
#define TV_OF_BUFFERED     0x0040
#define TV_OF_TILEABLE     0x0080
#define TV_OF_CENTER_X     0x0100
#define TV_OF_CENTER_Y     0x0200
#define TV_OF_CENTERED     0x0300
#define TV_OF_VALIDATE     0x0400

/* How a view follows its owner's size (TView::growMode). */
#define TV_GF_GROW_LO_X 0x01
#define TV_GF_GROW_LO_Y 0x02
#define TV_GF_GROW_HI_X 0x04
#define TV_GF_GROW_HI_Y 0x08
#define TV_GF_GROW_ALL  0x0F
#define TV_GF_GROW_REL  0x10

/* How a view may be dragged (TView::dragMode). */
#define TV_DM_DRAG_MOVE  0x01
#define TV_DM_DRAG_GROW  0x02
#define TV_DM_LIMIT_LO_X 0x10
#define TV_DM_LIMIT_LO_Y 0x20
#define TV_DM_LIMIT_HI_X 0x40
#define TV_DM_LIMIT_HI_Y 0x80
#define TV_DM_LIMIT_ALL  0xF0

/* Event kinds (TEvent::what). */
#define TV_EV_NOTHING    0x0000
#define TV_EV_MOUSE_DOWN 0x0001
#define TV_EV_MOUSE_UP   0x0002
#define TV_EV_MOUSE_MOVE 0x0004
#define TV_EV_MOUSE_AUTO 0x0008
#define TV_EV_MOUSE      0x000F
#define TV_EV_KEYDOWN    0x0010
#define TV_EV_KEYBOARD   0x0010
#define TV_EV_COMMAND    0x0100
#define TV_EV_BROADCAST  0x0200
#define TV_EV_MESSAGE    0xFF00

/* Mouse buttons (TEvent::mouse.buttons). */
#define TV_MB_LEFT  0x01
#define TV_MB_RIGHT 0x02

/* Standard commands, Turbo Vision's numbers. Commands 0 to 255 can be
 * disabled (tv_disable_commands); a program's own start at 100. */
enum {
    TV_CM_VALID   = 0,
    TV_CM_QUIT    = 1,
    TV_CM_ERROR   = 2,
    TV_CM_MENU    = 3,
    TV_CM_CLOSE   = 4,
    TV_CM_ZOOM    = 5,
    TV_CM_RESIZE  = 6,
    TV_CM_NEXT    = 7,
    TV_CM_PREV    = 8,
    TV_CM_HELP    = 9,
    TV_CM_OK      = 10,
    TV_CM_CANCEL  = 11,
    TV_CM_YES     = 12,
    TV_CM_NO      = 13,
    TV_CM_DEFAULT = 14,
    TV_CM_CUT     = 20,
    TV_CM_COPY    = 21,
    TV_CM_PASTE   = 22,
    TV_CM_UNDO    = 23,
    TV_CM_CLEAR   = 24,
    TV_CM_TILE    = 25,
    TV_CM_CASCADE = 26,
    /* Broadcasts. */
    TV_CM_RECEIVED_FOCUS      = 50,
    TV_CM_RELEASED_FOCUS      = 51,
    TV_CM_COMMAND_SET_CHANGED = 52,
    TV_CM_SCROLL_BAR_CHANGED  = 53,
    TV_CM_SCROLL_BAR_CLICKED  = 54,
    TV_CM_SELECT_WINDOW_NUM   = 55,
    TV_CM_LIST_ITEM_SELECTED  = 56,
    TV_CM_RECORD_HISTORY      = 60,
    TV_CM_GRAB_DEFAULT        = 61,
    TV_CM_RELEASE_DEFAULT     = 62,
    TV_CM_FILE_FOCUSED        = 102,
    TV_CM_FILE_DOUBLE_CLICKED = 103,
    TV_CM_UPDATE_TITLE        = 104,
};

/* Help contexts (TView::helpCtx) the library itself uses. */
#define TV_HC_NO_CONTEXT 0
#define TV_HC_DRAGGING   1

/* Group phases (TGroup::phase) and selection modes. */
typedef enum {
    TV_PH_FOCUSED,
    TV_PH_PRE_PROCESS,
    TV_PH_POST_PROCESS
} tv_phase_t;

typedef enum {
    TV_SELECT_NORMAL,
    TV_SELECT_ENTER,
    TV_SELECT_LEAVE
} tv_select_mode_t;

/* The widest view a draw buffer holds. */
#define TV_MAX_VIEW_WIDTH 512

typedef struct {
    int x, y;
} tv_point_t;

/* A rectangle: a is its top-left corner, b the corner just past its
 * bottom-right one (TRect). */
typedef struct {
    tv_point_t a, b;
} tv_rect_t;

/* A colour pair: text and background, 0x00RRGGBB. */
typedef struct {
    uint32_t fg, bg;
} tv_color_t;

/* A look (tv_set_style): the theme's colours, and the characters and
 * shapes the views are drawn with. Window frames are Turbo Vision's in
 * every style. Scroll bars are 5 characters: arrow back, arrow forward,
 * page area, indicator, the area when there is nothing to scroll. */
typedef struct {
    const char *name;
    void        (*theme)(void);  /* fills the theme with its colours */
    uint8_t     desktop;         /* the desktop's pattern */
    const char *v_scroll;        /* a vertical scroll bar's characters */
    const char *h_scroll;        /* a horizontal one's */
    bool        box_frame_edge;  /* a menu box's frame on its edge, not a cell in */
    bool        rounded_buttons; /* buttons with round ends and no shadow */
    tv_point_t  shadow;          /* a shadow's width right of a view, height below */
    uint8_t     shadow_attr;     /* its colours, as a VGA attribute */
} tv_style_t;

/* One cell of the screen, laid out as text memory's (shared/screen.h). */
typedef struct {
    uint32_t ch;
    uint32_t fg, bg;
    uint32_t reserved;
} tv_cell_t;

/* A row of cells to write (TDrawBuffer). */
typedef struct {
    tv_cell_t cells[TV_MAX_VIEW_WIDTH];
} tv_draw_buffer_t;

/* A palette: entry n - 1 is the owner's colour number for colour n. */
typedef struct {
    const uint8_t *entries;
    size_t         length;
} tv_palette_t;

typedef struct {
    uint16_t what;

    union {
        struct {
            int     key_code;  /* a KEY_* code or character (shared/keys.h) */
            uint8_t char_code; /* the character typed, or 0 */
        } key;

        struct {
            tv_point_t where; /* on the screen */
            uint8_t    buttons;
            bool       double_click;
        } mouse;

        struct {
            uint16_t command;
            void    *info;
        } message;
    };
} tv_event_t;

typedef struct tv_view   tv_view_t;
typedef struct tv_group  tv_group_t;
typedef struct tv_vtable tv_vtable_t;

/* What tv_for_each calls for each view, and what tv_first_that asks. */
typedef void tv_view_fn_t(tv_view_t *v, void *arg);
typedef bool tv_view_test_t(tv_view_t *v, void *arg);

/* A view type's virtual functions. NULL means the base type's. */
struct tv_vtable {
    const tv_vtable_t *base;
    const char        *name;
    void               (*draw)(tv_view_t *v);
    void               (*handle_event)(tv_view_t *v, tv_event_t *e);
    tv_palette_t       (*get_palette)(const tv_view_t *v);
    void               (*set_state)(tv_view_t *v, uint16_t state, bool enable);
    void               (*change_bounds)(tv_view_t *v, const tv_rect_t *bounds);
    void               (*size_limits)(tv_view_t *v, tv_point_t *min, tv_point_t *max);
    bool               (*valid)(tv_view_t *v, uint16_t command);
    void               (*shutdown)(tv_view_t *v);
    size_t             (*data_size)(tv_view_t *v);
    void               (*get_data)(tv_view_t *v, void *rec);
    void               (*set_data)(tv_view_t *v, const void *rec);
    void               (*end_modal)(tv_view_t *v, uint16_t command);
    uint16_t           (*execute)(tv_view_t *v);
};

/* TView. */
struct tv_view {
    const tv_vtable_t *vt;
    tv_group_t        *owner;
    tv_view_t         *next;   /* the next view behind, in the owner's ring */
    tv_point_t         origin; /* in the owner */
    tv_point_t         size;
    tv_point_t         cursor; /* in the view */
    uint8_t            grow_mode;
    uint8_t            drag_mode;
    uint16_t           help_ctx;
    uint16_t           state;
    uint16_t           options;
    uint16_t           event_mask;
};

/* TGroup: views in a ring, last->next the first, the frontmost. */
struct tv_group {
    tv_view_t  view;
    tv_view_t *last;
    tv_view_t *current;
    tv_phase_t phase;
    uint16_t   end_state;
};

/* What a program gets from the system it runs on (sixtyfour.c, or a test's
 * fake). */
typedef struct {
    void    *(*grow)(size_t bytes);                             /* more memory, or NULL */
    int      (*get_key)(void);                                  /* a key, or KEY_NONE */
    bool     (*get_mouse)(tv_point_t *where, uint8_t *buttons); /* false: no mouse */
    uint64_t (*ticks)(void);                                    /* 60 a second */
    void     (*show)(const tv_cell_t *cells, int cols, int rows, tv_rect_t area, tv_point_t cursor,
                     bool cursor_on);        /* puts area's cells on the screen */
    void     (*wait)(void);                  /* nothing to do until the next event */
    void     (*begin)(int *cols, int *rows); /* takes the screen; tells its size */
    void     (*end)(void);                   /* puts the screen back as it was */
} tv_platform_t;

/* How many separate parts of the screen can wait to be drawn again. */
#define TV_DIRTY_PARTS 4

/* The screen the views are drawn into. Only what changed is drawn again:
 * dirty holds the parts of the screen views asked for, apart where that
 * is cheaper than together (tv_mark_dirty); paint_area is the part being
 * drawn, which views' writes are cut to; cursor_moved asks only for the
 * cursor to be put again. */
typedef struct {
    tv_cell_t *cells;
    int        cols, rows;
    tv_point_t cursor;
    bool       cursor_on;
    tv_rect_t  dirty[TV_DIRTY_PARTS];
    int        dirty_count;
    tv_rect_t  paint_area;
    bool       cursor_moved;
} tv_screen_t;

extern tv_screen_t          tv_screen;
extern const tv_platform_t *tv_platform;
extern tv_view_t           *tv_the_top_view; /* the modal view events go to */

/* memory.c */
void  tv_memory_init(void *(*grow)(size_t bytes));
void *tv_alloc(size_t bytes);
void *tv_alloc_zero(size_t bytes);
void  tv_free(void *p);
char *tv_strdup(const char *s);

/* geom.c */
tv_point_t tv_point(int x, int y);
tv_rect_t  tv_rect(int ax, int ay, int bx, int by);
void       tv_rect_move(tv_rect_t *r, int dx, int dy);
void       tv_rect_grow(tv_rect_t *r, int dx, int dy);
void       tv_rect_intersect(tv_rect_t *r, const tv_rect_t *other);
void       tv_rect_union(tv_rect_t *r, const tv_rect_t *other);
bool       tv_rect_contains(const tv_rect_t *r, tv_point_t p);
bool       tv_rect_empty(const tv_rect_t *r);
bool       tv_rect_equal(const tv_rect_t *a, const tv_rect_t *b);

/* drawbuf.c */
void   tv_move_char(tv_draw_buffer_t *b, int indent, char c, tv_color_t color, int count);
int    tv_move_str(tv_draw_buffer_t *b, int indent, const char *s, tv_color_t color);
int    tv_move_cstr(tv_draw_buffer_t *b, int indent, const char *s, tv_color_t normal,
                    tv_color_t highlight);
void   tv_move_buf(tv_draw_buffer_t *b, int indent, const tv_cell_t *src, int count);
void   tv_put_char(tv_draw_buffer_t *b, int indent, char c);
void   tv_put_color(tv_draw_buffer_t *b, int indent, tv_color_t color);
size_t tv_cstr_len(const char *s);
char   tv_hot_key(const char *s);

/* palette.c */
tv_color_t   tv_color_from_attr(uint8_t attr);
tv_color_t   tv_get_color(const tv_view_t *v, int index);
tv_palette_t tv_palette(const char *entries, size_t length);
tv_color_t   tv_theme_color(int index);
void         tv_theme_classic(void);
void         tv_theme_workbench(void);
tv_color_t   tv_shadow_color(void);

/* style.c */
extern const tv_style_t tv_style_classic;
extern const tv_style_t tv_style_workbench;
void                    tv_set_style(const tv_style_t *style);
const tv_style_t       *tv_style(void);

/* view.c */
extern const tv_vtable_t tv_view_vtable;
void                     tv_view_init(tv_view_t *v, const tv_rect_t *bounds);
tv_view_t               *tv_view_new(const tv_rect_t *bounds);
bool                     tv_is_a(const tv_view_t *v, const tv_vtable_t *type);
void                     tv_destroy(tv_view_t *v);
tv_rect_t                tv_get_bounds(const tv_view_t *v);
tv_rect_t                tv_get_extent(const tv_view_t *v);
tv_point_t               tv_make_global(const tv_view_t *v, tv_point_t p);
tv_point_t               tv_make_local(const tv_view_t *v, tv_point_t p);
bool                     tv_mouse_in_view(const tv_view_t *v, tv_point_t where);
bool                     tv_contains_mouse(const tv_view_t *v, const tv_event_t *e);
void                     tv_set_bounds(tv_view_t *v, const tv_rect_t *bounds);
void                     tv_locate(tv_view_t *v, tv_rect_t bounds);
void                     tv_grow_to(tv_view_t *v, int x, int y);
void                     tv_move_to(tv_view_t *v, int x, int y);
void                     tv_draw_view(const tv_view_t *v);
void                     tv_show(tv_view_t *v);
void                     tv_hide(tv_view_t *v);
bool                     tv_get_state(const tv_view_t *v, uint16_t state);
uint16_t                 tv_get_help_ctx(const tv_view_t *v);
void                     tv_select(tv_view_t *v);
bool                     tv_focus(tv_view_t *v);
void                     tv_make_first(tv_view_t *v);
void                     tv_put_in_front_of(tv_view_t *v, tv_view_t *target);
tv_view_t               *tv_prev(tv_view_t *v);
tv_view_t               *tv_next_view(tv_view_t *v);
tv_view_t               *tv_top_view(tv_view_t *v);
void                     tv_set_cursor(tv_view_t *v, int x, int y);
void                     tv_show_cursor(tv_view_t *v);
void                     tv_hide_cursor(tv_view_t *v);
void                     tv_normal_cursor(tv_view_t *v);
void                     tv_block_cursor(tv_view_t *v);
void                     tv_clear_event(tv_view_t *v, tv_event_t *e);
void                     tv_get_event(tv_view_t *v, tv_event_t *e);
void                     tv_put_event(tv_view_t *v, const tv_event_t *e);
bool                     tv_event_avail(tv_view_t *v);
bool                     tv_mouse_event(tv_view_t *v, tv_event_t *e, uint16_t mask);
void                     tv_key_event(tv_view_t *v, tv_event_t *e);
void     *tv_message(tv_view_t *receiver, uint16_t what, uint16_t command, void *info);
tv_rect_t tv_calc_bounds(tv_view_t *v, tv_point_t delta);
void      tv_drag_view(tv_view_t *v, tv_event_t *e, uint8_t mode, const tv_rect_t *limits,
                       tv_point_t min, tv_point_t max);

/* The virtual functions, called through the table. */
void         tv_draw(tv_view_t *v);
void         tv_handle_event(tv_view_t *v, tv_event_t *e);
tv_palette_t tv_get_palette(const tv_view_t *v);
void         tv_set_state(tv_view_t *v, uint16_t state, bool enable);
void         tv_change_bounds(tv_view_t *v, const tv_rect_t *bounds);
void         tv_size_limits(tv_view_t *v, tv_point_t *min, tv_point_t *max);
bool         tv_valid(tv_view_t *v, uint16_t command);
size_t       tv_data_size(tv_view_t *v);
void         tv_get_data(tv_view_t *v, void *rec);
void         tv_set_data(tv_view_t *v, const void *rec);
void         tv_end_modal(tv_view_t *v, uint16_t command);
uint16_t     tv_execute(tv_view_t *v);

/* TView's own versions, for overrides to call. */
void         tv_view_draw(tv_view_t *v);
void         tv_view_handle_event(tv_view_t *v, tv_event_t *e);
tv_palette_t tv_view_get_palette(const tv_view_t *v);
void         tv_view_set_state(tv_view_t *v, uint16_t state, bool enable);
void         tv_view_change_bounds(tv_view_t *v, const tv_rect_t *bounds);
void         tv_view_size_limits(tv_view_t *v, tv_point_t *min, tv_point_t *max);
bool         tv_view_valid(tv_view_t *v, uint16_t command);
void         tv_view_end_modal(tv_view_t *v, uint16_t command);

/* write.c: drawing a view's cells, clipped to it and its owners. */
void tv_write_line(const tv_view_t *v, int x, int y, int w, int h, const tv_draw_buffer_t *b);
void tv_write_buf(const tv_view_t *v, int x, int y, int w, int h, const tv_cell_t *cells);
void tv_write_char(const tv_view_t *v, int x, int y, char c, tv_color_t color, int count);
void tv_write_str(const tv_view_t *v, int x, int y, const char *s, tv_color_t color);
bool tv_exposed(const tv_view_t *v);
void tv_paint(tv_view_t *v);
void tv_place_cursor(tv_view_t *top);
void tv_mark_dirty(const tv_rect_t *r);
void tv_mark_view(const tv_view_t *v);

/* commands.c: the commands that are enabled. */
#define TV_COMMANDS 256

typedef struct {
    uint8_t bits[TV_COMMANDS / 8];
} tv_command_set_t;

tv_command_set_t tv_get_commands(void);
void             tv_set_commands(const tv_command_set_t *s);
bool             tv_command_enabled(uint16_t command);
void             tv_enable_command(uint16_t command);
void             tv_disable_command(uint16_t command);
void             tv_enable_commands(const uint16_t *commands, size_t count);
void             tv_disable_commands(const uint16_t *commands, size_t count);
bool             tv_commands_changed(void);

/* group.c */
extern const tv_vtable_t tv_group_vtable;
void                     tv_group_init(tv_group_t *g, const tv_rect_t *bounds);
tv_group_t              *tv_group_new(const tv_rect_t *bounds);
tv_view_t               *tv_first(const tv_group_t *g);
void                     tv_insert(tv_group_t *g, tv_view_t *p);
void                     tv_insert_before(tv_group_t *g, tv_view_t *p, tv_view_t *target);
void                     tv_remove(tv_group_t *g, tv_view_t *p);
void                     tv_for_each(tv_group_t *g, void (*fn)(tv_view_t *v, void *arg), void *arg);
tv_view_t               *tv_first_that(const tv_group_t *g, tv_view_test_t *fn, void *arg);
bool                     tv_focus_next(tv_group_t *g, bool forwards);
void                     tv_select_next(tv_group_t *g, bool forwards);
void                     tv_reset_current(tv_group_t *g);
void                     tv_insert_view(tv_group_t *g, tv_view_t *p, tv_view_t *target);
void                     tv_remove_view(tv_group_t *g, tv_view_t *p);
void                     tv_set_current(tv_group_t *g, tv_view_t *p, tv_select_mode_t mode);
uint16_t                 tv_exec_view(tv_group_t *g, tv_view_t *p);
void                     tv_group_handle_event(tv_view_t *v, tv_event_t *e);
void                     tv_group_set_state(tv_view_t *v, uint16_t state, bool enable);
void                     tv_group_change_bounds(tv_view_t *v, const tv_rect_t *bounds);
bool                     tv_group_valid(tv_view_t *v, uint16_t command);
void                     tv_group_shutdown(tv_view_t *v);
uint16_t                 tv_group_execute(tv_view_t *v);
void                     tv_group_end_modal(tv_view_t *v, uint16_t command);
size_t                   tv_group_data_size(tv_view_t *v);
void                     tv_group_get_data(tv_view_t *v, void *rec);
void                     tv_group_set_data(tv_view_t *v, const void *rec);

#endif
