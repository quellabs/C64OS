# SIXTYFOUR OS memory map

On the C64 every address had a fixed meaning. SIXTYFOUR OS keeps that idea for the
part of the address space that programs see, but the addresses are
**virtual**: the kernel builds them with page tables, so they are the same on
every PC, whatever its RAM size or hardware. Physical addresses never appear
in this map.

x86-64 splits the address space into a lower half (from `0`) and an upper half
(up to `0xFFFFFFFFFFFFFFFF`), with a gap in between that cannot be used.

## Lower half: the public map

What programs see. These addresses are part of the OS's interface: once
published, an address does not move. Each task (one program running on its
own; only one so far) has a lower half of its own: the same addresses, with
its own memory behind them.

| Address | Size | What | Status |
|---|---|---|---|
| `0x00000000` | 4 KiB | Nothing mapped: catches null pointers | done |
| `0x00001000` | 4 KiB | Screen registers | done |
| `0x00002000` | 52 KiB | Nothing mapped | |
| `0x0000F000` | 4 KiB | KERNAL jump table (read-only) | done |
| `0x00010000` | up to 960 KiB | Text memory | done |
| `0x01000000` | 16 MiB | BASIC area | done (mapped, zeroed RAM) |
| `0x02000000` | 32 MiB | BASIC's "ROM": its code, then its stack at the top | done |
| `0x04000000` | 192 MiB | Reserved (programs were here until December 2026) | |
| `0xD0000000` | up to 256 MiB | Bitmap | done |
| `0xE0000000` | 256 MiB | Reserved (the framebuffer was here until December 2026) | |
| `0xF0000000` | 1 MiB | Device registers | later (milestone 3+) |
| `0x100000000` | as much as RAM allows | The running `.PRG`: its code and data, then its heap, growing up | done |
| `0x400000000000` | the file's size | A `.PRG` file while it is loaded (kernel only) | done |
| up to `0x7FFFFFFFF000` | 1 MiB, or as the program asks | The `.PRG`'s stack, growing down | done |

### KERNAL jump table: `0x0000F000`

The entry points of the kernel's functions for programs, 16 bytes apart,
like the C64's KERNAL jump table at `$FF81`. See [programs.md](programs.md).

### BASIC area: `0x01000000`, 16 MiB

RAM for BASIC. BASIC divides it up itself, the way C64 BASIC divided its
memory (`src/basic/main.c`):

| Offset | Size | What |
|---|---|---|
| `0x000000` | 512 KiB | the prompt's variable names and types |
| `0x080000` | 1 MiB | the syntax tree of the line being run |
| `0x180000` | 4 MiB | the running program's syntax tree, names and types |
| `0x580000` | 2 MiB | the loaded program's text and the files it includes |
| `0x780000` | 8.5 MiB | the heap: variables, arrays, strings, calls |

BASIC programs use it with `PEEK`/`POKE`; nothing in it is allocated by
the kernel. While BASIC runs a native program (`k_run`), the kernel shuts
this area off from ring 3, as it does BASIC's "ROM" below. 16 MiB is enough for
most BASIC programs; a BASIC-style way to get more memory may come later.

### BASIC's "ROM": `0x02000000`, 32 MiB

BASIC itself, the `READY.` prompt. Like the C64's BASIC ROM it comes with
the system: the loader reads `\BASIC` from the boot volume next to
the KERNAL, and the kernel maps it here and runs it in ring 3 at start-up,
with a 1 MiB stack at the top of the area (an unmapped guard page below
it). It uses only the KERNAL jump table, like any program, but lives
outside the program area, so the program area is free for the programs it
runs. If BASIC crashes, the kernel says how and starts it afresh; without
the file, the kernel says `?BASIC NOT FOUND ERROR`: it has no prompt of its own.
While BASIC runs a program (`k_run`), the kernel shuts this area and the
BASIC area off from ring 3, so the program cannot change BASIC's code,
data, stack or working memory: touching them ends the program with
`?ILLEGAL ADDRESS ERROR`. BASIC waits in `k_run`
meanwhile; when the program ends, the area is BASIC's again.

### Programs: from 4 GiB

The one program (`.PRG`) that runs at a time, like CP/M's transient program
area, but with no fixed size: a program can use as much memory as the PC
has. (Until December 2026 programs had 192 MiB at `0x04000000`, however
much RAM there was.)

```
0                    4 GiB                   64 TiB                  128 TiB
|-- the public map --|-- code, data, heap -->  |  ...  <-- stack ------|
   (fixed, as above)    growing up               |         growing down
                                     the file while it loads
```

- **The public map stays as it is.** The screen registers, text memory,
  the jump table, the BASIC area, BASIC's code and the bitmap keep their
  fixed addresses below 4 GiB.
- **A program's code and data start at 4 GiB** (`0x100000000`), as much
  of them as the file holds: they may reach as far as 64 TiB.
- **Its heap follows directly after them, and grows upwards** with
  `k_mem_grow`, as far as the PC's RAM allows.
