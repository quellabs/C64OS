# What goes in the kernel

SIXTYFOUR OS is the kernel (the KERNAL, ring 0) plus BASIC. Both are loaded
at start-up and both are always there, like the C64's two ROMs, but only the
KERNAL runs with the CPU's privileges. BASIC is the shell: the READY. prompt
is BASIC's immediate mode. It reaches the machine only through the KERNAL's
jump table (docs/programs.md), the same table native programs (.PRG) use, so
whatever BASIC can do, a program can do too.

## The rule

Code belongs in the KERNAL if at least one of these holds:

1. **It needs ring 0 or touches hardware.** Drivers, interrupts, paging,
   PCI, USB, NVMe, SATA, the keyboard, the timer.
2. **It owns state that is shared, or that outlives a program.** Open files
   and handles, drives, the current directory, memory areas, the screen and
   its mode, the tick counter.
3. **It protects the system.** Checking what programs pass in, loading and
   ending programs, STOP, turning a crash into an error.
4. **It must run while no program runs.** Start-up, panic, the 60 Hz screen
   refresh from screen memory.

Everything else stays out, in particular:

- **Presentation**: formatting, tables, sorting, columns, message wording.
  The KERNAL hands out data; BASIC or a program lays it out.
- **Parsing typed commands.** The KERNAL has no command shell.
- **Computing over memory the program already has**, such as drawing into
  the bitmap: it is mapped into the program, so drawing needs no privilege
  and no ring switch.

## In practice

| In the KERNAL | Outside it |
|---|---|
| `src/arch`, `src/drivers`, `src/fs`; the KERNAL extensions (`src/kxt`, loaded from `\EXTENSIONS`) run in ring 0 with it | BASIC (`src/basic`): the shell |
| memory: pages, heap, the public map | drawing: `src/gfx`, a library linked into BASIC and programs |
| files, drives, programs, the jump table | the tables `@$` and SHOW print, the wedge |
| the screen: text output, cursor, colours, the line editor, the display mode and bitmap size; the twelve screens and switching between them | Turbo Vision (`src/tvision`): windows, dialogs, menus, a library linked into programs |
| sound: the mixer, the General MIDI synthesizer, MIDI and WAV files (`src/drivers/sound`) | |
| start-up banner, panic, self-test | |

The text screen editor (printing, the cursor, READLINE) stays in the KERNAL:
it works on the screen the KERNAL owns, and the C64 kept its screen editor
in the KERNAL ROM too.

Graphics: the KERNAL sets the display mode and the bitmap's size and depth,
and says where the bitmap is and how it is laid out (KERNAL_GFX_MODE,
KERNAL_GFX_SET, KERNAL_GFX_INFO). Plotting, lines, boxes, clearing and
reading pixels are `src/gfx`, run in the program itself; of it the KERNAL
links only what its video driver shares: the pixel formats (`pixels.c`)
and the 8x8 font (`font8x8.c`), which `DRAW STRING` draws with too. BASIC's
own statements' drawing that programs do not need, such as `CIRCLE`, is in
BASIC itself (`src/basic/interpreter`).

If BASIC cannot be loaded, the KERNAL says so and stops; it has no READY.
of its own.

## The jump table

Entries are appended, never moved, once programs other than ours use the
table. Until then an entry that falls outside the rule may still be taken
out.
