# Programs (.PRG)

A SIXTYFOUR OS program is a file with the extension `.PRG`, started from BASIC
with `LOAD "HELLO.PRG"` and `RUN` (docs/basic.md). BASIC runs it with
`k_run`. Programs take no arguments. The KERNAL has no prompt of its own
(docs/kernel-boundary.md).

## The model

Like CP/M's transient program area, there is **one program at a time** on
each screen (Alt+F1 to F12 choose one; programs on the others run on), at
a **fixed address**; unlike it, the program can use all the RAM there is:

| Address | Size | What |
|---|---|---|
| `0x0000F000` | 4 KiB | KERNAL jump table (read-only for programs) |
| `0x100000000` | as much as RAM allows | The program's image, then its heap |
| below the stack | 4 KiB | Guard page: never mapped, so the stack cannot run into the heap |
| up to `0x7FFFFFFFF000` | 1 MiB, or as asked | The program's stack |

The program runs in **ring 3**. It can reach its own image, its stack, the
jump table and screen memory (registers, text memory, bitmap); kernel
memory, the framebuffer and BASIC (the BASIC area at `0x01000000` and its
"ROM" at `0x08000000`, both shut off while a program runs) are out of reach. Privileged instructions
(`hlt`, `cli`, `in`/`out`, ...) end the program with `?PROTECTION ERROR`.
When the program ends, its memory is freed.