- **Its stack ends at `0x7FFFFFFFF000`**, just under the top of the lower
  half (128 TiB), and grows downwards, with an unmapped guard page below
  it. It is 1 MiB unless the program asks for more (below).
- Between heap and stack lies about 128 TiB of address space, so they can
  never meet: the only limit is the RAM.
- **While a program is loaded,** its file lies at `0x400000000000`
  (64 TiB), in pages that only the KERNAL can reach and that are freed
  before the program starts.
- `0x04000000` to `0x10000000` is empty, and stays reserved.

Programs are linked at `0x100000000`. Addresses that high do not fit in
32 bits, so their code is compiled position-independent (`-fpie`, see
`build.ps1`) and addresses its data relative to itself.

#### Growing while the program runs

A program starts with the memory its code and data need, plus the heap
its header asks for (below). When it needs more, it asks the KERNAL with
`k_mem_grow(bytes)`; in C, `malloc` does that when the memory it has runs
out. The KERNAL takes free 4 KiB pages of RAM, wherever they are, and
maps them at the addresses right after the end of the heap, so the
program sees one unbroken stretch of memory that has become longer.
Nothing is copied or moved, so growing is quick even by a large amount.

RAM is taken when the heap grows, never promised ahead (except the heap
a program asks to have set aside, below): if there is not
enough free RAM, `k_mem_grow` returns `KERNAL_ERR_NO_MEMORY` and the
program can say so, instead of being stopped later. A program shrinks its
heap with a negative amount, and when it ends, all of its memory is free
again.

Because the page table puts any page of RAM at any address, a program's
memory never has to be one piece of RAM, and RAM cannot fragment: a
program that needs 50 MiB gets it whenever 50 MiB is free in total,
however scattered.

#### What a program asks for when it starts

The `.PRG` file says what it needs, as an Amiga program's icon gave its
stack size: a stack size and a heap to set aside. In C this is one line,
`SIXTYFOUR_MEMORY(stack, heap);` (`src/sdk/sixtyfour.h`), which puts a note
in the file (an ELF note named `SIXTYFOUR`, see `src/shared/kernal.h`).
The loader maps both before the program starts; if there is not enough
free RAM, `RUN` fails with `?OUT OF MEMORY ERROR` at once, rather than the
program failing halfway. `k_mem_grow` within the heap set aside cannot
fail. A program that asks for nothing gets a 1 MiB stack and no heap
until it grows one.

The loader reads the file into pages of its own (at 64 TiB, above), not
into the KERNAL's heap, so a large program is limited only by the RAM;
it then copies the code and data into place and frees the file's pages.

#### More than one screen

Each of the twelve screens (Alt+F1 to F12), a virtual C64 with its own
`READY.`, has its own page table, with this same layout. A program at 4 GiB on one screen and
another at 4 GiB on the next do not meet: the same addresses lead to
different RAM. The KERNAL and the jump table are shared; BASIC, the BASIC
area and screen memory are each screen's own.

A screen takes no RAM until it is first chosen. Then it gets all that its
BASIC needs at once, about 20 MiB (16 MiB of it the BASIC area), so that
a program elsewhere that takes the rest of the RAM cannot leave BASIC
without. A screen there is not enough RAM for does not start: nothing
happens.

All screens take RAM from one pool. The KERNAL may later count what each one
uses, so that it can be shown (`SHOW MEMORY`); a limit per screen may
come later too, should one screen's program need to be kept from taking all
of it.

### Screen memory: `0x00001000`, `0x00010000`, `0xD0000000`

What the screen shows, as ordinary RAM. Programs read and write it
directly, BASIC with `PEEK` and `POKE`. Like a video chip that reads its
memory every frame, the kernel scans it 60 times a second (on the timer
tick) and redraws whatever changed, so a write shows up within 1/60 s with
no call needed. The layout is in `src/shared/screen.h`; text colours are
`0x00RRGGBB`, so any colour can be used. The registers and text
memory sit low so their addresses are short to type (`POKE $10000,65` puts
an A in the top-left corner); the bitmap sits high, where there is room for
four pages of the largest bitmap (4096x4096 at 32 bits, 64 MiB each), and
as many of smaller ones (`SCREENSET`). It is address space only: just the
memory the current bitmap uses is mapped.

- **Registers** (`0x00001000`, 32-bit each): `+0x00` mode (0 text, 1
  bitmap), `+0x04` border colour, `+0x08`/`+0x0C` cursor column and row,
  `+0x10` cursor on, then read-only: `+0x14` columns, `+0x18` rows,
  `+0x1C`/`+0x20` bitmap width and height (height 0: no bitmap), `+0x24`
  bitmap depth (8, 16 or 32 bits per pixel), `+0x28` bitmap pitch (bytes per
  row), `+0x2C` pages, `+0x30` page size (bytes from one page to the
  next), then writable again: `+0x34` the work page (where the kernel's
  text goes), `+0x38` the visible page (shown from the next frame on). The
  kernel puts the read-only ones back if they are written, and a page
  number there is no page for. At
  `+0x100`: the palette, 256 colours as `0x00RRGGBB`, used by an 8-bit
  bitmap; it starts as the VGA's (and FreeBASIC's) default, and writing an
  entry changes that colour on screen.
