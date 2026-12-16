/*
 * The interpreter's parts, as they use each other (interpreter.h for the
 * whole):
 *   interpreter.c  running a program, the global variables, calls and
 *                  frames, the keyboard and STOP;
 *   statements.c   statements and blocks: control flow and declarations;
 *   memory.c       values in memory: reading and writing places, STRING
 *                  and array descriptors, records' bytes;
 *   expression.c   expressions and operators, variables and array
 *                  elements, putting values into them;
 *   record.c       records: making them, their fields' places, WITH;
 *   pointer.c      pointers: addresses, what they point to, checked;
 *   allocate.c     memory the program takes: ALLOCATE, NEW, DELETE;
 *   music.c        PLAY, PLAYFILE, SOUND, INSTRUMENT and SILENCE;
 *   objects.c      destroying records: variables, parameters, temporaries;
 *   functions.c    the built-in functions;
 *   commands.c     the command statements (CLS, COLOR, LOCATE, ...);
 *   print.c        PRINT and INPUT, on the screen and from files;
 *   using.c        PRINT USING's formats;
 *   width.c        WIDTH: the screen's, files' and devices' widths;
 *   files.c        OPEN, CLOSE and writing open files;
 *   file_read.c    reading open files;
 *   file_manage.c  KILL, NAME, MKDIR, RMDIR and FILECOPY;
 *   drives.c       DIR, CD, DRIVE, SHOW and the drive functions;
 *   graphics.c     graphics modes, drawing and colours;
 *   image.c        images: IMAGECREATE, GET and the others;
 *   put.c          PUT, and how it puts pixels;
 *   text.c         DRAW STRING;
 *   data.c         DATA, READ and RESTORE.
 */
#ifndef SIXTYFOUR_BASIC_RUNTIME_H
#define SIXTYFOUR_BASIC_RUNTIME_H

#include "basic/interpreter/interpreter.h"
#include "basic/numeric.h"
#include "basic/symbols.h"

/* How a statement ends: going on with the next one, or leaving a loop,
 * a call or a block. */
typedef enum {
    FLOW_NEXT,
    FLOW_EXIT_FOR,
    FLOW_EXIT_DO,
    FLOW_EXIT_WHILE,
    FLOW_CONTINUE_FOR,
    FLOW_CONTINUE_DO,
    FLOW_CONTINUE_WHILE,
    FLOW_RETURN, /* EXIT SUB, EXIT FUNCTION, RETURN */
    FLOW_GOTO,   /* to interp_t.target */
} flow_t;

/* interpreter.c */
__attribute__((noreturn)) void interp_raise(interp_t *in, basic_error_code_t code, uint32_t line);
cell_t          call_typed(interp_t *in, const symbol_t *proc, const symbol_t *type, uint8_t *self,
                           const ast_node_t *args, uint32_t line);
cell_t          eval_indirect(interp_t *in, const ast_node_t *node);
const symbol_t *procedure_at(interp_t *in, uint64_t address, const symbol_t *type, uint32_t line);
cell_t          allocate_clear(interp_t *in, const ast_node_t *node);
cell_t          interp_error_name(interp_t *in, bool module);
cell_t          graphics_pointer(const interp_t *in);
cell_t          graphics_list(interp_t *in, const ast_node_t *node);
uint32_t        graphics_dac(uint32_t bgr);
cell_t          pages_set(interp_t *in, const ast_node_t *node);
cell_t          pages_copy(interp_t *in, const ast_node_t *node);
cell_t          pages_sync(interp_t *in);
cell_t          mouse_get(interp_t *in, const ast_node_t *node);
cell_t          mouse_set(interp_t *in, const ast_node_t *node);
cell_t          ports_call(interp_t *in, const ast_node_t *node);
bool            graphics_holds(const interp_t *in, uint64_t address, uint64_t size);
cell_t call_procedure(interp_t *in, const symbol_t *proc, uint8_t *self, const ast_node_t *args,
                      uint32_t line);
cell_t call_member(interp_t *in, const ast_node_t *member, const ast_node_t *args);
void   interp_poll(interp_t *in, uint32_t line);
void   interp_check_break(interp_t *in, uint32_t line);
int    interp_key(interp_t *in, bool wait, uint32_t line);
void   interp_sleep(interp_t *in, int64_t ms, uint32_t line);
void   interp_wait(interp_t *in, uint64_t ticks, uint32_t line);
const ast_node_t *argument(const ast_node_t *node, uint32_t i);
const ast_node_t *required(interp_t *in, const ast_node_t *node, uint32_t i);
void              frame_free(interp_t *in, frame_t *f);
void              result_store(interp_t *in, cell_t value, uint32_t line);
bool              reference(interp_t *in, const ast_node_t *arg, place_t *place);

