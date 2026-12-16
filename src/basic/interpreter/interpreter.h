/*
 * BASIC's interpreter: runs a checked syntax tree (docs/basic.md, "How it
 * works"). The semantic analysis has bound every name to its symbol and
 * slot and typed every expression, so running is walking the tree:
 * statements one after the other, expressions worked out from their
 * operands.
 *
 * Values live in memory (value.h), as fbc lays them out: a global
 * variable in a block of the heap of its own, found by its slot; a SUB's
 * or FUNCTION's own variables in a frame made for each call, at their
 * offsets. Strings, arrays and frames are taken from the heap.
 *
 * An error raises (errors.h) from wherever it is found, which leaves the
 * values being worked on and the frames of the calls behind in the heap.
 * interp_recover then keeps what the global variables still hold and
 * frees the rest.
 *
 * At READY. the interpreter runs one line at a time, keeping the global
 * variables from line to line. A program run from there gets global
 * variables of its own (interp_enter_program), and the prompt's come back
 * when it ends.
 * What changes the program or the symbols (LOAD, RUN, NEW, CLR) is left to
 * the caller, session.c: the statement stops the line and says what it
 * wants in interp_t.request.
 */
#ifndef SIXTYFOUR_BASIC_INTERPRETER_H
#define SIXTYFOUR_BASIC_INTERPRETER_H

#include "basic/ast/ast.h"
#include "basic/errors.h"
#include "basic/program.h"
#include "basic/interpreter/heap.h"
#include "basic/interpreter/io.h"
#include "basic/interpreter/random.h"
#include "basic/interpreter/value.h"
#include "basic/symbols.h"

#define KEY_QUEUE    16   /* keys read while looking for STOP, kept for INKEY */
#define FILES_MAX    15   /* files open at once (the KERNAL has 16 handles) */
#define INTERP_NAMES 16   /* ERFN and ERMN texts kept to give out again */
#define DEVICES_MAX  16   /* devices WIDTH "name", n can give a width */
#define FILE_BUFFER  4096 /* bytes read from or written to a file at a time */

/* What a line asks of its caller once it has stopped. */
typedef enum {
    REQUEST_NONE,
    REQUEST_CLR,  /* forget the prompt's variables */
    REQUEST_NEW,  /* forget them and the loaded program */
    REQUEST_LOAD, /* load the program in request_name */
    REQUEST_RUN,  /* run the loaded program */
} interp_request_t;

/* A file opened with OPEN, read or written through a buffer. */
typedef struct {
    uint32_t number; /* its #number; 0: not in use */
    int64_t  handle;
    bool     writing;  /* FOR OUTPUT or FOR APPEND */
    bool     append;   /* FOR APPEND */
    bool     binary;   /* FOR BINARY or FOR RANDOM: read and written anywhere */
    bool     random;   /* FOR RANDOM: GET and PUT move whole records */
    bool     readable; /* GET and INPUT # may read it (FOR INPUT, or ACCESS READ) */
    bool     writable; /* PUT and PRINT # may write it */
    bool     pending;  /* binary: the buffer holds bytes to write, not bytes read */
    uint32_t record;   /* FOR RANDOM: a record's length (LEN); else 1 */
    uint64_t size;     /* the file's size, what is waiting to be written included */
    uint64_t position; /* of the next byte to read or write, from 0 */
    uint32_t buffered; /* bytes in the buffer: read and not taken, or to write */
    uint32_t next;     /* reading: the next of them */
    uint32_t column;   /* writing: the column, for PRINT #'s zones */
    int32_t  width;    /* WIDTH #n's width; 0: none */
    uint8_t  buffer[FILE_BUFFER];
} basic_file_t;

/* A device's width that WIDTH "name", n set: its name in capitals. */
typedef struct {
    basic_string_t *name;
    int32_t         width;
} device_width_t;