- **Text memory** (`0x00010000`): one 16-byte cell per character, row by
  row: `+0` character code (0-255, code page 437; others show `?`), `+4`
  text colour, `+8` background colour, `+12` reserved (0). Cell (column,
  row) is at `0x00010000 + (row * columns + column) * 16`.
- **Bitmap** (`0xD0000000`): `height` rows of `pitch` bytes, top row first;
  page `n` at `0xD0000000 + n * page size`.
  A program picks its size (8 to 4096 pixels each way) and depth with
  `k_gfx_set`, like FreeBASIC's `SCREENRES`; it starts at 8x8 pixels per
  text cell, 32 bits. A pixel is, by depth: 32 bits `0x00RRGGBB`; 16 bits
  RGB565; 8 bits an index into the palette. Today the kernel scales the
  bitmap up to fill the text area, by a whole factor where it fits (320x200
  shows 3 times as large on a 1280x800 screen), and shrinks one larger than
  the screen; the border fills the rest. With a display extension (QEMU's
  standard VGA), a bitmap set with `SCREEN` or `SCREENRES` that the card
  can show is a real video mode of its own: it fills the whole screen, and
  `0xD0000000` is the card's memory, write-combining (docs/display.md).

There is one text mode and any number of graphics modes. The mode register
picks which of text memory and the bitmap is shown; the other keeps its
contents and can still be written. While the bitmap is shown, text printed
through the KERNAL is drawn into it with the 8x8 font, as FreeBASIC prints
in its graphics modes. Only as much as the screen needs is mapped; the rest
of the room for text memory (960 KiB) and the bitmap (256 MiB) stays empty.
How screen memory gets onto the monitor, and how `SCREEN` changes the real
video mode, is in [display.md](display.md).

### Framebuffer: `0xFFFFC07FF0000000` (upper half)

The screen's pixels, as the graphics card shows them, mapped write-combining
(writes are gathered and sent in bursts, many times faster than uncached).
**Only the kernel uses this address**: programs draw in text memory and the
bitmap, which the kernel draws here. A program writing the framebuffer
itself would fight that (the kernel redraws only what it thinks changed).
It is in the upper half because the kernel draws on it whichever task is
running, and at a fixed address so the kernel can map it with its own
caching type. With a display extension that sets modes, this
is all of the card's memory (VRAM); a bitmap shown in a mode of its own
reaches its part of it through `0xD0000000` (docs/display.md).

### Device registers: `0xF0000000`

One 4 KiB block per device (system, text, graphics, keyboard, timer, ...), as
in section 7 of the brief. These are **not memory**: the range is left
unmapped, and accesses are handled in software (BASIC's `PEEK`/`POKE` and
system calls), because writing a register has to make the kernel do
something.

The screen is the exception: it is memory (see above), scanned by the
kernel, so it needs no registers here.

## Upper half: the kernel

Not reachable by programs, which run in ring 3: these pages are not marked
user-accessible. This half is the same in every task's address space.

| Address | What |
|---|---|
| `0xFFFF800000000000` | All physical memory: physical address + this base. The kernel's only way to reach RAM and the loader's data (and the framebuffer, until it is mapped at `0xFFFFC07FF0000000`) |
| `0xFFFFC00000000000` | Device registers (MMIO), mapped uncached for extensions (`map_registers` in the extension API, `paging_map_mmio`), one after another. A device's registers may lie above the physical memory window, so extensions never reach them through it |
| `0xFFFFC07FF0000000` | The framebuffer, up to 256 MiB (see above) |
| `0xFFFFFFFF80000000` | The kernel image (`KERNAL`), as linked |
| `0xFFFFFFFFC0000000` | KERNAL extensions (`\EXTENSIONS\*.KXT`, docs/extensions.md), one after another, up to `0xFFFFFFFFE0000000`: code read-only, data not executable |

## How it is built

1. The loader builds page tables that map physical memory twice: at its own
   address (the identity map, which the loader needs while switching page
   tables) and at `0xFFFF800000000000`. It also maps the kernel image.
2. The kernel uses only the upper-half addresses. Once its page allocator
   runs, `memmap_init` (`src/kernel/memmap.c`) removes the identity map,
   leaving the lower half empty, and `tasks_map` (`src/kernel/task.c`) maps
   the first task's public areas there with `paging_map`
   (`src/arch/x86_64/paging.c`). An address space for another task starts
   as a new top page table with the kernel's upper half in it and nothing
   in its lower half (`paging_space_new`).
3. A self-test at every boot checks the result: nothing at address 0, no
   identity map left, the BASIC area exactly 16 MiB of working RAM, the
   framebuffer in place, nothing at the device registers, and that the same
   address in two address spaces leads to different memory.

The lower-half pages are marked user-accessible, except the framebuffer; the
upper half is not, so a program that touches kernel memory gets
`?ILLEGAL ADDRESS ERROR`.