/* handler.c */
__attribute__((noreturn)) void interp_throw(interp_t *in, int32_t number, uint32_t line);
void                           interp_set_handler(interp_t *in, handler_t h);
flow_t interp_guard(interp_t *in, catch_t *c, const ast_node_t *body, bool block);
void   interp_leave_handler(interp_t *in, const frame_t *f);
flow_t exec_on(interp_t *in, const ast_node_t *node);
void   exec_error(interp_t *in, const ast_node_t *node);

/* statements.c */
flow_t exec_block(interp_t *in, const ast_node_t *list);
void   statics_define(interp_t *in, const ast_node_t *program);
flow_t exec_statements(interp_t *in, const ast_node_t *list);
void   array_shape(interp_t *in, const ast_node_t *range, array_shape_t *shape, uint32_t line);

/* memory.c */
place_t         place_at(uint8_t *at, const symbol_t *sym);
cell_t          number_read(const uint8_t *at, token_type_t kind);
void            number_write(uint8_t *at, token_type_t kind, cell_t value);
bool            memory_holds_heap(const symbol_t *sym);
uint8_t        *address_read(const uint8_t *at);
void            address_write(uint8_t *at, const uint8_t *address);
const symbol_t *place_record(const symbol_t *sym);
cell_t          place_read(interp_t *in, place_t p, uint32_t line);
void            place_write(interp_t *in, place_t p, cell_t value, uint32_t line);
void            place_swap(place_t a, place_t b);
void descriptor_set(heap_t *heap, fb_string_t *d, const char *text, uint64_t length, uint32_t line);
fb_string_t    *descriptor_at(const heap_t *heap, uint8_t *at);
void            memory_tables(interp_t *in, const symbols_t *symbols);
const symbol_t *record_type(const uint8_t *bytes, const symbol_t *type);
void            record_name_type(uint8_t *bytes, const symbol_t *type);
cell_t          record_value(heap_t *heap, const symbol_t *type, uint32_t line);
void            memory_release(heap_t *heap, uint8_t *at, const symbol_t *sym, bool array);
void     memory_deepen(heap_t *heap, uint8_t *at, const symbol_t *sym, bool array, uint32_t line);
void     memory_mark(heap_t *heap, uint8_t *at, const symbol_t *sym, bool array);
void     cell_clear(heap_t *heap, cell_t *cell);
void     cell_move(heap_t *heap, cell_t *dst, cell_t value);
cell_t   cell_clone(heap_t *heap, const cell_t *cell, uint32_t line);
uint64_t array_count(const fb_array_t *a);
fb_array_t *array_view(const heap_t *heap, place_t whole, fb_array_t *room);
uint8_t    *array_element(interp_t *in, const fb_array_t *a, const int64_t *index, uint32_t count,
                          uint32_t line);
void array_allocate(interp_t *in, fb_array_t *a, const symbol_t *sym, const array_shape_t *shape,
                    bool fixed, uint32_t line);
uint64_t array_reshape(interp_t *in, fb_array_t *a, const symbol_t *sym, const array_shape_t *shape,
                       uint32_t line);

/* Room for a descriptor of the most dimensions an array can have. */
#define ARRAY_VIEW_ROOM (sizeof(fb_array_t) + ARRAY_DIMENSIONS_MAX * sizeof(fb_dimension_t))

/* expression.c */
cell_t          eval(interp_t *in, const ast_node_t *node);
double          eval_number(interp_t *in, const ast_node_t *node);
int64_t         eval_integer(interp_t *in, const ast_node_t *node);
basic_string_t *eval_string(interp_t *in, const ast_node_t *node);
basic_string_t *number_text(interp_t *in, cell_t value, uint32_t line);
cell_t          text_number(token_type_t type, const char *text, uint32_t length);
uint8_t        *slot_address(interp_t *in, const symbol_t *sym);
place_t         variable_place(interp_t *in, const symbol_t *sym);
place_t         element_place(interp_t *in, const ast_node_t *name);
uint32_t        eval_indexes(interp_t *in, const ast_node_t *list, int64_t *index, uint32_t line);
place_t         index_array(interp_t *in, place_t whole, const int64_t *index, uint32_t count,
                            uint32_t line);
