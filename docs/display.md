# The display

*Partly built. The Bochs VBE extension (`src/kxt/bochsvbe`, `BOCHSVBE.KXT`)
and native bitmaps work: a bitmap the card can show is a real video mode in
its memory. `SHOW DISPLAYS`, `SHOW DISPLAY` and `SCREENLIST` list the
modes, and pages (`SCREENSET`, `SCREENCOPY`, `FLIP`, `PCOPY`) and
`SCREENSYNC` work. Still to come: tracking written pages for offscreen
bitmaps (they are still compared row by row on every tick), `SCREENLOCK`,
and the GOP driver's copy on a switch.
With the GOP driver every bitmap is offscreen, as before.*

Programs see the screen as memory (docs/memory-map.md): registers at
`0x00001000`, text memory at `0x00010000` and the bitmap at `0xD0000000`.
This document is about the other side: how that memory gets onto the
monitor, and how `SCREEN` and `SCREENRES` change the graphics card's real
video mode.

## Why a display extension

The loader takes the framebuffer UEFI's Graphics Output Protocol (GOP)
leaves behind. GOP can switch modes (`SetMode`), but only before
`ExitBootServices`; after that the firmware is gone, and only an extension that
knows the graphics card can change its resolution or depth. So the KERNAL
gets display extensions, `.KXT` files like the others (docs/extensions.md),
behind one small interface. The extension hands the KERNAL the card
(`api->display_add` with a `display_t`: where its memory (VRAM) is, how
large, the largest mode, the width step and how far into VRAM a mode may
start), and is then sent two commands:

- `CMD_DISPLAY_SET_MODE`: show a mode (`display_mode_t`: size, depth,
  pitch, and where in VRAM the picture starts),
- `CMD_DISPLAY_PALETTE`: set palette entries, for 8-bit modes.

Since version 3 of the interface the `display_t` also names the card
(`model`), the depths it shows and the sizes it calls its modes: for the
Bochs card the usual PC sizes, from 320x200 to 2560x1600. The KERNAL lists
those it can place below the text screen in VRAM, each with the depths it
fits in (`KERNAL_DISPLAY`, `k_display`). They are only the usual sizes: the
card shows any width in steps of 8, and a bitmap of such a size is a real
mode as well.

Modes are a property of the card, so BASIC shows them per display: `SHOW
DISPLAYS` lists the displays, with the mode each shows now, and `SHOW
DISPLAY "PCI 00:02.0"` one display, by its device ID, with its modes.
Each ID has an alias, four letters and digits that save typing:
`SHOW DISPLAY "RUHS"` is the same display. The alias is a hash of the ID
(`kernal_device_alias`: FNV-1a written in base 31, without 0, O, 1, I and
L), so it stays the same as long as the ID does.
Without a display extension the one display is the firmware's screen, ID
`GOP`, which lists no modes: every bitmap is drawn into it.

The video code above it (text, bitmap, the tick) does not know which extension
it talks to. There are two ways to the monitor:

| Display | Where | Modes |
|---|---|---|
| **Bochs VBE** | QEMU's standard VGA (`-vga std`, the q35 default, what `run.ps1` uses), Bochs | any size, 8, 16 and 32 bits, a real 8-bit palette |
| **GOP** | everything else | the one mode set at boot; part of the KERNAL (`src/drivers/video`), not a file |