/* The graphics statements' state. */
typedef struct {
    bool          shown;            /* a graphics mode (SCREEN, SCREENRES) is shown */
    gfx_surface_t surface;          /* its bitmap: where, its size and depth */
    float         x, y;             /* where drawing ended, for STEP and LINE -(x, y) */
    float         aspect;           /* CIRCLE's aspect when none is given */
    float         draw_scale;       /* DRAW's S: pixels a step */
    int           draw_angle;       /* DRAW's A and TA: degrees, 0 to 359 */
    uint32_t      text_fg, text_bg; /* text mode's colours, while graphics are shown */
    uint32_t      palette[256];     /* the default palette, for PALETTE on its own */

    /* VIEW (view.c): the view's corner on the screen and its size; whether
     * VIEW set one, and whether coordinates then count from the screen's
     * corner (VIEW SCREEN). WINDOW: whether there is one, whether its y
     * counts down (WINDOW SCREEN), and its corner and size. */
    int32_t  view_x, view_y;
    uint32_t view_w, view_h;
    bool     view_set, view_screen;
    bool     window, window_screen;
    float    win_x, win_y, win_w, win_h;

    /* The bitmap's pages (pages.c): surface is the work page. */
    uint32_t pages, page_size; /* how many, and bytes from one to the next */
    uint32_t work, visible;    /* drawn on, and shown */

    /* The VGA's palette ports, &H3C7 to &H3C9 (ports.c): the entry, which
     * of its red, green and blue is next, and the levels written so far. */
    uint32_t dac_index, dac_part, dac_levels;
    bool     retrace; /* the next read of &H3DA finds bit 3 set, at the next frame */

    /* SCREENLIST's list: the display's real modes in one depth, as
     * width SHL 16 OR height, smallest first, and the next to give. */
    uint32_t modes[KERNAL_DISPLAY_MODES_MAX];
    uint32_t mode_count, mode_next;
} graphics_t;

#define MUSIC_CHANNELS KERNAL_TRACKS

/* How PLAY plays on a channel, set by the letters in its strings. */
typedef struct {
    uint8_t  octave; /* O: 4 has middle C */
    uint8_t  length; /* L: 4 is a quarter note */
    uint8_t  volume; /* V: 0 to 127 */
    uint8_t  sounds; /* ML, MN, MS: eighths of a note that it sounds */
    uint32_t tempo;  /* T: quarter notes a minute */
} tune_t;

/* A list of cells, grown on the heap as needed (objects.c). */
typedef struct {
    cell_t **cells;
    uint32_t count, room;
} cell_list_t;

/* A list of places, grown on the heap as needed (objects.c). */
typedef struct {
    place_t *places;
    uint32_t count, room;
} place_list_t;

/* A global variable: where it lives, and its symbol. */
typedef struct {
    uint8_t        *at;
    const symbol_t *sym;
    uint64_t        size; /* the bytes at it */
} global_t;

/* The cells of one call of a SUB or FUNCTION. */
typedef struct frame frame_t;

/* Where an error goes back to when an ON ERROR handler takes it: the start
 * of the main program or of a call, entered again at the handler's label
 * (handler.c). */
typedef struct catch {
    basic_jump_t jump;
    frame_t     *frame;       /* the call it is in; NULL: the main program */
    uint32_t     depth;       /* how many calls deep that is */
    uint32_t     temporaries; /* how many temporaries there were */
}

catch_t;

/* An error handler (ON ERROR GOTO): its label, and the catch of the call
 * that set it. */
typedef struct {
    const ast_node_t *label; /* NULL: none */
    catch_t *catch;
} handler_t;

/* A character of a string, s[i], as a place to read or write
 * (characters.c). */
typedef struct {
    place_t  place; /* the string's */
    int64_t  index; /* from 0 */
    uint32_t width; /* n for a STRING * n or ZSTRING * n; 0 for a STRING */
    uint32_t line;  /* for errors */
} char_place_t;

/* A STRING * n passed to a BYREF STRING parameter: the procedure gets a
 * STRING of its own, copied back when the call ends, as in fbc. So does
 * a character of a string, s[i], passed to a BYREF number parameter: it
 * gets a number of its own. A fixed array field passed for an array
 * parameter gets a descriptor, as fbc makes one for it, and a value that
 * is no place's passed BYREF a place of its own. */
typedef enum {
    COPY_STRING,    /* a STRING * n's text */
    COPY_CHARACTER, /* a character's code */
    COPY_ARRAY,     /* a fixed array field's descriptor */
    COPY_VALUE,     /* a value that is no place's, passed BYREF */
} copy_kind_t;

typedef struct copy_back copy_back_t;

struct copy_back {
    copy_kind_t     kind;
    uint8_t        *box;   /* what the parameter refers to */
    const symbol_t *param; /* the parameter, for the box's type */
    place_t         place; /* the STRING * n */
    char_place_t    at;    /* the character */
    copy_back_t    *next;
};

