# Plan: a Turbo Vision OS for the real C64

Status: plan, not built.

An operating system for the real Commodore 64 whose user interface is
Turbo Vision: a desktop with windows you can move, size, zoom and close,
a menu bar at the top, and dialogs with buttons, input lines, check boxes,
radio buttons and lists. It is written in 6510 machine code and runs in
the VIC-II's text mode, 40 by 25 characters.

The menu bar works as on the Apple Lisa and the Macintosh, not as in
Borland's Turbo Vision: it shows the menus of the window that is active,
and changes when another window becomes active. With no window active it
shows the system's own menus.

The C and BASIC ports in this repo (`src/tvision`, `disk/BASIC/TVISION`,
[docs/tvision.md](tvision.md)) are the reference for how views, groups,
events and commands behave. The C64 version keeps that design and cuts
everything a 1 MHz machine with 64 KiB cannot afford. Nothing of the C
code is translated line by line: the data layouts and the drawing are
designed for the 6510 from the start.

## An earlier attempt, and what it teaches

[quellabs/c64](https://github.com/quellabs/c64) was a graphical system
for the C64 in hires bitmap mode, written in Signalize, a language of
our own with a compiler in PHP. It was given up because it was too slow,
and the compiler is not continued: making it generate tight 6510 code
proved very hard. This plan is written in assembly for that reason.

**Why it was slow:** every pixel went through `plot_pixel`, which checked
16-bit bounds, loaded its window's record, tested the point against each
of up to eight occlusion rectangles with `PtInRect`, and then jumped
through a callback to plot it, into an 8,000-byte bitmap. A window's
worth of pixels is tens of thousands of such calls. This plan avoids
each part of that:

- text mode: 1,000 cells instead of 64,000 pixels, a character one byte;
- clipping a row once against the views in front, as `writeView` does,
  and copying the visible runs whole, instead of testing every point;
- 8-bit coordinates: 40 by 25 fits in a byte.

**What is borrowed from it:**

- **The 1351 mouse driver** (`mouse_driver`), the basis of `1351.KXT`
  (step 3). Its decoding is right and works well: the difference of two
  pot readings modulo 128, the noise bit dropped, a step of -1 ignored as
  jitter, and acceleration above a threshold. What changes:
  - it becomes the extension's `interrupt` entry instead of chaining
    through `$0314`, which is gone with the KERNAL;
  - the sprite pointer moves from `$83F8` (VIC bank 2) to `$C3F8`;
  - the position stays in pixels, for a smooth pointer, but events carry
    cells (`x/8`, `y/8`), and moves and buttons go into the event queue
    instead of only moving the sprite;
  - two fixes: the button routine writes `$FF` to `$DC02`, which is
    port A's direction register, not port B's as its comment says; and
    the SID reads the paddle lines of the port that CIA 1's port A bits
    6 and 7 select, which the keyboard scan also writes. So the IRQ
    selects the mouse's port, reads `$D419` and `$D41A`, and only then
    scans the keyboard, and the port stays selected for the 512 cycles
    the SID needs to read it again.
- **The keyboard scan** (`keyboard_driver`) as a starting point (step 1):
  the table-driven scan of the 8 by 8 matrix, the shift test and the
  table of special keys. It needs more than it has: several keys at once
  and key-up events, auto-repeat, C= as a modifier, and screen codes in
  place of ISO-8859-15.
- **The rectangle routines** (`IntersectRect`, `UnionRect`, `PtInRect`,
  `IsRectEmpty`, `InflateRect`, `MoveRect`), whose logic is Turbo
  Vision's `TRect` (`intersect`, `union`, `contains`, `grow`, `move`).
  Rewritten for signed 8-bit coordinates (step 2), as windows may hang
  over the screen's edge, they become much smaller and faster.
- **Small pieces:** `detect_video_standard` for PAL and NTSC (step 8),
  `disable_basic_rom`, and the virtual registers `r0` to `r3` in zero
  page, the same idea as this plan's calling convention.

**Not borrowed:** the bitmap graphics library and the occlusion lists
(bitmap machinery that text mode does not need), and the fixed array of
four windows (Turbo Vision's linked views have no such limit).

## The machine, and what follows from it

- **The CPU:** a 6510 at about 1 MHz (985 kHz PAL, 1.02 MHz NTSC); 19,656
  cycles a PAL frame. Three 8-bit registers, a 256-byte stack, 16-bit
  pointers only in zero page. Every routine has a cycle budget.
- **Memory:** 64 KiB of RAM, with the BASIC ROM, the KERNAL ROM, the
  character ROM and the I/O chips banked over parts of it (`$01`). The
  system banks out both BASIC and the KERNAL, and keeps only the I/O
  chips in (`$01` = `$35`). It brings its own disk routines, keyboard
  scan and interrupt vectors.
- **The screen:** 1,000 bytes of screen codes, and 1,000 colour nibbles in
  colour RAM at `$D800`, which cannot move. In standard text mode each cell
  has its own **ink** colour, but the **paper** (`$D021`) is one colour for
  the whole screen. That is the biggest difference from Turbo Vision, which
  gives every cell a background of its own (see "Colours").
- **The character set:** 256 screen codes; codes 128 to 255 are drawn
  reversed by convention, so there are 128 shapes. A character set of our
  own (2 KiB) holds the frames, scroll bars, check marks and desktop
  pattern that PETSCII lacks.
- **The mouse pointer:** a hardware sprite. Moving it draws nothing.
- **Input:** the keyboard matrix through CIA 1, the 1351 mouse through the
  SID's pot registers, or a joystick in port 2 moving the pointer (the
  pointing devices through extensions, below).
- **Disks:** the 1541 and its kin on the serial bus: slow, so programs and
  resources are loaded seldom and kept small.

## Colours: one paper colour, ink or reversed per cell

In text mode a cell can be either:

- **normal:** ink colour C (from colour RAM) on the paper colour P; or
- **reversed:** the same shape with bit 7 of its screen code set, drawn in
  the paper colour P on a field of colour C.

So every cell shows P and one other colour C, in either order. Turbo
Vision's classic theme (white on blue windows on a grey desktop, black on
grey menus) cannot be shown that way. The theme is the C64's own
start-up colours (decision of step 0):