QEMU is the target for now. Real PCs keep the GOP driver; native
modesetting for real hardware (Intel's display engine is documented) would
be a milestone of its own. virtio-gpu (QEMU, 32-bit only, explicit flushes)
may come later.

## The Bochs VBE extension

QEMU's standard VGA is PCI device `1234:1111`, class `0300`. Its registers
are the Bochs "DISPI" interface, documented in Bochs' `vbe.h` and QEMU's
`hw/display/vga.c`:

- **BAR 0** is VRAM, 16 MiB by default (`vgamem_mb`). Once the extension
  has added the card, the whole of it is the framebuffer at `0xFFFFC07FF0000000`,
  mapped write-combining for the kernel.
- **BAR 2** holds the registers: the DISPI registers at `0x500`, 16 bits
  each at `0x500 + index * 2`, and the VGA ports `0x3C0`-`0x3DF` at `0x400`.
  The same registers are also at I/O ports `0x1CE` (index) and `0x1CF`
  (data); the extension uses the BAR.

| Index | Register | Use |
|---|---|---|
| 0 | `ID` | `0xB0C0`-`0xB0C5`: which version of the interface |
| 1 | `XRES` | width in pixels |
| 2 | `YRES` | height in pixels |
| 3 | `BPP` | bits per pixel: 8, 16 or 32 (4, 15 and 24 are not used) |
| 4 | `ENABLE` | `0x01` on, `0x02` read the maxima, `0x20` 8-bit DAC, `0x40` linear framebuffer, `0x80` keep VRAM as it is |
| 6 | `VIRT_WIDTH` | pixels per VRAM row, so the pitch is this times the bytes per pixel |
| 7 | `VIRT_HEIGHT` | rows of VRAM |
| 8, 9 | `X_OFFSET`, `Y_OFFSET` | the pixel of VRAM shown in the top-left corner |
| 10 | `VIDEO_MEMORY_64K` | VRAM size in 64 KiB units |

Setting a mode: `ENABLE` off, `XRES`, `YRES`, `BPP`, then `ENABLE` with on,
linear framebuffer, keep-VRAM and 8-bit DAC, then `VIRT_WIDTH` and the
offsets. The extension reads all of them back: the card may refuse or round a
size (QEMU rounds the width down to a multiple of 8). The KERNAL only asks
for widths that are a multiple of 8 and sizes within the largest mode,
which the extension reads at start-up (`ENABLE` with `0x02`); any other
bitmap is offscreen (see below).

The extension takes only a VGA-compatible card (PCI class 03, subclass 00).
QEMU's `bochs-display` has the same IDs but subclass 80 and no VGA ports,
so no DAC: it keeps the GOP screen.

The pixels in VRAM have SIXTYFOUR's forms: 32 bits `0x00RRGGBB` (BGRX in
memory), 16 bits RGB565, 8 bits a palette index. The palette is the VGA's
DAC, written through ports `0x3C8` (first entry) and `0x3C9` (red, green,
blue, in turn); with the 8-bit DAC on, each is a full byte, so the palette
registers at `0x00001100` go to the DAC as they are. The tick compares the
256 entries with what it last wrote and sends the ones that changed.

## Text mode and graphics modes

**Text mode** is a real mode too: the resolution the firmware booted with
(1280x800 in QEMU with the current settings), 32 bits, with the border.
Text memory is RAM, and the tick draws the cells that changed into VRAM,
as now: the PC has no character generator.