cell_t          fixed_view(interp_t *in, const ast_node_t *node, cell_t value);
cell_t          read_place(interp_t *in, const ast_node_t *node, place_t p);
void            assign(interp_t *in, const ast_node_t *target, cell_t value);
void            unfilled(interp_t *in, const ast_node_t *target);
void            fill(interp_t *in, const ast_node_t *target, cell_t value);

/* music.c */
void   exec_music(interp_t *in, const ast_node_t *node);
double music_playing(interp_t *in, const ast_node_t *node);
double music_play_file(interp_t *in, const ast_node_t *node);

/* allocate.c */
uint8_t allocate_taker(const interp_t *in);
cell_t  allocate_function(interp_t *in, const ast_node_t *node);
void    allocate_free(interp_t *in, const ast_node_t *node);
cell_t  eval_new(interp_t *in, const ast_node_t *node);
void    exec_delete(interp_t *in, const ast_node_t *node);

/* pointer.c */
void     pointer_check(interp_t *in, uint64_t address, uint64_t size, uint32_t line);
uint8_t *pointer_peeked(interp_t *in, uint64_t address, uint64_t size);
place_t  pointer_place(interp_t *in, const ast_node_t *node);
cell_t   pointer_address(interp_t *in, const ast_node_t *node);
cell_t   pointer_arithmetic(interp_t *in, const ast_node_t *node);
cell_t   zstring_read(interp_t *in, const uint8_t *at, uint32_t line);
void     zstring_write(interp_t *in, uint8_t *at, const basic_string_t *s, uint32_t line);

/* record.c */
cell_t          record_fields(interp_t *in, const symbol_t *type, uint32_t line);
cell_t          record_make(interp_t *in, const symbol_t *type, uint32_t line);
void            record_build(interp_t *in, uint8_t *self, const symbol_t *type, uint32_t line);
cell_t          eval_construct(interp_t *in, const ast_node_t *node);
void            record_prologue(interp_t *in, uint8_t *self, const symbol_t *ctor, uint32_t line);
void            exec_remake(interp_t *in, const ast_node_t *node);
const symbol_t *virtual_target(const symbol_t *proc, const symbol_t *type);
void array_make(interp_t *in, place_t whole, const array_shape_t *shape, bool fixed, uint32_t line);
void make_elements(interp_t *in, place_t whole, uint64_t from, uint32_t line);
place_t      target_place(interp_t *in, const ast_node_t *node);
char_place_t char_place(interp_t *in, const ast_node_t *node);
cell_t       char_read(interp_t *in, const char_place_t *at);
void         char_write(interp_t *in, const char_place_t *at, cell_t value);
cell_t       eval_index(interp_t *in, const ast_node_t *node);
cell_t       eval_member(interp_t *in, const ast_node_t *node);
place_t      array_place(interp_t *in, const ast_node_t *node);
cell_t       eval_record(interp_t *in, const ast_node_t *node);
void         fill_array(interp_t *in, place_t whole, const ast_node_t *list);
flow_t       exec_with(interp_t *in, const ast_node_t *node);
uint8_t     *record_address(interp_t *in, const ast_node_t *node);

/* objects.c */
void    list_add(interp_t *in, cell_list_t *list, cell_t *cell, uint32_t line);
void    destroy_place(interp_t *in, place_t p, uint32_t line);
void    destroy_object(interp_t *in, uint8_t *at, const symbol_t *type, uint32_t line);
void    objects_add(interp_t *in, place_t p, uint32_t line);
void    objects_destroy(interp_t *in, uint32_t mark);
void    statics_add(interp_t *in, place_t p, uint32_t line);
void    statics_destroy(interp_t *in);
void    lists_free(interp_t *in);
cell_t *temporary(interp_t *in, cell_t value, uint32_t line);
void    temporaries_destroy(interp_t *in, uint32_t mark, uint32_t line);
cell_t  settle(interp_t *in, const ast_node_t *from, cell_t value);
cell_t  settle_start(interp_t *in, const ast_node_t *from, cell_t value);