- paper **blue**, border light blue; window contents light blue on blue,
  white for what stands out;
- the menu bar blue on light blue (reversed, C light blue), a chosen menu
  item blue on white (reversed, C white);
- an active window's title bar blue on white (reversed, C white), an
  inactive one light blue on blue;
- buttons blue on light blue (reversed), the default one blue on white;
  a selected item in a list reversed the same way;
- the desktop a pattern in light blue on blue.

A theme is a table of colour C and normal or reversed for each kind of
cell (frame active, frame inactive, menu, menu chosen, button, button
default, input line, selected list item, shadow, ...). Turbo Vision's palette
chains (each view mapping its colours onto its owner's) are dropped: a
view takes its kinds of cell straight from the theme.

### Drop shadows

Windows, dialogs and menu boxes keep Turbo Vision's drop shadow, one
column right of the view and one row below it, offset by one (`sfShadow`).
On an 80-column screen Turbo Vision uses two columns, because its cells
are twice as tall as wide; the C64's cells are square, so one column looks
the same.

A shadow cannot darken a cell's background, because the background is
the shared paper colour, and making only the ink darker would leave a
shadow over plain paper (a space) invisible. So a cell in a shadow is
drawn **reversed, in the theme's shadow colour (black)**, keeping its
shape:

- a normal cell (ink C on paper) becomes its shape in paper colour on a
  black field: text under a shadow stays readable, blue on black, and
  empty paper becomes solid black;
- a reversed cell (paper on C) keeps its shape, on black instead of C.

Shadows are drawn the way Turbo Vision 1.0 drew them, while cutting a row
against the views in front: where a view in front covers the row with
its body, nothing is written; where it covers it only with its shadow,
the row's cells are written with the shadow's rule above. A shadow is part
of its view's place when the view is marked for drawing again
(`tv_mark_view` takes the shadow in, as in the C port).

Extended colour mode (four papers, but only 64 shapes) and the multicolour
modes (4 by 8 pixel characters) were considered and dropped: too few
shapes, or too few columns.

## What stays from Turbo Vision

- **Views and groups:** a view has a place and size in its owner, state
  flags, options and an event mask; a group holds views in front-to-back
  order; the current view of each group, focus, and selecting a view by
  click or key.
- **Events:** key, mouse down, mouse up, mouse move (while a button is
  held), mouse auto-repeat, command, broadcast; positional events to the
  view under the mouse, focused ones down the chain of current views, and
  the pre- and post-process phases for menus and default buttons.
- **Commands:** 8-bit command numbers, a command set that enables and
  disables them (32 bytes), and `cmCommandSetChanged`.
- **Modal views:** `execView` runs a dialog until a view ends it with a
  command.
- **The desktop and windows:** a frame with a title, window number, close
  box and zoom box; moving by dragging the title or with the keyboard;
  sizing by dragging the corner; zooming; closing; the next and previous
  window; ALT+number becomes C=+number.
- **Menus:** the menu bar, pull-down menu boxes, submenus one level deep,
  shortcut letters, keys shown beside items, separator lines, disabled
  items.
- **Controls:** button (with default button), static text, label (which
  selects its control), input line (with scrolling within its width),
  check boxes, radio buttons, scroll bar, list viewer and list box, and a
  message box.
- **Drawing only what changed,** in up to four parts of the screen, as
  the C port does now (`tv_mark_dirty`), and not drawing views hidden
  behind one that covers the part.
- **Drop shadows** under windows, dialogs and menu boxes (see "Drop
  shadows" above).

## What goes, or changes

- **The menu bar follows the active window** (below). Turbo Vision's one
  menu for the whole program, with commands disabled where they do not
  apply, goes.
- **The status line** goes. Its keys move into the menus, as on the Mac;
  25 rows are too few to give one away. A window or the shell may still
  show a line of its own.
- **Palettes** go (see "Colours").
- **Streams, resources, collections, validators, history lists, the help
  system, `TOutline`, `TColorDialog`, `TEditor` in the core** go. A small
  text editor can be an application.
- **The file dialog** becomes a simple one for a disk drive's directory:
  one list of names (16 characters), the drive number, and an input line.
- **Writing to the screen:** the C port paints into a screen buffer and
  copies it out. On the C64 that would cost 2 KiB and a copy. Borland's
  Turbo Vision 1.0 wrote straight into video memory instead, cutting each
  row against the views in front (`TView::writeView`): no buffer, no
  drawing over a cell twice, so no flicker. The C64 version does that.
- **Moving a window** draws only its outline while the mouse button is
  held, as the Mac did, and moves the window when it is let go. The cells
  under the outline are saved first and put back (a frame's border is
  2 × (w + h) cells). With the keyboard, a step moves the window at once.
  The outline has no shadow; the window gets its shadow back where it is
  let go.
- **Menus save what is under them:** a pull-down menu saves the cells it
  and its shadow cover (characters and colours, at most a few hundred
  bytes) and puts
  them back when it closes, so the windows under it are not drawn again.
  Everything else is redrawn, not saved.
- **Coordinates and sizes** are bytes: x and y signed (a window may hang
  off the screen), width and height unsigned.

## The menu bar, Lisa and Mac style

- At the left is always the **system menu**, a ≡ shape: About, the
  applications that are running (choosing one brings its frontmost window
  forward), and Quit for the active window's application.
- After it come the menus of the **active window**. A window carries a
  pointer to its menu list; an application gives its windows menus when
  it makes them, and windows of one application may share a list.
- **When another window becomes active** (`cmReceivedFocus` reaching the
  desktop), the menu bar takes that window's menus and draws itself
  again: one row, 40 cells. With no window active it shows the shell's
  menus (File, View, Special, in the Finder's manner).
- **A menu command goes to the active window first,** down its chain of
  current views, then to the desktop and the system, as Turbo Vision's
  focused events do. A window with no handler for it lets it pass on.
- **Commands are enabled per window:** each window's command set is the
  one in force while it is active, so a menu shows Cut and Paste greyed in
  one window and not in another without the application doing anything
  when focus moves.
- **Mouse:** press on a title and drag down to an item and let go, as on
  the Mac; or click a title and click an item, as in Turbo Vision. Both
  work.
- **Keyboard, Mac style** (decision of step 0): F1 opens the menu bar
  (Turbo Vision's F10); the cursor keys and RETURN choose; C=+letter is
  an item's shortcut, as the Command key was on the Mac; RUN/STOP closes
  a menu or cancels a dialog, as ESC does in Turbo Vision.

The system's own actions are C= shortcuts shown in its menus, as on the
Mac, and F2 to F8 are left to applications:

| Keys | What |
|---|---|
| F1 | the menu bar |
| C=+W | close the window |
| C=+Q | quit the active window's application |
| C=+M | zoom |
| C=+← | next window (the Mac's Command+\`, on the key in the same place); C=+SHIFT+← previous |
| C=+number | window number 1 to 9 |
| ← and SHIFT+← | next and previous control in a dialog (the C64 has no TAB key) |
| RUN/STOP | cancel: close a menu, a dialog's Cancel |

Moving and sizing a window with the keys is an item in the system menu.
As ← moves between controls, an input line takes the underscore as
SHIFT+minus, which the keyboard table maps to it.

## Memory

With BASIC and the KERNAL banked out, all of the RAM is the system's
except where the I/O chips sit. The VIC-II sees one 16 KiB bank; the
system puts the screen and its character set in bank 3:

| Address | What |
|---|---|
| `$0002`–`$00FF` | zero page, all the system's: its pointers and registers |
| `$0100`–`$01FF` | the stack |
| `$0200`–`$03FF` | the event queue, the mouse, the system's variables (the KERNAL's work area is free) |
| `$0400`–`$4DFF` | the system, first part: 18.5 KiB (the old screen at `$0400` is free, as the screen moves to bank 3) |
| `$4E00`–`$BFFF` | extensions and applications, in pages: 28.5 KiB |
| `$C000`–`$C3E7` | screen RAM (sprite pointers at `$C3F8`) |
| `$C400`–`$C7FF` | the mouse pointer's sprite (64 bytes), the system's buffers |
| `$C800`–`$CFFF` | the character set |
| `$D000`–`$DFFF` | I/O and colour RAM; under them 4 KiB of the system's data (below) |
| `$E000`–`$FFF9` | the system, second part: 8 KiB of code, where the KERNAL ROM was |
| `$FFFA`–`$FFFF` | the NMI, reset and IRQ vectors, now in RAM: the system's own |

**The RAM under the I/O chips** can only be reached with the chips banked
out (`$01` = `$34`), with interrupts off for the moment, as the
interrupt handler needs the chips. So it holds data the system copies in
and out now and then, never code and nothing the interrupt touches:

- the save-under for menu boxes and their shadows, and for the outline
  while a window is dragged;
- the page table and the list of running applications;
- the snapshots of swapped-out applications' windows that are on the
  screen, while the REU is busy (step 9);
- a cache of the last directory read from each drive.

The second part of the system, at `$E000`, is code like the first; the
VIC-II's bank 3 covers it too, but the VIC only shows what its registers
point at, so that costs nothing. The program that starts the system is
loaded at `$0801` by the KERNAL, still banked in then, loads the rest,
writes the second part into the RAM under the KERNAL ROM (writes go to
the RAM even while the ROM is in), sets the vectors and banks the ROMs
out.

The area from `$4E00` is handed out in 256-byte pages, each marked with
the extension or application it belongs to (a table of 114 bytes).
Extensions take theirs at start and keep them. Within its pages an application has
three kinds of memory:

- **Its code**, with its class tables and constant data, in pages of
  its own, which the system may move after loading (see *Applications*).
- **Fixed blocks** for its views and its variables, which point at each
  other (owner, next, previous) and so must stay where they are: first
  fit with a 2-byte header, as a plain heap.
- **Handles** for its data, as on the first Macintosh: the application
  keeps a handle, the address of a *master pointer* the system keeps, and
  reaches the block through it. So the system may **move** a block, to
  close the gaps that loading and quitting applications leave, and
  change only the master pointer. A block may also be **purgeable**: the
  system may throw it away when memory runs short and set its master
  pointer to 0, and the application loads or builds it again when it
  needs it (a resource, a menu list, a directory listing, a cached file).
  The first Macintosh, with 128 KiB, managed its memory this way.
- **The rule that comes with handles:** while an application works with a
  block's address, the block must not move. It **locks** the handle
  (a flag in the master pointer's entry) for as long as it uses the
  address, and unlocks it after. The system moves and purges blocks only
  inside its own calls that allocate, never in the middle of an
  application's code, so a handler that makes no such call between
  reading the master pointer and using it needs no lock.
- Master pointers sit in a table of the application's own (2 bytes each
  and a byte of flags), so a handle stays valid as long as the
  application runs.

**Size budget for the system,** to be measured after every step:

| Part | Budget |
|---|---|
| start-up, IRQ, NMI and reset vectors, banking, theme | 1 KiB |
| drawing: writing rows, cutting against views in front, shadows, dirty parts | 3 KiB |
| views, groups, events, commands, focus, modal views | 3.5 KiB |
| keyboard, the pointer sprite | 1 KiB |
| extensions: loading, tags, matching drives, requests and their pieces, the interrupt chain, files and devices through them | 1.5 KiB |
| desktop, windows, frame, moving and sizing | 2.5 KiB |
| menu bar and menu boxes | 2.5 KiB |
| controls: button, labels, input line, clusters, scroll bar, list | 4 KiB |
| message box, file dialog | 1.5 KiB |
| heap, strings, jump table | 1 KiB |
| handles: moving, locking and purging blocks | 1 KiB |
| applications: pages, loading, relocating and moving code, the list, quitting | 2 KiB |
| the shell: directory window, starting applications | 2 KiB |
| **total** | **26.5 KiB** |

Extensions are not in this table: they are loaded into the pages from
`$4E00`, and only the ones the machine needs. The usual set, the standard
serial bus extension and a 1351 mouse, takes about 2 KiB. Swapping to a RAM
Expansion Unit (step 9, about 1 KiB) is loaded the same way, only when an
REU is there.

## Objects in machine code

- **A view** is a record: a pointer to its class's table (2 bytes), owner,
  next and previous view (2 each, so a group can be walked from back to
  front without a stack array), origin and size (4), state, options and
  event mask (1 each), the cursor (2), help or command data (2): about 20
  bytes. A class's own fields follow, as the C port's structs extend
  their base's.
- **A class's table** has the entry points `draw`, `handleEvent`,
  `setState`, `changeBounds`, `valid` and `shutdown`, with the base
  class's entries copied in where a class does not override them. A call
  reads the entry with `LDA (class),Y` into a zero-page vector and jumps
  through it with `JMP (vector)` (the 6510 has no indexed indirect jump;
  the vector must not lie across a page boundary, `$xxFF`).
- **Calling convention:** the view being worked on in a zero-page pointer
  (`self`), the event in a fixed zero-page record, small arguments in A,
  X and Y. Every routine says in its header which registers and zero-page
  bytes it changes.
- **The jump table:** applications call the system through a table at a
  fixed address (`$0400` onwards: `JMP` entries), as the KERNAL does at
  `$FFxx`, so the system can change without breaking them.

## Applications

Several applications run at once, with their windows side by side on one
desktop.

- **Running together through the event loop.** Turbo Vision is driven by
  events: an application is its windows, their views and their handlers,
  and the system's one event loop calls whichever view an event is for.
  So running several at once needs no task switching, no second stack and
  no timer taking the CPU away: each handler does its work and returns.
  Work that takes long (copying a file, sorting a list) is done in pieces,
  a piece each time the system is idle (Turbo Vision's `idle`), so the
  other applications keep going.
- **Every window belongs to an application:** a byte in the window record
  says which. Quitting an application asks its windows whether they may
  close (`valid(cmQuit)`, for unsaved work), closes them, and frees every
  page marked with its number.
- **Loading anywhere:** the free pages differ from one load to the next,
  so applications are relocatable. ld65 writes them in the o65 format
  (code with a table of the addresses in it), and the loader puts each
  part on a page boundary and fixes the addresses as it loads.
- **Moving after loading,** within limits, as the Macintosh moved its
  applications' code segments while their globals stayed put. The system
  keeps an application's relocation table (in a purgeable block: if it is
  thrown away, it is read again from the file), so it can move the
  application's **code** to other pages and fix its addresses again:
  - addresses inside the code and its class tables are in the table;
  - the class pointer in each of its views, and the routines it gave the
    system (its `idle`, its entry points), the system knows of and fixes;
  - the rule for application writers: no address of its own code is
    kept in its variables. It names actions by command numbers and
    behaviour by class tables, as Turbo Vision already does.

  Its **views and variables** do not move: the system cannot tell which
  of their bytes are addresses. They are usually the smaller part, and
  its **data in handles** moves anyway.
- **When code moves:** only between events, when none of the
  application's code is running or on the stack (not while it has a
  modal dialog open). The system moves code to close gaps when an
  application quits, so a large one still finds room; and with an REU,
  code coming back from it goes to whatever pages are free (below).
- **An application file** starts with a header: its name, the jump table
  version it needs, its sizes, and two entry points: `init` (make its
  windows and menus) and `quit`.
- **Zero page:** an application uses the system's scratch bytes only
  inside a handler. Nothing of its own lives in zero page between events,
  so no zero page is saved or swapped.
- **Switching:** clicking any window of an application, the window keys,
  or the system menu's list of running applications; the menu bar follows
  the window that becomes active.
- **Modal dialogs** stop every application while they are open, as on the
  first Macintosh: `execView` runs a second event loop on the one stack.
  Dialogs that stop only their own window (the Mac's later sheets) are a
  possible later addition.
- **Small programs** (calculator, notepad, clock, key caps) are
  applications like any other; there is no separate kind of desk
  accessory.
- **The shell** is an application that is always running: a window per
  disk drive with the directory as a list, double click or RETURN to start
  a program, and menus to format, rename, delete and copy.
- **No protection:** the 6510 cannot keep an application out of another's
  memory or the system's. RUN/STOP+RESTORE (the NMI) is the way out of a
  hung or broken application: the system ends the active window's
  application, frees its windows and pages, and draws the screen again,
  as CTRL+ESC ends a program on SIXTYFOUR OS.
- **How many fit** depends on their size: 28.5 KiB, less about 2 KiB of
  extensions, holds the shell's data, an editor of 8 KiB and a few small
  tools of 1 to 2 KiB. Purgeable blocks stretch that; with an REU,
  applications that are not in use make room (below).

## KERNAL extensions

The hardware around a C64 varies: a 1351 mouse or a joystick, a 1541, an
SD2IEC or a CMD hard drive, an REU or a GeoRAM, a real-time clock, an
RS-232 cartridge. The support for each is an **extension**, a `.KXT`
file, designed as SIXTYFOUR OS's are (`docs/extensions.md`): from the
Amiga a tag in the file, a table of entry points into the system and
requests answered when done; from macOS's kexts matching each extension
to the hardware it is for. Only the parts the 6510 cannot afford, or the
C64 has no use for, change.

### Built in and loaded

As Kickstart kept its ROM modules, the system keeps what must work when
loading fails: the keyboard (needed for RUN/STOP+RESTORE, and Turbo
Vision works by keyboard alone), the VIC-II screen (the only one there
is) and the error screen. Everything else is an extension.

The starting program loads the extensions, while the C64's KERNAL is
still banked in, with the KERNAL's own `LOAD`: every `.KXT` file on the
boot disk (USR files, `1351.KXT`), or in its `EXTENSIONS` folder on a
drive with folders (CMD, SD2IEC). So no disk extension is needed to load
the disk extensions, as SIXTYFOUR OS's UEFI loader hands over its
extensions. There is no list to keep: what is there is loaded, and
matching and `probe` decide what serves what. A file it refuses is named
on the start-up screen (`?CANNOT LOAD 1351.KXT: NO TAG`); with no storage
extension at all it says so and stays in BASIC, as nothing could be
loaded after the KERNAL is gone.

Two files with the same name in their tags are one extension: the higher
version is kept.

### The extension file

Built and relocated like an application (o65), into pages of its own
from `$4E00`. It starts with its **tag** (the Amiga's RomTag), about 24
bytes:

| Field | Size | What |
|---|---|---|
| magic | 4 | `C64X` |
| api | 1 | the version of the system's table it was built for |
| priority | 1 | breaks ties between equal matches |
| kind | 1 | pointer, storage, memory expansion, clock, printer, serial |
| version, revision | 2 | |
| name | 2 | address of the name (`1351`) |
| matches | 2 | address of what it is for, for storage (below); 0 for the others |
| `probe` | 2 | is its hardware there? may be 0 |
| `start` | 2 | take the device |
| `stop` | 2 | let it go (not called until unloading comes) |
| `begin_io` | 2 | a request (below); 0 for one no one sends requests to |
| `idle` | 2 | a piece of a request's work, when the system is idle; may be 0 |
| `interrupt` | 2 | called from the IRQ each frame, or the NMI; may be 0 |

Applications start with the same magic and layout, kind *application*,
so one loader reads both.

### Matching

The C64 has no PCI or USB to walk, and cartridges do not say what they
are, so matching works where the hardware can answer:

- **Drives say what they are.** At start the system asks each device from
  8 to 15 for its start-up message on the command channel (after `UI`, a
  warm reset: `73,CBM DOS V2.6 1541,00,00`, and an SD2IEC's or a CMD
  drive's own). A storage extension's matches are texts to find in it
  (`1541`, `SD2IEC`, `CMD HD`), or none for "any drive". The most
  specific match takes the device, then the higher priority, then the
  higher version: an SD2IEC extension with a fast protocol takes device
  10 from the standard serial bus extension, which matches any drive
  and so serves the rest. `probe` may still decline (a fast protocol that
  finds a firmware it does not know), and the next match gets it.
- **Everything else is probed.** A pointer, memory expansion, clock or
  serial extension's `probe` looks for its own hardware: the REU's
  registers at `$DF00`, a SwiftLink at `$DE00`, the 1351 on the SID's pot
  lines. The first that finds it, by priority, gets it.

A device's identity is its device number for drives, its kind and
address for the rest; a later `SHOW DEVICES` window in the shell lists
each with the extension that took it.

### The system's table

SIXTYFOUR OS hands an extension a pointer to its table at `start`, as
the Amiga's `SysBase`. On the 6510 every call through a handed-over
pointer costs an indirect jump through zero page, and the system sits at
a fixed address anyway, so here the table is the jump table at `$0400`
that applications use, with a part of its own for extensions: allocating
pages, adding a device (a drive, a pointer), pushing pointer moves and
buttons into the event queue, replying to a request. The `api` in the
tag says which version an extension needs; entries are only ever added
at the end, and the system refuses an extension built for a version it
does not have.

### Requests

The system reaches an extension's code only through its tag. To have it
do something it fills in a **request** (the Amiga's IORequest), about 17
bytes, and calls `begin_io` with its address in A and X:

| Field | Size | What |
|---|---|---|
| device, unit | 2 | the device it is for, and which part of it |
| command | 1 | open, read, write, close, directory, drive command, and the kind's own |
| error | 1 | set by the extension |
| position | 4 | as the command says |
| length, actual | 4 | how much to do, how much was done |
| data | 2 | where the data is or goes (a name, for open) |
| done | 1 | set by the extension when it replies |
| reply to | 2 | the view to tell when done, or 0 |

The extension either does the work at once and replies, or starts it
and does it **in pieces**, in its `idle`, each piece bounded in time
(about a frame), and replies when the last is done. A reply is a Turbo
Vision event: `cmIoDone` sent to the view the request names, with the
request's address. So an application that loads a file sends the
request, goes back to the event loop and gets an event when the file is
there, and every other window keeps working meanwhile. An application
that needs the result at once calls `do_io`, which waits, but runs the
pieces and keeps the pointer moving while it does.

This matters most on the C64's slowest part: the standard serial bus
moves about 400 bytes a second, a few bytes per frame. Loading does not
get faster this way, but the machine stops standing still for it.

Requests carry everything the extension needs. An extension never calls
another's code: a fast protocol's extension that needs the standard
protocol for part of its work (sending the drive its code) sends that
extension requests.

### What else holds

- **Extensions never move and are never swapped out:** they run in the
  interrupt, which cannot wait for them to come back.
- **Interrupts:** the system's IRQ handler calls each extension's
  `interrupt` that has one, in a chain (the pointer extension reads the
  mouse each frame); the NMI goes to a serial extension first, then to
  RUN/STOP+RESTORE.
- **Device independence:** applications reach files and devices through
  the jump table by device number, never an extension. Whichever
  extension took the device does the work, so an application loads as
  well from a 1541 as from an SD2IEC with a fast protocol, without
  knowing.
- **Loading and unloading while running,** from the shell, is a later
  step: `stop` lets the device go and the pages are freed; loading is
  what start does, followed by matching for the devices no one took.
## Memory beyond 64 KiB

The 6510 has no memory management unit: no page tables and no page
faults. Code that touches an address whose contents are not there is not
stopped; it reads whatever is there. So there is no virtual memory in the
PC sense, paged in when touched. The system can only move memory in and
out itself, at moments it chooses. And a disk is far too slow to page to:
the 1541 moves about 400 bytes a second with the standard protocol and 5 to 10
KiB with a fast loader, so swapping an application of 8 KiB would take
seconds to tens of seconds.

**A RAM Expansion Unit** is fast enough. The 1764 and 1750 (256 and 512
KiB), and today's cartridges and their emulations of up to 16 MiB, copy
by DMA at about a byte a cycle, 1 MB a second: 8 KiB in about 8 ms, under
a frame. With one, the system swaps **whole applications**:

- **Out:** when memory is short, an application none of whose windows is
  active is copied to the REU, with its pages and its handles' blocks,
  and its pages become free. The one least recently active goes first.
  An application whose header says it must keep running (a clock, a
  terminal) is never swapped out.
- **Coming back:** its code goes to whatever pages are free and is moved
  there with its relocation table (see *Applications*). Its views and
  variables must come back to the very pages they were in, as their
  addresses are kept in them; whoever holds those pages then has its
  code moved aside, or is swapped out itself. The page table knows who is
  where.
- **Its windows stay on the screen:** a swapped-out application's code is
  not there to draw its windows when they are uncovered. So when it goes
  out, the system keeps a snapshot of its windows' cells (screen codes
  and colours: 400 bytes for a window of 20 by 10) in the REU, and draws
  those windows from the snapshot while it is out, without calling it.
  Text mode is what makes this cheap.
- **Suspended while out:** it gets no events and no idle time. A click on
  one of its windows, the window keys or the system menu bring it back
  (a few milliseconds) and then hand it the event.
- **Purgeable blocks first:** before swapping anyone out, the system
  throws away purgeable blocks, which costs nothing to bring back but a
  reload.

**Without an REU** the system works as described in the sections before:
loading an application with too little memory says so in a message box.

**Disks as backing store** only make sense for devices that are RAM, or
nearly: a RAMLink, a CMD RAMDrive, or an SD2IEC with a fast loader. The
swapping code reads and writes through one small set of routines, so such
a device can take the REU's place later.

**Direct use of the REU:** the jump table also has calls to copy a block
between an application's memory and the REU, so an application can keep
large data there (a long text, a big list) and bring in only the part it
shows, whether swapping is on or not.

## Tools and tests

- **Assembler:** ca65 and ld65 from the cc65 suite: segments, macros,
  object files and a linker file that places the segments by the table
  above.
- **The emulator:** VICE (`x64sc`), started by a build script with the
  disk image; its remote monitor gives screenshots and memory dumps for
  tests, as `tools/qemu-test.py` does for SIXTYFOUR OS.
- **Unit tests** of logic that does not touch the hardware (rectangles,
  cutting rows, dirty parts, menu lists, the command set, the heap) run
  under `sim65` from cc65, on the PC.
- **Disk images:** `c1541` from VICE builds the `.d64`.
- **Real hardware:** a C64 with a 1541 or SD2IEC and a 1351 mouse, from
  step 8; PAL and NTSC.

## Step 0: decisions

Made on 2026-12-18:

1. **The repo:** its own, apart from SIXTYFOUR OS; it shares only the
   design. Its name is chosen when it is made.
2. **The look:** blue paper, the C64's start-up colours (above), not a
   white Lisa and Mac paper.
3. **The keys:** Mac style (above): F1 the menu bar, the system's actions
   as C= shortcuts, F2 to F8 free for applications, RUN/STOP as cancel.
4. **The assembler:** ca65 and ld65 (not 64tass).
5. **Relocation:** the o65 format from ld65 (not the page trick).
6. **The REU:** last, step 9 after real hardware in step 8.
7. **The first extensions:** the standard serial bus, the 1351 and the
   joystick; fast protocols, CMD drives, GeoRAM, clocks and serial ports
   later.

## Step 1: the skeleton

- The build script, the linker file, a `.d64` with an autostarting
  program, VICE started on it.
- Start-up: the starting program at `$0801` loads the system, puts its
  second part under the KERNAL ROM, sets the IRQ, NMI and reset vectors
  at `$FFFA` and banks BASIC and the KERNAL out; VIC bank 3, screen at
  `$C000`, the character set copied to `$C800`, the theme's paper and
  border, an IRQ on the raster that reads the mouse and then scans the
  keyboard (our own scan, built from quellabs/c64's, with C= and SHIFT,
  several keys, key-up and auto-repeat).
- Until step 7 the system is loaded whole by the starting program and
  needs no disk routines of its own; the pointer extensions are linked into
  it at fixed addresses, but called through their tags as later.
- The character set: 128 shapes (ASCII letters and digits, punctuation,
  single and double frame lines, scroll bar parts, check and radio marks,
  close and zoom boxes, ≡, the desktop pattern).
- `sim65` running a first unit test.

## Step 2: drawing

- The rectangle routines in signed 8-bit coordinates, from quellabs/c64's.
- Writing a row of cells (screen codes with reversal, and colours) into a
  view, cut to the view, its owners and the screen.
- Cutting a row against the views in front, as `TView::writeView` does:
  only the parts of the row no view in front covers are written, and the
  parts only a shadow covers are written with the shadow's rule.
- Dirty parts (up to four, merged as in the C port) and redrawing them.
- Tests: in `sim65` the cutting and the parts; in VICE screenshots of
  overlapping views.

## Step 3: views, groups and events

- The view record, the class tables, insert and remove, front to back
  order, `makeFirst`, current view and focus, `select`.
- The event queue filled by the IRQ: keys (with C= and SHIFT), mouse
  buttons and moves in cells; auto-repeat of a held button.
- Positional and focused events, the phases, broadcasts, commands, the
  command set, modal views.
- The pointer sprite following the mouse or the joystick: the 1351
  extension from quellabs/c64's mouse driver, with the two fixes above.

## Step 4: the desktop and windows

- The desktop and its pattern; windows with frame, title, number, close
  and zoom boxes, active and inactive frames.
- Moving by the title (outline while dragging) and with the keys; sizing
  by the corner and with the keys; zoom; close; next and previous window.

## Step 5: the menu bar

- Menu lists and menu boxes, saving and restoring what is under a box.
- The bar showing the active window's menus, changing with focus; the
  system menu.
- Mouse: drag through a menu and let go, or click and click; keyboard: F1,
  the cursor keys, RETURN, C=+letter shortcuts, RUN/STOP.
- A window's own command set, in force while it is active.

## Step 6: dialogs and controls

- Dialog, button and default button, static text, label, input line,
  check boxes, radio buttons, scroll bar, list viewer and list box,
  message box; ← and SHIFT+← between controls, shortcut letters.
- A test application with one of each, in VICE.

## Step 7: the shell and applications

- Extensions as files: the tag, loading every `.KXT` at start, matching
  drives by their start-up message and probing the rest, the interrupt
  chain; the pointer extensions taken out of the system into files.
- Requests: `begin_io`, `do_io`, work in pieces in `idle`, replies as
  `cmIoDone` events.
- The standard serial bus storage extension, in place of the KERNAL's disk
  routines: talk, listen, sending and receiving bytes with EOI through
  CIA 2, opening, reading, writing and closing files, reading a
  directory, drive commands and their status, all as requests, in
  pieces. Files and devices in the jump table, through it. Tested on the 1541 in VICE with true drive
  emulation, which runs the drive's own ROM.
- The page table, an application's fixed blocks and handles (moving,
  locking, purging), loading and relocating an application file, the
  list of running applications, quitting one, and RUN/STOP+RESTORE
  ending the active one.
- Moving an application's code: keeping its relocation table, fixing its
  views' class pointers and its entry points, closing gaps when one
  quits.
- Unit tests in `sim65` of the page table, the handles (moving blocks to
  close gaps, purging, locked blocks staying put) and moving code.
- The shell: the directory window for each drive, starting a program.
- The jump table, documented for application writers, and two example
  applications running at once (a notepad and a calculator).
- The file dialog.

## Step 8: real hardware

- The 1351 in proportional mode and the joystick; NTSC timing; the 1541,
  1571, 1581 and SD2IEC; a stock C64 and a C64C.
- The size budget checked against the table; what is over is cut or
  made optional.

## Step 9: the REU

- Finding an REU (1700, 1764, 1750, and the larger ones of today's
  cartridges) and its size.
- The REU as a memory expansion extension (GeoRAM later, through the same
  interface); copying blocks to and from it, for the jump table.
- Swapping applications out and back (code to any free pages, views and
  variables to their own), the window snapshots, and suspending; the
  header flag that keeps an application in memory.
- Tests in VICE (which emulates REUs of every size): more applications
  started than fit, switching between them, a swapped-out window
  uncovered and drawn from its snapshot.

## Risks

- **Size.** 26.5 KiB for the system is tight for this much. Each step
  measures its part against the budget; menus and controls are where it
  is most likely to run over, and the file dialog is the first to become
  optional. Every KiB the system takes is one the applications lose.
- **Applications that do not share.** A handler that loops for long, or
  waits for a key itself, stops every other application, and one that
  writes where it should not can break them all. The jump table
  documentation says how to work in pieces, and RUN/STOP+RESTORE is the
  way out.
- **Memory running out** with several applications loaded: loading checks
  for enough free pages first and says so in a message box, and a heap
  that cannot grow fails the allocation, which the application must
  handle.
- **Handles used wrongly.** An application that keeps a block's address
  across a call that allocates, without locking it, works until the day
  the block moves. Debug builds of the system can move every unlocked
  block on every allocation, so such a mistake shows at once, as Apple's
  developer tools did on the Mac.
- **Code addresses kept in variables.** An application that keeps the
  address of one of its routines in a variable breaks when its code
  moves. Debug builds can move every application's code between every
  two events, so the mistake shows at once, as with handles.
- **Extensions break everything.** An extension runs in the interrupt
  with no protection; a bad one hangs the machine, and RUN/STOP+RESTORE
  cannot help when the interrupt itself is stuck. Extensions are few and
  come with the system or are tested against it; SHIFT held at start
  loads only the standard serial bus extension.
- **Drives that do not say what they are,** or say it differently by
  firmware: the matches of a fast protocol's extension name what it was
  tested with, and anything else falls to the standard serial bus
  extension, which works with every drive.
- **Snapshots go stale:** a swapped-out application's window shows what
  it showed when it went out. A window whose contents change by
  themselves (a clock) belongs to an application that must stay in
  memory, which its header says.
- **Speed.** Cutting rows against views in front costs time per row; with
  many overlapping windows a full redraw can take several frames. Dirty
  parts, outline dragging and saving under menus keep the common cases
  small.
- **Colours.** The paper colour limits every theme to one colour beside
  it per cell. Designs that need two colours of their own in a cell are
  not possible in text mode at all.
- **Our own disk routines** must get the serial bus's timing right on
  every drive (1541, 1571, 1581, SD2IEC), with the VIC-II stealing
  cycles on bad lines and for the pointer sprite. The standard protocol
  waits for the other side at every step, so it tolerates that; the few
  places with a deadline (the listener's answer after the last bit, EOI)
  run with interrupts off. A fast loader (two bits at a time, timed to
  the cycle) has to keep clear of bad lines, which is harder with a
  screen that stays on: a later step.
- **Disk access is slow.** Requests in pieces keep the other windows
  working while one application loads or saves, but the pieces still run
  the bus with interrupts off for short moments, so the pointer may jerk
  now and then; a fast protocol is the later answer.