STOP, which is CTRL+ESC (the C64's RUN/STOP), ends the running program at
once, wherever it is, as RUN/STOP-RESTORE did: the program cannot catch it.
It just stops: BASIC prints no message, only `READY.`; `k_run` gives
`stopped` = 1. The keys
typed are dropped. Plain ESC is an ordinary key (`KEY_CLEAR`).

`k_getkey` and `k_trykey` give a character for ordinary keys and the codes
of `shared/keys.h` for the others: `KEY_UP` and the other cursor keys,
`KEY_F1` to `KEY_F12`, `KEY_CTRL('S')` for CTRL+S, `KEY_ALT('X')` for ALT+X
(letters upper case, and digits: `KEY_ALT('1')`), `KEY_SHIFT_TAB`, and
`KEY_SHIFT(KEY_LEFT)` for SHIFT with an arrow, HOME, END, PAGE UP or PAGE
DOWN. `keys_without_shift(key)` drops the SHIFT, for a program that selects
nothing. ALT with F1 to F12 chooses a screen and never reaches a
program; ALT with LEFT or RIGHT arrives as the plain arrow.

If the program crashes (a CPU exception), only the program ends. SIXTYFOUR OS
prints a C64-style error with the address of the instruction, and returns to
`READY.`:

| Exception | Message |
|---|---|
| Divide error | `?DIVISION BY ZERO ERROR AT …` |
| Invalid opcode | `?ILLEGAL INSTRUCTION ERROR AT …` |
| General protection (e.g. a privileged instruction) | `?PROTECTION ERROR AT …` |
| Page fault, stack fault | `?ILLEGAL ADDRESS ERROR AT … (ADDRESS …)` |

Only an exception in the kernel itself shows the panic screen.

## The file

A `.PRG` is an ELF executable (`ET_EXEC`, the same format as the kernel),
linked at `0x100000000` (4 GiB), with no imports. The kernel copies its
segments there and calls the entry point like a function, with a return
address of 0. Its code is compiled position-independent (`-fpie`), since
addresses that high do not fit in 32 bits. A PE32+ image linked there (as MinGW builds one) is run too.
A file that is neither, or not for that address, gives `?FILE TYPE
MISMATCH ERROR`.

## The KERNAL jump table

Programs call the kernel through a table at `0x0000F000`, as C64 programs
called the KERNAL ROM through its jump table at `$FF81`-`$FFF3`. Entry *n*
is at `0xF000 + 16·n` and is an ordinary function with the Microsoft x64
calling convention (up to four arguments, result in RAX). Inside, it is:

```
mov r10, rcx
mov eax, n
syscall
ret
```

A compiler whose own convention is System V (clang and GCC for ELF) has to
be told: in C a pointer to an entry carries `KERNAL_CALL`
(`src/shared/kernal.h`). The SDK's `k_*` functions (`src/sdk/sixtyfour.h`)
call the table so.

Entries are only ever added at the end, so a program keeps working with
later versions of SIXTYFOUR OS. (Until programs other than SIXTYFOUR OS's
own use the table, an entry may still be taken out: docs/kernel-boundary.md.) The list is in `src/shared/kernal.h`:

| n | Function | |
|---|---|---|
| 0 | `k_exit(code)` | end the program |
| 1 | `k_putchar(c)` | print a character |
| 2 | `k_puts(s)` | print a string |
| 3 | `k_clear()` | clear the screen |
| 4 | `k_cursor_get(&col, &row)` | where the cursor is |
| 5 | `k_cursor_set(col, row)` | move the cursor |
| 6 | `k_color(fg, bg)` | text colours, `0x00RRGGBB` |
| 7 | `k_getkey()` | wait for a key |
| 8 | `k_trykey()` | a key if one was pressed, else `KEY_NONE` |
| 9 | `k_readline(buf, size, flags)` | type a line with the screen editor; its length. `flags` is 0, or `KERNAL_READLINE_STOP` to let STOP end the typing with `KERNAL_ERR_STOPPED` (BASIC's `INPUT` uses this; a `.PRG` is ended by STOP anyway), with `KERNAL_READLINE_STAY` to leave the cursor just after the text instead of on the next row (`INPUT;`). `KERNAL_READLINE_TAB` lets TAB end the typing when nothing follows the cursor on its line: `KERNAL_ERR_TAB`, with the text up to the cursor in `buf` and the cursor left where it is; `KERNAL_READLINE_MORE` then goes on with that line, typing `buf`'s text in first (BASIC completes names at READY. so) |
| 10 | `k_ticks()` | 60 Hz ticks since boot |
| 11 | `k_open(path)` | open a file for reading: a handle |
| 12 | `k_read(handle, buf, size)` | read from a file: bytes read, 0 at the end |
| 13 | `k_seek(handle, position)` | move to a position in a file |
| 14 | `k_close(handle)` | close a file or directory handle |
| 15 | `k_stat(path, &info)` | size, attributes and name of a file or directory |
| 16 | `k_opendir(path)` | open a directory: a handle |
| 17 | `k_readdir(handle, &info)` | the next entry: 1, or 0 after the last |
| 18 | `k_chdir(path)` | change the current directory (as `CHDIR` and `@CD`) |
| 19 | `k_getcwd(buf, size)` | the current directory, such as `/GAMES` |
| 20 | `k_drive_get()` | the selected drive's device number, 8 and up |
| 21 | `k_drive_set(device)` | select a drive by its device number (as `@#9`) |
| 22 | `k_drive_info(device, &info)` | a drive's label, size and free space |
| 23 | `k_mem_grow(bytes)` | grow or shrink the heap: its old end |
| 24 | `k_mem_info(&info)` | where the heap is, how far it can grow, free RAM |
| 25 | `k_run(path, &info)` | run a program and come back when it ends |
| 26 | `k_gfx_mode(mode)` | show text or the bitmap |
| 27 | `k_gfx_info(&info)` | bitmap size, depth and pages, text size, current mode |
| 28 | `k_gfx_set(width, height, depth, pages)` | give the bitmap a new size and depth (8, 16 or 32 bits) and 1 to 256 pages |
| 29 | `k_device(kind, index, &info)` | how many drives, PCI or USB devices or displays there are (`KERNAL_DEVICE_*`), and one's description |
| 30 | `k_open_mode(path, mode)` | open a file to read, write, append or update: a handle |
| 31 | `k_write(handle, buf, size)` | write to a file: bytes written |
| 32 | `k_delete(path)` | delete a file |
| 33 | `k_rename(from, to)` | rename a file or directory, or move it to another directory |
| 34 | `k_mkdir(path)` | make a directory |
| 35 | `k_rmdir(path)` | remove an empty directory |
| 36 | `k_clock(&now)` | the real-time clock's date and time, a `kernal_clock_t` |
| 37 | `k_cursor_show(show)` | show (1) or hide (0) the text cursor, or leave it (-1): whether it showed before. A program's end puts it back as its caller had it |
| 38 | `k_display(index, &info)` | how many displays there are, and one's modes (`kernal_display_info_t`): its largest, its depths, the width step and the sizes that are real modes, each with its depths |
| 39 | `k_text_copy(from, to)` | copy the text printed into one page of the bitmap onto another; the program copies the pixels itself (`SCREENCOPY`) |
| 40 | `k_gfx_sync()` | wait for the next frame (`SCREENSYNC`) |
| 41 | `k_text_view(top, bottom)` | keep text to these rows (from 0) of the screen shown: printing on the bottom one scrolls only them (`VIEW PRINT`); all rows again when the program ends |
| 42 | `k_text_clear(top, bottom)` | clear these rows of the screen shown and move the cursor to the start of the first (`CLS 2`) |
| 43 | `k_sound(hz, ms)` | play a plain tone and return at once; 0 ms is silence (`BEEP`); it ends with the program |
| 44 | `k_play(track, events, count)` | add music to one of 16 tracks, as MIDI messages with the time between them (`kernal_midi_t`), and return at once: how many were taken (a track holds 512). General MIDI: 16 channels, drums on the tenth; it ends with the program |
| 45 | `k_playing(track)` | how many messages are waiting on a track; 0 once its music has ended. Track `KERNAL_TRACKS`: how many files play |
| 46 | `k_silence()` | end all sound, and make every channel a piano again |
| 47 | `k_play_file(path)` | play a tune (`.MID`) or recorded sound (`.WAV`) in the background; another file is `KERNAL_ERR_NOT_SOUND` |
| 48 | `k_key_down(scancode)` | 1 if a key is held down now, by its number in scancode set 1 (`0x39` is the space bar); 0 if not, or if another screen is shown |
| 49 | `k_mouse_get(&mouse)` | where the mouse is, in the bitmap's pixels or in text cells, its wheel and its buttons (`kernal_mouse_t`); `KERNAL_ERR_NO_MOUSE` without one, or if another screen is shown. From then on the pointer shows |
| 50 | `k_mouse_set(x, y, visible, clip)` | move the mouse (`KERNAL_MOUSE_KEEP`: not), show or hide its pointer (-1: leave it) |
| 51 | `k_mouse_end()` | take the pointer away, as the end of the program does |
| 52 | `k_text_get(col, row, &cell)` | a cell of the text the program prints to, its character and colours (`screen_cell_t`): text memory, or in a bitmap mode the work page's text (BASIC's `SCREEN(row, col)`). A cell off the grid is `KERNAL_ERR_BAD_ARGUMENT` |

The KERNAL does not draw: a program draws into the bitmap itself, at
`SCREEN_BITMAP_BASE`, with the drawing library `src/gfx` (`gfx_plot`,
`gfx_line`, `gfx_box`, `gfx_fill`, `gfx_clear`, `gfx_point`) that every
program is linked with. `k_gfx_surface(&s)` in the SDK describes the bitmap
for it, from `k_gfx_info`. Drawing this way costs no system call per pixel
(docs/kernel-boundary.md).

Bitmap colours are palette indexes in an 8-bit bitmap, otherwise
`0x00RRGGBB`. When a program ends, the screen goes back to the mode and
bitmap size its caller had.

Pointers passed to the kernel are checked: a pointer to memory the program
cannot reach makes the call fail (it returns -1); it never makes the kernel
touch memory on the program's behalf that the program could not touch
itself.

## Files and drives

The file calls work like BASIC's file statements. Each drive (a FAT32
partition) has a device number, 8, 9, ... up to 30 in the order found, as
the C64's disk drives had. Paths are on the **selected drive**, from its current directory unless they start with
`/`, with `/` between names and `..` for the directory above; case does not
matter. A path never carries a device: `k_drive_set` selects the
drive, and it stays selected when the program ends, as does the current
directory.