**A graphics mode** is a real mode of the bitmap's size and depth:
`SCREEN 13` sets 320x200 at 8 bits, with the palette in the DAC, and the
monitor (or QEMU's window) scales it up. The bitmap fills the whole screen;
graphics modes have no border.

Text memory and the bitmap each get their own part of VRAM, so neither has
to be copied when the mode changes:

```
VRAM  0                      the bitmap (e.g. 320x200x1 = 63 KiB)
      ...                    free for a larger bitmap
      high up, on a row      text screen (e.g. 1280x800x4 = 4000 KiB)
```

The bitmap starts at VRAM's first byte, so `0xD0000000` maps exactly onto
its first pixel and its mode needs no offsets. The text screen goes as high
as the card can show it from. When the extension adds the card, the KERNAL
moves the text screen there and redraws it; until then it is where the
firmware put it, at the start. The text screen sits on top rather than
first because a mode can start at most 12000 rows into VRAM (QEMU keeps
`Y_OFFSET` within the largest height): rows of a 320-pixel 8-bit bitmap are
320 bytes, so a bitmap above a 4 MB text screen would be out of reach,
while the text screen's long rows reach 60 MB.

Switching is a mode set: from text to graphics, the bitmap's
`XRES`/`YRES`/`BPP` with offsets 0; back to text, the text screen's mode
and `Y_OFFSET` of its row. The refresh asks for the mode on every tick,
and the card is told when it changes, within a tick of the mode register
changing (`k_gfx_mode` or a `POKE`). The picture in either part stays where
it is, so a program can draw into its bitmap while text is shown and find
it unchanged when it shows it again.

A bitmap is in VRAM when it fits below the text screen, which leaves about
12 MiB with QEMU's default 16 MiB: 1920x1080 at 32 bits fits, 4096x4096
does not. `run.ps1` gives the card 64 MiB (`-vga none -device
VGA,vgamem_mb=64`). QEMU's window takes the size of the mode, so a 320x200
mode would be a tiny window: `run.ps1` also turns on zoom-to-fit
(`-display gtk,zoom-to-fit=on`).

The bitmap a program starts with, before any `SCREEN` or `SCREENRES` (the
text area's size, 32 bits), stays offscreen even where the card could show
it: switching between it and text keeps the border and the window's size,
as on the C64. Only `SCREEN` and `SCREENRES` (`k_gfx_set`) make native
bitmaps.

## How the bitmap reaches the screen

The address `0xD0000000` is backed in one of two ways, and programs cannot
tell which; they find the bitmap's size, depth and pitch in the registers.

- **Native: VRAM.** A bitmap the card can show as a mode of its own is
  mapped straight onto its part of VRAM, write-combining. A write lands on
  the monitor; nothing is copied or scanned. Its pitch is the card's.
  Text the KERNAL prints is drawn into it with the 8x8 font, as offscreen;
  the cursor, shown while a line is typed, is drawn into the pixels (the
  cell's colours swapped, other pixels inverted) and taken out when it
  moves or goes off: each pixel it drew that nothing has drawn over since
  gets its old value back. The KERNAL takes it out before it prints or
  scrolls, with interrupts off, so a scroll never moves it.
- **Offscreen: RAM.** A bitmap the card cannot show (a size it rounds, or
  one too big for VRAM), the bitmap a program starts with, and every bitmap
  with the GOP driver (later: except a 32-bit one exactly the screen's
  size), is RAM. The tick draws it into the text screen's mode, scaled into
  the text area, with the border around it. Today it compares every row
  with what it drew; planned: it draws only the rows on pages written since
  the last tick: the CPU sets
  the *dirty* bit in a page's page-table entry when the page is written
  (Intel SDM vol. 3, 4.8). The tick reads and clears these bits, about one
  per 4 KiB of bitmap, and redraws the rows of the dirty pages, so a bitmap
  nobody writes costs almost nothing. A bit is cleared, and its translation
  flushed with `invlpg`, before the page is drawn, so a write made while it
  is drawn marks it again for the next tick. A palette change or a moved
  cursor redraws what it affects.

With the GOP driver there is one mode, so a native bitmap and the text
screen share the framebuffer. There the switch copies: shown, the bitmap's
RAM is copied onto the framebuffer and `0xD0000000` is mapped there;
hidden, the framebuffer is copied back into the RAM and `0xD0000000` is
mapped to the RAM again. The program is stopped meanwhile: the switch runs
in the timer interrupt or in the system call, and there is one CPU. That is
one copy each way per switch, not per frame. Reading the framebuffer is the
slow half, because write-combining memory is not cached for reads;
streaming loads (`MOVNTDQA`) keep it to a few milliseconds.

When a program ends, its caller's mode and bitmap come back the same way.

## FreeBASIC's screen statements

- `SCREEN` and `SCREENRES` set a real mode where the card can show it, and
  fall back to an offscreen bitmap where it cannot, so every size from 8 to
  4096 pixels each way keeps working.
- `SCREENLIST` lists the real modes of the display in a depth, as fbc
  does (`width SHL 16 OR height`, smallest first). With the GOP driver
  there are none yet.
- `SCREENLOCK` and `SCREENUNLOCK` hold back the drawing of an offscreen
  bitmap: while the screen is locked the tick does not draw it, and
  unlocking shows everything drawn meanwhile at once, so a frame shows
  whole. A native bitmap has nothing to hold back.
- `SCREENSYNC` (`KERNAL_GFX_SYNC`) waits for the next tick. QEMU's
  standard VGA has no vertical blank interrupt, so the tick is the frame.
- Pages: a bitmap has 1 to 256 pages of the same size, one after another
  in the bitmap's memory, each starting on a 4 KiB page. The screen
  registers name the work page (where the kernel's text goes) and the
  visible page, which the tick takes at its start, so a page shows from
  the next frame on, whole. The pages of a native bitmap of more than one
  lie in RAM, and the tick copies the visible page's rows that changed to
  VRAM. Moving the card's start from page to page would copy nothing, but
  flickers: QEMU's window goes on reading the page it showed last, while
  the program already draws the next picture on it, and QEMU's VGA has no
  vertical blank to wait for.
  `SCREENCOPY` copies the pixels of one page onto another in the
  program itself, the pages being its memory; `KERNAL_TEXT_COPY` copies
  the text printed on the page, which the KERNAL keeps.

## Each program its own screen

Each of the twelve screens (Alt+F1 to F12) has its own text memory, bitmap
and palette, at the same addresses. The visible screen's native bitmap is
VRAM and its mode is the card's mode; every other screen's is RAM, where its
program goes on drawing without noticing. Switching screens copies the
outgoing bitmap from VRAM into its RAM and the incoming one into VRAM, maps
`0xD0000000` of each to where its pixels are now, then sets the incoming
one's mode: one copy each way per switch. A native bitmap's RAM is set aside
when it is made, so a switch cannot run out of memory. It happens in the
refresh, on the timer tick, with interrupts off.

## The screen bar

When the screen on the monitor changes, a grey bar along the bottom of the
monitor shows its number and those of all twelve screens: the visible one
marked, those not started yet dimmed. It stays for one and a half seconds,
and comes up as well while Alt is held on its own (for a fifth of a second
or more). Without memory for a new screen it says so, and the screen stays
as it was.

The bar is the KERNAL's own (src/drivers/video/bar.c, put up by
src/kernel/screens.c) and in no screen's memory: a program never reads it
back. The refresh draws it last, under the mouse pointer. Where the refresh
draws the picture itself (text, a scaled bitmap, a native bitmap it copies
to the card) it leaves the bar's rows alone while the bar is up, and draws
them all again when it goes. A native bitmap the program draws on the card
itself gets the bar drawn into its pixels on every tick, and back what was
under it where the program has not drawn since, as with the cursor.