/* functions.c */
int64_t      to_integer(interp_t *in, double x, uint32_t line);
token_type_t numeric_kind(const cell_t *c);
double       numeric_double(const cell_t *c);
cell_t       numeric_value(cell_t value, token_type_t kind);
cell_t       operate(interp_t *in, token_type_t op, cell_t a, cell_t b, uint32_t line);
cell_t       operate_unary(token_type_t op, cell_t a);
uint32_t     numeric_format(const cell_t *c, char *out);
cell_t       numeric_parse(interp_t *in, const char *text, uint32_t length, uint32_t line);

cell_t call_builtin(interp_t *in, const ast_node_t *node);
double interp_timer(interp_t *in);

/* commands.c */
void   exec_command(interp_t *in, const ast_node_t *node);
double interp_locate(interp_t *in, const ast_node_t *node);

/* print.c */
void exec_print(interp_t *in, const ast_node_t *node);
void exec_input(interp_t *in, const ast_node_t *node);

/* width.c */
void   exec_width(interp_t *in, const ast_node_t *node);
cell_t eval_width(interp_t *in, const ast_node_t *node);
void   width_forget(interp_t *in);

/* files.c */
#define FILE_NUMBER_MAX 255 /* the highest #number, as in FreeBASIC */
void          exec_open(interp_t *in, const ast_node_t *node);
void          exec_close(interp_t *in, const ast_node_t *node);
basic_file_t *file_find(interp_t *in, int64_t number);
basic_file_t *file_for(interp_t *in, const ast_node_t *number);
bool          file_at_end(const basic_file_t *f);
void    file_write(interp_t *in, basic_file_t *f, const char *text, uint32_t length, uint32_t line);
double  file_function(interp_t *in, const ast_node_t *node);
int64_t file_flush(interp_t *in, basic_file_t *f);

/* file_binary.c */
void   file_settle(interp_t *in, basic_file_t *f, uint32_t line);
void   file_place(interp_t *in, basic_file_t *f, uint32_t line);
void   exec_get_put(interp_t *in, const ast_node_t *node);
cell_t eval_get_put(interp_t *in, const ast_node_t *node);
void   exec_seek(interp_t *in, const ast_node_t *node);
double file_location(interp_t *in, const ast_node_t *node);

/* file_bi.c */
double file_bi_function(interp_t *in, const ast_node_t *node);

/* datetime.c, datetime_parse.c: a date and time taken apart. */
typedef struct {
    int32_t year, month, day;
    int32_t hour, minute, second;
} datetime_parts_t;

cell_t          datetime_function(interp_t *in, const ast_node_t *node);
basic_string_t *datetime_name(interp_t *in, const ast_node_t *node);
double          datetime_serial(const kernal_clock_t *c);
int64_t         datetime_date_serial(int64_t year, int64_t month, int64_t day);
int32_t         datetime_days_in_month(int32_t month, int64_t year);
const char     *datetime_month_name(int32_t month);
const char     *datetime_day_name(int32_t day);
void            datetime_decode(double serial, datetime_parts_t *parts);
int32_t         datetime_weekday(double serial);
bool            datetime_parse(const basic_string_t *s, datetime_parts_t *parts, bool want_date,
                               bool want_time);

/* format.c, format_number.c: string.bi's FORMAT. */
basic_string_t *format_function(interp_t *in, const ast_node_t *node);

/* file_manage.c */
void   exec_manage_command(interp_t *in, const ast_node_t *node);
double manage_function(interp_t *in, const ast_node_t *node);

/* file_read.c */
basic_string_t *file_read_line(interp_t *in, basic_file_t *f, uint32_t line);
basic_string_t *file_read_field(interp_t *in, basic_file_t *f, uint32_t line);

/* drives.c */
__attribute__((noreturn)) void kernal_error(interp_t *in, int64_t code, uint32_t line);
void                           eval_path(interp_t *in, const ast_node_t *node, char *path);
void                           exec_drive_command(interp_t *in, const ast_node_t *node);
void                           exec_show(interp_t *in, const ast_node_t *node);
basic_string_t                *drive_function(interp_t *in, const ast_node_t *node);
double                         device_number(interp_t *in, const ast_node_t *node);
double                         file_exists(interp_t *in, const ast_node_t *node);