struct frame {
    uint8_t        *bytes;     /* its variables (layout) */
    cell_t          result;    /* a FUNCTION's */
    const symbol_t *procedure; /* the SUB or FUNCTION */
    frame_t        *caller;
    catch_t *catch;       /* where the call's handler takes an error */
    uint32_t     objects; /* how many objects there were before the call */
    handler_t    saved;   /* the handler before the call's ON LOCAL ERROR */
    bool         local;   /* an ON LOCAL ERROR saved it */
    copy_back_t *copies;  /* the STRING * n passed BYREF */
};

typedef struct {
    heap_t            *heap;
    basic_error_t     *errors;
    basic_io_t        *io;
    global_t          *globals; /* by slot */
    uint32_t           global_count;
    frame_t           *frame;    /* the call being run; NULL in the main program */
    uint32_t           depth;    /* how many calls deep */
    const ast_node_t  *target;   /* the label a GOTO goes to */
    bool               into;     /* and it is in a block not around the GOTO (AST_INTO) */
    bool               entering; /* blocks are being entered on the way to it */
    const ast_node_t **data;     /* the program's DATA statements, in order */
    uint32_t           data_count;
    uint32_t           data_index; /* the DATA statement READ is at */
    const ast_node_t  *data_item;  /* and its next value */
    basic_jump_t       end;        /* where END jumps to */
    random_t           random;     /* RND's generators */
    int                keys[KEY_QUEUE];
    uint32_t           key_count;
    uint32_t           countdown; /* statements until the next look for STOP */
    uint32_t           fg, bg;    /* the colours of the screen shown (text or graphics) */
    graphics_t         graphics;
    tune_t             tunes[MUSIC_CHANNELS];
    int32_t            text_top, text_bottom; /* VIEW PRINT's rows, from 1; top 0: all */
    basic_file_t       files[FILES_MAX];
    device_width_t     devices[DEVICES_MAX]; /* the widths WIDTH gave devices */
    uint32_t           device_count;
    int64_t            dir_handle;  /* DIR()'s search; 0: none */
    uint32_t           dir_mask;    /* the attributes its entries may have */
    uint32_t           dir_dots;    /* "." and ".." still to give first: 2, 1 or 0 */
    int64_t            work_handle; /* the file or directory DIR reads; 0: none */
    bool               in_program;  /* a program runs, not a line at READY. */
    uint32_t           line;        /* the line of the statement running, for errors */
    char               dir_pattern[KERNAL_NAME_MAX + 1];
    const symbol_t    *procedures;    /* those whose address the program takes, which a
                                         procedure pointer may hold (symbols_address) */
    global_t          *outer_globals; /* the prompt's, while a program runs */
    uint32_t           outer_count;
    interp_request_t   request;
    char               request_name[KERNAL_NAME_MAX + 1];
    int                request_device;      /* LOAD's device; 0: the one selected */
    int32_t            err;                 /* ERR: the number of the last error, 0 if none */
    uint32_t           erl;                 /* ERL: the line of the last error ON ERROR took */
    const program_t   *program;             /* the program loaded, for ERMN's file names */
    uint8_t           *names[INTERP_NAMES]; /* ERFN's and ERMN's texts given out, kept */
    uint32_t           name_next;           /* the one of them to give way next */
    handler_t          handler;             /* ON ERROR GOTO's */
    catch_t            main_catch;          /* the main program's */
    place_list_t       objects;             /* to destroy as their blocks end (objects.c) */
    cell_list_t        temporaries;         /* to destroy as their statements end */
    place_list_t       statics;             /* STATIC records, to destroy as the program ends */
    const ast_node_t  *shutdown;            /* the program whose destructors (SUB name()
                                         DESTRUCTOR) are still to run; NULL: none */
} interp_t;

void    interp_init(interp_t *in, heap_t *heap, basic_io_t *io, basic_error_t *errors);
void    interp_forget_names(interp_t *in);
void    interp_run(interp_t *in, ast_node_t *program, const symbols_t *symbols);
void    interp_recover(interp_t *in);
void    interp_startup(interp_t *in, const ast_node_t *program);
void    interp_shutdown(interp_t *in);
void    interp_clear(interp_t *in);
int64_t interp_flush_files(interp_t *in);
void    interp_enter_program(interp_t *in);
void    interp_leave_program(interp_t *in);
void    interp_close_files(interp_t *in);
void    interp_silence(interp_t *in);

/* For the wedge at READY. (session.c): what @$, @T and the file
 * commands do, raising errors as the statements do. */
void               interp_list(interp_t *in, char *given, uint32_t line);
void               interp_type(interp_t *in, const char *path, uint32_t line);
basic_error_code_t interp_manage(interp_t *in, token_type_t op, const char *first,
                                 const char *second);

#endif
