/*
 * The pretend machine BASIC's tests run on: a screen that records what is
 * printed (and notes colours, CLS and the like as <...>), a keyboard that
 * types what the test says (and does the pseudo-keys below), 256 bytes of memory for PEEK and POKE, text
 * memory at SCREEN_TEXT_BASE (80 by 25 cells), a mouse the test puts, a drive
 * whose files are strings (drive.h; machine_reset puts its files back),
 * and a small bitmap.
 *
 * The drive, A "SIXTYFOUR", holds:
 *   README.TXT      "HELLO\nWORLD\n"
 *   SCORES.TXT      "ANN, 12\r\n\"BOB, JR\", 7\r\nCY,3"
 *   GUESS.BAS       a program that #INCLUDEs UTILS.BAS
 *   UTILS.BAS       a SUB, and an #INCLUDE of itself (read once)
 *   BAD.BAS         a program with an error on line 2
 *   ERRINC.BAS      a program that #INCLUDEs BADINC.BAS, with an error on
 *                   its line 3
 *   LOOP.BAS        a program that loops for ever
 *   OPENS.BAS       a program that leaves a file open and graphics shown
 *   WAIT.BAS        a program that waits for a key with SLEEP
 *   HELLO.PRG       a native program: RUN prints <RUN HELLO.PRG>
 *   CRASH.PRG       a native program that crashes on a page fault
 *   SPIN.PRG        a native program that is stopped with STOP
 *   GAMES/          a directory, with GAMES/MAZE.BAS
 *   .HIDDEN         a hidden file
 */
#ifndef SIXTYFOUR_TEST_MACHINE_H
#define SIXTYFOUR_TEST_MACHINE_H

#include <stdint.h>
#include "basic/interpreter/io.h"
#include "shared/screen.h"

#define MACHINE_MEMORY 0x1000 /* where PEEK and POKE may reach, 256 bytes */

/* Pseudo-keys, done when the program reads them as a key, which then reads
 * none: a snapshot of text memory (machine_snapshots), and the mouse put at
 * a cell with some buttons down. */
#define MACHINE_KEY_SNAPSHOT (-0x0FFFFFFF)
#define MACHINE_KEY_MOUSE(x, y, buttons) (-0x10000000 - ((buttons) << 16 | (y) << 8 | (x)))

extern basic_io_t machine_io;

void        machine_reset(void);
const char *machine_output(void);
const char *machine_screen(void);
void        machine_clear_output(void);
void        machine_add_line(const char *line);
void        machine_add_key(int key);
uint32_t    machine_open_handles(void);
int64_t     machine_pixel(int x, int y);

const char   *machine_text(void);
screen_cell_t machine_text_cell(int c, int r);
void          machine_set_mouse(int x, int y, int buttons);
const char   *machine_snapshots(void);
screen_cell_t machine_snapshot_cell(int c, int r);

#endif
