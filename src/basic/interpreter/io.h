/*
 * What the interpreter needs from the machine: the screen, the keyboard,
 * the clock and memory. BASIC.PRG fills it in with KERNAL calls; the
 * host-side tests with a pretend screen that records what is printed and
 * a keyboard that types what the test says.
 *
 * Rows and columns count from 0 here; BASIC's LOCATE, CSRLIN and POS count
 * from 1, and the interpreter converts.
 */
#ifndef C64OS_BASIC_IO_H
#define C64OS_BASIC_IO_H

#include <stdint.h>

typedef struct basic_io basic_io_t;

struct basic_io {
    /* Prints text at the cursor, moving it on; '\n' starts a new line. */
    void (*write)(basic_io_t *io, const char *text, uint32_t length);
    /* Lets the user type a line; returns its length. */
    int (*read_line)(basic_io_t *io, char *buf, int size);
    /* The next key: waiting for one, or KEY_NONE if none is pressed. */
    int  (*get_key)(basic_io_t *io);
    int  (*try_key)(basic_io_t *io);
    void (*cursor_get)(basic_io_t *io, int *col, int *row);
    /* Moves the cursor; returns -1 if the place is off the screen. */
    int (*cursor_set)(basic_io_t *io, int col, int row);
    /* Clears the screen to the background colour, cursor top left. */
    void (*clear)(basic_io_t *io);
    void (*colors)(basic_io_t *io, uint32_t fg, uint32_t bg);
    void (*border)(basic_io_t *io, uint32_t colour);
    /* The 60 Hz tick counter. */
    uint64_t (*ticks)(basic_io_t *io);
    /* Memory PEEK and POKE may reach: a pointer to size bytes at the
     * address, or NULL if they are outside what BASIC may reach. */
    uint8_t *(*memory)(basic_io_t *io, uint64_t address, uint64_t size);

    uint32_t fg, bg; /* the text colours when BASIC starts */
};

#endif
