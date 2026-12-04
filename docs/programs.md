# Programs (.PRG)

A C64OS program is a file with the extension `.PRG`, started with
`RUN "NAME"` (`RUN HELLO` also finds `HELLO.PRG`). `RUN` is a temporary
command; once BASIC takes over the `READY.` prompt it becomes a BASIC
statement.

## The model

Like CP/M's transient program area, there is **one program at a time**, at
a **fixed address**:

| Address | Size | What |
|---|---|---|
| `0x0000F000` | 4 KiB | KERNAL jump table (read-only for programs) |
| `0x04000000` | up to 191 MiB | The program's image |
| `0x0FF00000` | 1 MiB | The program's stack (top at `0x10000000`) |

The program runs in **ring 3**. It can reach its own image, its stack, the
jump table, the BASIC area and the framebuffer; kernel memory is out of
reach. When the program ends, its memory is freed.

If the program crashes (a CPU exception), only the program ends. C64OS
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

A `.PRG` is a PE32+ image (the same format as the kernel and the loader),
linked at image base `0x04000000`, with no imports. The kernel copies its
sections into the program area, applies relocations if there are any, and
calls the entry point like a function, with a return address of 0. A file
that is not a PE32+ image for that address gives `?FILE TYPE MISMATCH ERROR`.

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

Entries are only ever added at the end, so a program keeps working with
later versions of C64OS. The list is in `src/shared/kernal.h`:

| n | Function | |
|---|---|---|
| 0 | `k_exit(code)` | end the program |
| 1 | `k_putchar(c)` | print a character |
| 2 | `k_puts(s)` | print a string |
| 3 | `k_clear()` | clear the screen |
| 4 | `k_cursor_get(&col, &row)` | where the cursor is |
| 5 | `k_cursor_set(col, row)` | move the cursor |
| 6 | `k_color(fg, bg)` | text colours |
| 7 | `k_getkey()` | wait for a key |
| 8 | `k_trykey()` | a key if one was pressed, else `KEY_NONE` |
| 9 | `k_readline(buf, size)` | type a line with the screen editor |
| 10 | `k_ticks()` | 60 Hz ticks since boot |
| 11 | `k_open(path)` | open a file for reading: a handle |
| 12 | `k_read(handle, buf, size)` | read from a file: bytes read, 0 at the end |
| 13 | `k_seek(handle, position)` | move to a position in a file |
| 14 | `k_close(handle)` | close a file or directory handle |
| 15 | `k_stat(path, &info)` | size, attributes and name of a file or directory |
| 16 | `k_opendir(path)` | open a directory: a handle |
| 17 | `k_readdir(handle, &info)` | the next entry: 1, or 0 after the last |
| 18 | `k_chdir(path)` | change the current directory (as `CD`) |
| 19 | `k_getcwd(buf, size)` | the current directory, such as `/GAMES` |
| 20 | `k_drive_get()` | the selected drive's letter |
| 21 | `k_drive_set(letter)` | select a drive (as `DRIVE B`) |
| 22 | `k_drive_info(letter, &info)` | a drive's label, size and free space |

Pointers passed to the kernel are checked: a pointer to memory the program
cannot reach makes the call fail (it returns -1); it never makes the kernel
touch memory on the program's behalf that the program could not touch
itself.

## Files and drives

The file calls work like the commands at the `READY.` prompt. Paths are on
the **selected drive**, from its current directory unless they start with
`/`, with `/` between names and `..` for the directory above; case does not
matter. A path never carries a drive letter: `k_drive_set` selects the
drive, and it stays selected when the program ends, as does the current
directory. Files are read-only for now; writing comes later.

`k_open` and `k_opendir` return a **handle**, a number from 1. Up to 16 can
be open at once; a handle remembers the drive it was opened on, and all
handles are closed when the program ends. `k_read` reads from where the
last read ended, any amount at a time; `k_seek` moves that position.
`k_readdir` gives a directory's entries in the order they are on the disk,
not sorted, and without `.` and `..`. Both fill in a `kernal_file_info_t`:
size, attributes (`KERNAL_ATTR_DIRECTORY`, `_HIDDEN`, `_SYSTEM`,
`_READ_ONLY`) and the name as stored on the disk.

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
| -8 | `KERNAL_ERR_NO_DRIVE` | no drive with that letter, or no drives at all |
| -9 | `KERNAL_ERR_BAD_HANDLE` | not an open handle, or the wrong kind |

```c
kernal_file_info_t info;
int64_t dir = k_opendir("");            /* the current directory */
while (k_readdir(dir, &info) == 1) {
    k_puts(info.name);
    k_putchar('\n');
}
k_close(dir);
```

## Writing a program

The SDK is `src/sdk/c64os.h` (the `k_*` functions) and `src/sdk/start.c`
(the entry point, which calls `main()` and passes its result to `k_exit`).
There is no C library; `src/lib/lib.h` has `memset`, `memcpy`, `strlen` and
the like.

```c
#include "sdk/c64os.h"

int main(void) {
    k_puts("HELLO!\n");
    return 0;
}
```

Every folder in `src/programs/` is built by `build.ps1` into
`build/programs/NAME.PRG`, and `run.ps1 -NewDisk` puts them on drive A.
Three examples come with it: `HELLO` (colours, input, the timer), `CRASH`
(tries to read kernel memory, to show that a crash ends only the program)
and `FILES` (lists the drives and directories, reads `README.TXT`, and
checks every file call, also the ones that must fail).
