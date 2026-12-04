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

Pointers passed to the kernel are checked: a pointer to memory the program
cannot reach makes the call fail (it returns -1); it never makes the kernel
touch memory on the program's behalf that the program could not touch
itself.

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
Two examples come with it: `HELLO` (colours, input, the timer) and `CRASH`
(tries to read kernel memory, to show that a crash ends only the program).
