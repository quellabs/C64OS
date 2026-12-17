# SIXTYFOUR OS memory map

On the C64 every address had a fixed meaning. SIXTYFOUR OS keeps that idea for the
part of the address space that programs see, but the addresses are
**virtual**: the kernel builds them with page tables, so they are the same on
every PC, whatever its RAM size or hardware. Physical addresses never appear
in this map.

x86-64 splits the address space into a lower half (from `0`) and an upper half
(up to `0xFFFFFFFFFFFFFFFF`), with a gap in between that cannot be used.

## Lower half

What programs see. Each task (a screen's BASIC and the program it runs;
see "More than one screen") has a lower half of its own: the same
addresses, with its own memory behind them. The lower half has three
parts:

```
0                4 GiB                          112 TiB    128 TiB
|-- the machine --|-- the program: code, data, heap -->|BASIC|<-- stack --|
   public, fixed      transient: one .PRG at a time      private
```

- **The machine** (below 4 GiB): screen registers, text memory, bitmap,
  KERNAL jump table, later the device registers. These addresses are
  part of the OS's interface: a program has them compiled in, as a C64
  program had `$0400` and `$D020`, so once published an address does not
  move. Nothing else lives here; the gaps are kept for the machine.
- **The program** (from 4 GiB): the one `.PRG` that runs on the screen,
  with its stack at the top of the lower half.
- **BASIC** (at 112 TiB): BASIC's code and the memory it works in, in a
  slot of its own. Its layout is BASIC's business, not part of the
  interface, and may change.

*Status: the layout of the machine and the program is built. BASIC at
112 TiB is planned (decided December 2026, not built); today it lives
below 4 GiB, among the machine: see "BASIC today" below.*

| Address | Size | What | Status |
|---|---|---|---|
| `0x00000000` | 4 KiB | Nothing mapped: catches null pointers | done |
| `0x00001000` | 4 KiB | Screen registers | done |
| `0x00002000` | 52 KiB | Nothing mapped | |
| `0x0000F000` | 4 KiB | KERNAL jump table (read-only) | done |
| `0x00010000` | up to 960 KiB | Text memory | done |
| `0x00100000` | about 3.2 GiB | Reserved for the machine | |
| `0xD0000000` | up to 256 MiB | Bitmap | done |
| `0xE0000000` | 256 MiB | Reserved (the framebuffer was here until December 2026; room for the bitmap to grow) | |
| `0xF0000000` | 1 MiB | Device registers (the rest up to 4 GiB is kept for the machine) | later |
| `0x100000000` | as much as RAM allows | The running `.PRG`: its code and data, then its heap, growing up | done |
| `0x400000000000` | the file's size | A `.PRG` file while it is loaded (kernel only) | done |
| `0x700000000000` | 512 GiB | BASIC: its code, stack and working memory (private) | planned |
| up to `0x7FFFFFFFF000` | 1 MiB, or as the program asks | The `.PRG`'s stack, growing down | done |

### KERNAL jump table: `0x0000F000`

The entry points of the kernel's functions for programs, 16 bytes apart,
like the C64's KERNAL jump table at `$FF81`. See [programs.md](programs.md).

### BASIC: `0x700000000000`, 512 GiB

BASIC itself, the `READY.` prompt, and the memory it works in. On the C64
BASIC's memory *was* the program, tokenized lines at `$0801` with
pointers other programs read and changed, so its addresses mattered. In
SIXTYFOUR BASIC interprets syntax trees it keeps for itself, and a BASIC
program reaches its own data through pointers (`@x`, `VARPTR`,
`ALLOCATE`), never through a fixed address. Nothing outside BASIC needs
to find this memory, so it is not part of the machine.

It takes exactly one entry of the top page table (512 GiB, aligned), so
that one bit can hide all of it (below). Address space costs no RAM until
it is used, so each part gets far more than it will need, and the only
real limit is the RAM:

| Address | Size | What |
|---|---|---|
| `0x700000000000` | 64 GiB | BASIC's image: its code ("ROM"), then its data; its stack at the top |
| `0x701000000000` | 64 GiB | the prompt's variable names and types |
| `0x702000000000` | 64 GiB | the syntax tree of the line being run |
| `0x703000000000` | 128 GiB | the running program's syntax tree, names and types |
| `0x705000000000` | 64 GiB | the loaded program's text and the files it includes |
| `0x706000000000` | 128 GiB | the heap: variables, arrays, strings, calls |

BASIC is linked here, so like programs it is compiled
position-independent (`-fpie`). The parts are apart, so a large tree
never runs into the heap.

The first part holds BASIC's ELF image as the linker lays it out (each
segment starts on a page of its own, `build.ps1`):

| Where | What | RAM |
|---|---|---|
| from `0x700000000000` | code and read-only data (the segments without write) | one copy for all screens, read-only |
| the next page after them | data and `.bss` (the segments with write) | each screen's own, copied from the file and zeroed |
| up to `0x700FFFFFF000` | the stack, 1 MiB, an unmapped guard page below it | each screen's own |

The boundary between shared and private is the first writable segment's
first page, read from the file's program headers when BASIC is loaded,
not a fixed address; nothing outside BASIC depends on it.

**A ROM.** Like the C64's BASIC ROM, BASIC comes with the system: the
loader reads `\BASIC` from the boot volume next to the KERNAL. Its code
and read-only data are one copy in RAM, mapped read-only into every
screen, as every C64 had the same chip; only its data and stack are each
screen's own. It runs in ring 3, with an unmapped guard page below its
stack, and uses only the KERNAL jump table, like any program. If BASIC
crashes, the kernel says how and starts it afresh; without the file, the
kernel says `?BASIC NOT FOUND ERROR`: it has no prompt of its own.

**RAM comes as the parts fill.** BASIC's data and its 1 MiB stack are
mapped when the screen starts; the five working parts start empty. When
one of BASIC's allocators reaches memory it has no RAM for, it asks the
KERNAL for it first (a new KERNAL call, say `k_mem_commit(address,
bytes)`), at least 64 KiB at a time so a large array costs few calls,
and gives pages back with another (`k_mem_release`). `LOAD` asks for the
file's size at once. The KERNAL hands out zeroed pages, as they may have
been another screen's. Pages are never filled in on a page fault: when
RAM runs out the call returns `KERNAL_ERR_NO_MEMORY`, and BASIC stops the
statement that needed it with `?OUT OF MEMORY ERROR`, which a fault
could not do cleanly.

**RAM goes back** on `NEW`, `CLEAR`, a new `LOAD` and when a BASIC
program ends: all of each part above what is still in use. The heap keeps
freed blocks in lists, so only the pages above its highest block in use
can go back while a program runs, as with `brk`; the rest comes back when
the program ends.

**Pointers.** BASIC checks every pointer access of a BASIC program, as
now; a pointer may reach only memory BASIC has RAM for, and anything
else is `?ILLEGAL ADDRESS ERROR`. A `PEEK` or `POKE` at a fixed address
in BASIC's slot means nothing (the layout is not promised) and gets no
RAM of its own.

**Running a `.PRG` keeps BASIC as it is.** A `.PRG` started at `READY.`
is like machine code started with `SYS` on the C64: it runs beside
BASIC, and BASIC goes on where it was when it ends, with its variables and
the loaded program intact:

```basic
A = 123
RUN "MYPROGRAM.PRG"
PRINT A          ' 123
```