`k_open` and `k_opendir` return a **handle**, a number from 1. Up to 16 can
be open at once; a handle remembers the drive it was opened on, and all
handles are closed when the program ends. `k_read` reads from where the
last read ended, any amount at a time; `k_seek` moves that position.
`k_readdir` gives a directory's entries in the order they are on the disk,
not sorted, and without `.` and `..`. Both fill in a `kernal_file_info_t`:
size, attributes (`KERNAL_ATTR_DIRECTORY`, `_HIDDEN`, `_SYSTEM`,
`_READ_ONLY`), when it last changed (`modified`, a `kernal_clock_t`; year 0
for the top directory, which has no date) and the name as stored on the
disk. Files written are dated from the real-time clock.

`k_open_mode` opens a file in one of four modes:

| Mode | |
|---|---|
| `KERNAL_MODE_READ` | read, as `k_open`; the file must exist |
| `KERNAL_MODE_WRITE` | write; a missing file is created, an existing one emptied |
| `KERNAL_MODE_APPEND` | write, always at the end; a missing file is created |
| `KERNAL_MODE_UPDATE` | read and write anywhere; a missing file is created |

`k_write` writes from the position on and moves it, making the file longer
when it goes past the end; `k_seek` can move the position up to the end.
A file open for writing can be open only once, and not also for reading;
files open only for reading can share. Every change goes to the disk
straight away (FAT32, both FAT copies); `k_close` empties the drive's
write cache, so a closed file is safe when the power goes. New files and
directories get 8.3 names (`NOTES.TXT`, not `My notes.txt`); existing long
names can be read, renamed away from and deleted. Renaming can move a file
or directory to another directory of the same drive. A directory that is
the current one (or above it), or open with `k_opendir`, cannot be removed
or renamed.