/* graphics.c */
uint32_t rgb_value(interp_t *in, const ast_node_t *node);
cell_t   graphics_read_cell(interp_t *in, const ast_node_t *node);
uint32_t colour_value(interp_t *in, const ast_node_t *node);
void     graphics_text(interp_t *in);
void     graphics_reset_palette(interp_t *in);
void     graphics_colors(interp_t *in);
void     exec_graphics_command(interp_t *in, const ast_node_t *node);
void     exec_pset(interp_t *in, const ast_node_t *node);
void     exec_line(interp_t *in, const ast_node_t *node);
uint32_t graphics_pen(interp_t *in, const ast_node_t *colour, uint32_t line);
void     graphics_place(interp_t *in, const ast_node_t *point, float *x, float *y);
int32_t  graphics_pixel(interp_t *in, float v, uint32_t line);
void     exec_circle(interp_t *in, const ast_node_t *node);
uint32_t graphics_mask(interp_t *in, uint32_t colour);
void     exec_paint(interp_t *in, const ast_node_t *node);
void     exec_draw(interp_t *in, const ast_node_t *node);

/* view.c: what a drawing statement draws on. */
typedef struct {
    gfx_surface_t s;      /* the view's rectangle of the work page, or an image */
    int32_t       x, y;   /* s's top left corner on the screen; 0, 0 on an image */
    bool          screen; /* coordinates count from the screen's corner (VIEW SCREEN) */
} canvas_t;

void   view_reset(interp_t *in);
void   graphics_canvas(interp_t *in, const ast_node_t *image, canvas_t *c, uint32_t line);
void   graphics_map(interp_t *in, const canvas_t *c, float x, float y, int32_t *px, int32_t *py,
                    uint32_t line);
void   view_centre(interp_t *in);
void   view_fill(interp_t *in, uint32_t colour);
void   exec_view(interp_t *in, const ast_node_t *node);
void   exec_window(interp_t *in, const ast_node_t *node);
double view_pmap(interp_t *in, const ast_node_t *node);

/* view_print.c */
void   view_print_rows(interp_t *in, int64_t *top, int64_t *bottom);
bool   view_print_set(interp_t *in);
void   view_print_reset(interp_t *in);
void   exec_view_print(interp_t *in, const ast_node_t *node);
cell_t eval_view_print(interp_t *in, const ast_node_t *node);
double graphics_point(interp_t *in, const ast_node_t *node);

/* paint.c and draw.c, which take a canvas */
void graphics_paint(interp_t *in, const canvas_t *c, int32_t x, int32_t y, uint32_t colour,
                    uint32_t border, const uint8_t *pattern, uint32_t line);
void graphics_draw(interp_t *in, const canvas_t *c, const char *text, size_t length, int nested,
                   uint32_t line);

/* image.c */
void     image_read(interp_t *in, uint64_t address, gfx_surface_t *s, uint32_t line);
uint64_t image_address(interp_t *in, const ast_node_t *node, uint64_t *end);
bool     image_target(interp_t *in, const ast_node_t *image, gfx_surface_t *s, uint32_t line);
cell_t   image_create(interp_t *in, const ast_node_t *node);
void     image_destroy(interp_t *in, const ast_node_t *node);
cell_t   image_info(interp_t *in, const ast_node_t *node);
void     exec_image_get(interp_t *in, const ast_node_t *node);

/* put.c: how put_block puts pixels, a PUT mode and what it takes. */
typedef struct {
    interp_t       *in;
    put_mode_t      mode;
    uint32_t        alpha;   /* ALPHA's or ADD's value, as given */
    bool            mask;    /* ALPHA of an 8-bit image on 32 bits: an alpha mask */
    const symbol_t *blender; /* CUSTOM's FUNCTION */
    const symbol_t *type;    /* the procedure type it is called as */
    uint64_t        param;   /* its parameter */
    uint32_t        line;
} putter_t;

void put_mode(interp_t *in, const ast_node_t *mode, putter_t *p, uint32_t line);
void put_block(const putter_t *p, const gfx_surface_t *src, uint32_t sx, uint32_t sy,
               const gfx_surface_t *dst, uint32_t dx, uint32_t dy, uint32_t w, uint32_t h);
void put_clipped(const putter_t *p, const gfx_surface_t *src, const int64_t r[4],
                 const gfx_surface_t *dst, int64_t dx, int64_t dy);
void exec_image_put(interp_t *in, const ast_node_t *node);

/* text.c: DRAW STRING. */
void exec_draw_string(interp_t *in, const ast_node_t *node);

/* data.c */
void data_init(interp_t *in, ast_node_t *program);
void exec_read(interp_t *in, const ast_node_t *node);
void exec_restore(interp_t *in, const ast_node_t *node);

#endif