Before the program starts, BASIC gives back what it does not use (the
pages above each part's top). While the program runs, the KERNAL hides
BASIC's slot from ring 3 by clearing the user bit of its one top-level
page-table entry (Intel SDM vol. 3, 4.6: an access is a user access only
if every level allows it), so the program cannot read or change BASIC's
code, data or stack: touching them ends the program with `?ILLEGAL
ADDRESS ERROR`. When the program ends, the bit is set again. Saving
BASIC's state and freeing its RAM instead would gain little, as BASIC at
`READY.` holds about 1 MiB, and its memory, full of pointers, could only
be saved to disk.

**What it gives up.** Until December 2026 every screen's BASIC had 64 MiB
of its own from the start, so a program on another screen that took all
the RAM could never leave it short. Now it can: a `LOAD` or a large array
then fails with `?OUT OF MEMORY ERROR`, as on any machine that runs
programs side by side. "More than one screen" below says what keeps that
in bounds.

#### BASIC today

What is built now, until the above replaces it: BASIC lives below 4 GiB,
among the machine, and all of its memory is RAM from the moment a screen
starts.

| Address | Size | What |
|---|---|---|
| `0x01000000` | 64 MiB | BASIC area, all RAM (mapped and zeroed when the screen starts) |
| `0x05000000` | 48 MiB | Reserved |
| `0x08000000` | 32 MiB | BASIC's code, then its stack at the top, a copy for each screen |
| `0x0A000000` | 96 MiB | Reserved (programs were here until December 2026) |

BASIC divides the BASIC area itself (`src/basic/main.c`, `session_init`):
4 MiB the prompt's names and types, 4 MiB the line being run, 24 MiB the
running program's tree, 8 MiB the program's text, 24 MiB the heap. It was
16 MiB until December 2026. While a program runs, `k_run` takes the user
bit off every page of the BASIC area and BASIC's code
(`paging_set_user`), one entry at a time.

### Programs: from 4 GiB

The one program (`.PRG`) that runs at a time on a screen, like CP/M's
transient program area, but with no fixed size: a program can use as much memory as the PC
has. (Until December 2026 programs had 192 MiB at `0x04000000`, however
much RAM there was.)

```
0                 4 GiB                64 TiB          112 TiB    128 TiB
|-- the machine --|-- code, data, heap -->  |  ...      |BASIC|<-- stack --|
  (fixed, above)     growing up             |                    growing down
                              the file while it loads
```

- **The machine stays below 4 GiB**, at its fixed addresses: screen
  registers, text memory, jump table, bitmap. A pointer to the program's
  memory or BASIC's cut to 32 bits by mistake lands there, never in the
  program's own memory or BASIC's. Most of the machine is unmapped, so
  usually it ends the program at once; but it can land on text memory or
  the bitmap and change the screen instead, so such a bug does not always
  show as an error. BASIC's interpreter is tested at addresses above 4 GiB
  on every build (`tools/test-basic.ps1` builds it into a Windows program
  loaded high, `HIGH_ENTROPY_VA`).
- **Code and data start at 4 GiB** (`0x100000000`), as much as the file
  holds, up to 64 TiB.
- **The heap follows directly and grows up** with `k_mem_grow`, as far as
  RAM allows.
- **The stack ends at `0x7FFFFFFFF000`**, just under the top of the lower
  half (128 TiB), with an unmapped guard page below. It is 1 MiB unless the
  program asks for more (below); it is mapped whole when the program
  starts and does not grow.
- **BASIC's slot is a hard limit on both**, whatever the RAM:
  - the heap ends at the latest at `0x6FFFFFFFF000`, one unmapped guard
    page below BASIC's slot: `k_mem_grow` returns `KERNAL_ERR_NO_MEMORY`
    for anything beyond, as when RAM runs out;
  - the stack starts at the earliest at `0x708000001000`, one unmapped
    guard page above BASIC's slot, so it can be at most about 15.5 TiB: a
    program that asks for more does not start (`?OUT OF MEMORY ERROR`).
  - The KERNAL checks both against these addresses, not against the
    stack's or the heap's other end, so neither can map a page in BASIC's
    slot. *(Planned with BASIC's move: today `k_mem_grow` and the stack
    are checked only against each other.)*
- About 112 TiB lies between the program's code and BASIC's slot: in
  practice the limit is the RAM.
- **While a program loads,** its file lies at `0x400000000000` (64 TiB),
  in pages only the KERNAL can reach, freed before the program starts.
- `0x04000000` to `0x10000000` is empty and stays reserved.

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
different RAM. The KERNAL, the jump table and BASIC's code are shared;
BASIC's data and working memory, screen memory and the program are each
screen's own.

A screen takes no RAM until it is first chosen. Then it gets what it
needs to show `READY.`, about 3.2 MiB at 1280x800, plus BASIC's code
(about 564 KiB) once for all screens (planned; today about 68 MiB, 64 MiB
of it the BASIC area):

| What | Size |
|---|---|
| BASIC's data and stack | about 1 MiB |
| BASIC's working memory at `READY.` | about 0.1 to 0.3 MiB |
| the task's kernel stack | 64 KiB |
| screen registers and text memory | 64 KiB |
| the bitmap a screen starts with (624x384 at 32 bits) and its text cells | 996 KiB |
| the refresh's copy of that bitmap | 936 KiB |
| page tables | about 60 KiB |

From there a screen grows only as its program does, and gives the RAM
back when the program ends. Two later steps take it to about 1.3 MiB:
tracking written pages instead of keeping the refresh's copy
([display.md](display.md)), and making the starting bitmap only when it
is first shown. A screen there is not enough RAM for does not start:
nothing happens.

All screens take RAM from one pool, so one screen's program could take
all of it and leave the others, and the KERNAL itself, without. Three
things keep that in bounds (planned with BASIC's move):

- **The KERNAL keeps a reserve** (16 to 32 MiB) that no program or BASIC
  can take, for its own needs: page tables, file buffers, extensions.
  Every KERNAL path that takes RAM fails cleanly when there is none; none
  of them may stop the machine.
- **The KERNAL counts what each screen holds** from the start: one count
  per task, changed wherever RAM is taken or given back. `FRE` and
  `SHOW MEMORY` show it, and `FRE` says how much this screen can still
  take.
- **A limit per screen** can come later, once the counting is there: then
  it is only a number to check.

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
  `+0x10` cursor on; read-only: `+0x14` columns, `+0x18` rows,
  `+0x1C`/`+0x20` bitmap width and height (height 0: no bitmap), `+0x24`
  depth (8, 16 or 32 bits per pixel), `+0x28` pitch (bytes per row),
  `+0x2C` pages, `+0x30` page size (bytes from page to page); writable
  again: `+0x34` work page (where the kernel's text goes), `+0x38` visible
  page (shown from the next frame on). The kernel restores read-only ones
  that are written, and a page number with no page. `+0x100`: the palette,
  256 colours as `0x00RRGGBB` for an 8-bit bitmap, starting as the VGA's
  (and FreeBASIC's) default; writing an entry changes that colour on
  screen.
- **Text memory** (`0x00010000`): one 16-byte cell per character, row by
  row: `+0` character code (0-255, code page 437; others show `?`), `+4`
  text colour, `+8` background colour, `+12` reserved (0). Cell (column,
  row) is at `0x00010000 + (row * columns + column) * 16`.
- **Bitmap** (`0xD0000000`): `height` rows of `pitch` bytes, top row
  first; page `n` at `0xD0000000 + n * page size`. A program sets size (8
  to 4096 pixels each way) and depth with `k_gfx_set`, like FreeBASIC's
  `SCREENRES`; it starts at 8x8 pixels per text cell, 32 bits. Pixels: 32
  bits `0x00RRGGBB`, 16 bits RGB565, 8 bits a palette index. The kernel
  scales the bitmap to fill the text area, by a whole factor where it fits
  (320x200 shows 3 times as large on 1280x800), shrinks one larger than
  the screen, and fills the rest with the border. With a display extension
  (QEMU's standard VGA), a `SCREEN` or `SCREENRES` bitmap the card can
  show is a real video mode: it fills the screen, and `0xD0000000` is the
  card's memory, write-combining (docs/display.md).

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
   identity map left, BASIC's memory in place, the framebuffer in place,
   nothing at the device registers, and that the same address in two
   address spaces leads to different memory. Today "BASIC's memory in
   place" means the BASIC area is exactly 64 MiB of working RAM. With
   BASIC's slot (planned) it means: BASIC's code and stack mapped, its
   five working parts empty, nothing mapped below the slot's first page or
   above its last, and the slot's top-level entry the only one BASIC uses.

The lower-half pages are marked user-accessible (BASIC's slot not while a
program runs); the upper half is not, so a program that touches kernel memory gets
`?ILLEGAL ADDRESS ERROR`.