```c
int64_t file = k_open_mode("LOG.TXT", KERNAL_MODE_APPEND);
if (file > 0) {
    k_write(file, "STARTED\n", 8);
    k_close(file);
}
```

A call that fails returns a negative error code (`shared/kernal.h`):

| Code | Name | |
|---|---|---|
| -1 | `KERNAL_ERR_BAD_ARGUMENT` | a pointer the program cannot use, or a bad value |
| -2 | `KERNAL_ERR_NOT_FOUND` | no such file or directory |
| -3 | `KERNAL_ERR_NOT_DIRECTORY` | a directory was needed, it is a file |
| -4 | `KERNAL_ERR_IS_DIRECTORY` | a file was needed, it is a directory |
| -5 | `KERNAL_ERR_TOO_LONG` | a path too long (over 255), or a buffer too small for it |
| -6 | `KERNAL_ERR_DISK` | the drive could not be read, or is damaged |
| -7 | `KERNAL_ERR_TOO_MANY_FILES` | all 16 handles are in use |
| -8 | `KERNAL_ERR_NO_DRIVE` | no drive with that device number, or no drives at all |
| -9 | `KERNAL_ERR_BAD_HANDLE` | not an open handle, or the wrong kind |
| -10 | `KERNAL_ERR_NO_MEMORY` | not enough RAM, or no room left in the heap |
| -11 | `KERNAL_ERR_NOT_PROGRAM` | not a `.PRG` for the program area |
| -12 | `KERNAL_ERR_BUSY` | the program area is in use (by the caller itself) |
| -13 | `KERNAL_ERR_EXISTS` | the name is taken |
| -14 | `KERNAL_ERR_DISK_FULL` | no room left on the drive, or in the directory |
| -15 | `KERNAL_ERR_BAD_NAME` | not a name a new file or directory can have (8.3) |
| -16 | `KERNAL_ERR_NOT_EMPTY` | the directory still holds something |
| -17 | `KERNAL_ERR_IN_USE` | the file is open, or the directory is a current one or open |
| -18 | `KERNAL_ERR_READ_ONLY` | the file is read-only, or the handle is open for reading only |
| -19 | `KERNAL_ERR_STOPPED` | STOP (CTRL+ESC) was pressed while `k_readline` waited, with `KERNAL_READLINE_STOP` |
| -22 | `KERNAL_ERR_TAB` | TAB was pressed at the end of the line while `k_readline` waited, with `KERNAL_READLINE_TAB` |

```c
kernal_file_info_t info;
int64_t dir = k_opendir("");            /* the current directory */
while (k_readdir(dir, &info) == 1) {
    k_puts(info.name);
    k_putchar('\n');
}
k_close(dir);
```

## Memory

A program's **heap** lies between its image and its stack. It starts empty,
at the first page after the image, and `k_mem_grow` moves its end, like
`sbrk` on Unix: a positive size adds memory (zeroed) and returns where it
starts, a negative one gives memory back. Whole pages are mapped and freed
as the end crosses them, from wherever RAM is free: the program sees one
unbroken stretch. Between heap and stack lie terabytes of addresses, so
the heap can grow as far as the RAM allows; past that `k_mem_grow`
returns `NULL`. A `malloc` for a program is built on top of it.
Everything is freed when the program ends.

A program that needs a larger stack than 1 MiB, or wants to be sure of
some heap, says so once in its source, outside any function:

```c
SIXTYFOUR_MEMORY(8 * 1024 * 1024, 64 * 1024 * 1024);  /* stack, heap */
```

The loader maps both before the program starts; if there is not that much
free RAM, `RUN` fails with `?OUT OF MEMORY ERROR` and the program does not
start. `k_mem_grow` within the heap set aside cannot fail (`HUNGRY.PRG`
asks for a terabyte, to show the refusal).

`k_mem_info` tells where the heap starts and ends now, how far it can
grow (`heap_limit`), and how much RAM is free.

```c
char *buffer = k_mem_grow(64 * 1024);  /* 64 KiB, zeroed */
if (!buffer) {
    k_puts("?OUT OF MEMORY ERROR\n");
    return 1;
}
k_mem_grow(-64 * 1024);                /* give it back */
```

The BASIC area (`0x01000000`, 64 MiB) is not part of this: it belongs to
BASIC, which divides it up itself, and programs cannot reach it.

## Running a program from a program

`k_run(path, &info)` loads a program from the selected drive, runs it, and
returns when it ends: 0 if it ran, with `info` saying how (`exit_code`, or `crashed` with
the exception's `vector`, `address` and, for a page fault,
`fault_address`), or a negative error if it could not be started. The
program gets its own file handles; the caller's stay open meanwhile.

There is only one program at a time on a screen, so a `.PRG` cannot start another: it gets
`KERNAL_ERR_BUSY`. `k_run` is there for BASIC, which runs from its own
memory outside the program area (its "ROM" at `0x08000000`, see
memory-map.md) and starts programs this way.

## Writing a program

The SDK is `src/sdk/sixtyfour.h` (the `k_*` functions) and `src/sdk/start.c`
(the entry point, which calls `main()` and passes its result to `k_exit`).
There is no C library; `src/lib/lib.h` has `memset`, `memcpy`, `strlen` and
the like. For windows, dialogs and menus in text mode there is Turbo Vision
(`src/tvision/tvision.h`, [tvision.md](tvision.md)), which every program can
use; one that does not gets none of it linked in.

```c
#include "sdk/sixtyfour.h"

int main(void) {
    k_puts("HELLO!\n");
    return 0;
}
```

Every folder in `src/programs/` is built by `build.ps1` into
`build/programs/NAME.PRG`, and `run.ps1 -NewDisk` puts them on device 8.
Seven examples come with it: `HELLO` (colours, input, the timer), `CRASH`
(asks whether to read kernel memory, run a privileged instruction or write
into BASIC, to show that each ends only the program),
`FILES` (lists the drives and directories, reads `README.TXT`, and
checks every file call, also the ones that must fail), `WRITE` (checks the
calls that write, in a directory `WTEST` it removes again), `MEMORY` (checks
the heap, the stack and `k_run`), `HUNGRY` (asks for a terabyte of heap,
which `RUN` must refuse) and `GFX` (four graphics screens, drawn with
`src/gfx`).

`EDIT` is not an example but the system's text editor, for `.BAS` programs
and other text files. It is a Turbo Vision program (`src/tvision`, see
[tvision.md](tvision.md)): the text is Turbo Vision's editor in a window
on a desktop in Turbo Vision's Workbench style (white and orange on
Amiga Workbench 1.3's blue), titled with the file's name, which the mouse
moves, sizes, zooms and closes. Questions (save changes, replace a file)
are message boxes. It starts on an empty text. The window has scroll bars,
which move the view without moving the cursor. The cursor keys move, and
with SHIFT they select; the mouse puts the cursor, drags a selection and
selects a word with a double click. CTRL+X, CTRL+C and CTRL+V cut, copy
and paste, CTRL+Z undoes the last change, CTRL+A selects all, CTRL+F
finds, CTRL+R replaces and CTRL+L searches again. The commands are in the
menu bar (File, Edit, Search, Options, Window, Help; F10 or ALT and a
menu's letter, or the mouse) and on the status line, which also shows the
cursor's line and column, the typing mode and whether the text has
changed: F3 or CTRL+O opens (with Turbo Vision's file dialog, which lists
the drives too), F2 or CTRL+S saves, CTRL+W saves as, CTRL+N starts a new
text, ALT+X or CTRL+Q quits, asking first about unsaved changes; CTRL+G
goes to a line, Options, Editor sets auto indent, overwriting and the tab
width (2, 4 or 8), and F1 shows the keys. It puts the screen aside when
it starts and back when it quits, so BASIC's screen is as it was. Files
are loaded with CR LF turned into LF and saved with LF, as BASIC writes
them.
