# The display

*Planned. Today there is one display mode, the one the firmware set at
boot (32 bits per pixel); every bitmap is drawn into it, scaled, and is
compared with what the screen shows on every tick, row by row.*

Programs see the screen as memory (docs/memory-map.md): registers at
`0x00001000`, text memory at `0x00010000` and the bitmap at `0xD0000000`.
This document is about the other side: how that memory gets onto the
monitor, and how `SCREEN` and `SCREENRES` change the graphics card's real
video mode.

## Why a display driver

The loader takes the framebuffer UEFI's Graphics Output Protocol (GOP)
leaves behind. GOP can switch modes (`SetMode`), but only before
`ExitBootServices`; after that the firmware is gone, and only a driver that
knows the graphics card can change its resolution or depth. So the KERNAL
gets display drivers, KERNAL extensions like the others (docs/extensions.md),
behind one small interface (display commands to the driver):

- which modes the card can show (size, depth),
- set a mode, with where in the card's memory (VRAM) the picture starts,
- set palette entries, for 8-bit modes.

The video code above it (text, bitmap, the tick) does not know which driver
it talks to. Two drivers are planned:

| Driver | Where | Modes |
|---|---|---|
| **Bochs VBE** | QEMU's standard VGA (`-vga std`, the q35 default, what `run.ps1` uses), Bochs | any size, 8, 16 and 32 bits, a real 8-bit palette |
| **GOP** | everything else | the one mode set at boot, as now |

QEMU is the target for now. Real PCs keep the GOP driver; native
modesetting for real hardware (Intel's display engine is documented) would
be a milestone of its own. virtio-gpu (QEMU, 32-bit only, explicit flushes)
may come later.

## The Bochs VBE driver

QEMU's standard VGA is PCI device `1234:1111`, class `0300`. Its registers
are the Bochs "DISPI" interface, documented in Bochs' `vbe.h` and QEMU's
`hw/display/vga.c`:

- **BAR 0** is VRAM, 16 MiB by default (`vgamem_mb`). The whole of it is the
  framebuffer at `0xE0000000`, mapped write-combining for the kernel.
- **BAR 2** holds the registers: the DISPI registers at `0x500`, 16 bits
  each at `0x500 + index * 2`, and the VGA ports `0x3C0`-`0x3DF` at `0x400`.
  The same registers are also at I/O ports `0x1CE` (index) and `0x1CF`
  (data); the driver uses the BAR.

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
linear framebuffer and keep-VRAM, then `VIRT_WIDTH` and the offsets. The
driver reads `XRES` and `YRES` back: the card may refuse or round a size
(QEMU rounds the width to a multiple of 8). A size it cannot show exactly is
not a real mode (see "Offscreen" below).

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
VRAM  0                      text screen (e.g. 1280x800x4 = 4000 KiB)
      next page boundary     the bitmap (e.g. 320x200x1 = 63 KiB)
      ...                    free: room for more pages later
```

The bitmap starts on a 4 KiB boundary and on a VRAM row (`Y_OFFSET`), so
`0xD0000000` maps exactly onto its first pixel. Switching is a mode set plus
the offsets: from text to graphics, `XRES`/`YRES`/`BPP` of the bitmap and
`Y_OFFSET` of its row; back to text, the text screen's mode and offset 0.
That happens when the mode register changes, through `k_gfx_mode` or a
`POKE`, in the system call or on the next tick. The picture in either part
stays where it is, so a program can draw into its bitmap while text is
shown and find it unchanged when it shows it again.

A bitmap is in VRAM when it fits next to the text screen, which leaves
about 12 MiB with QEMU's default 16 MiB: 1920x1080 at 32 bits fits, 4096x4096
does not. `run.ps1` will give the card 64 MiB (`-vga none -device
VGA,vgamem_mb=64`). QEMU's window takes the size of the mode, so a 320x200
mode would be a tiny window: `run.ps1` will also turn on zoom-to-fit
(`-display gtk,zoom-to-fit=on`).

## How the bitmap reaches the screen

The address `0xD0000000` is backed in one of two ways, and programs cannot
tell which; they find the bitmap's size, depth and pitch in the registers.

- **Native: VRAM.** A bitmap the card can show as a mode of its own is
  mapped straight onto its part of VRAM, write-combining. A write lands on
  the monitor; nothing is copied or scanned. Its pitch is the card's.
  Text the KERNAL prints is drawn into it with the 8x8 font, as now; the
  cursor, shown while a line is typed, is drawn into the pixels inverted
  and inverted back when it moves or goes off.
- **Offscreen: RAM.** A bitmap the card cannot show (a size it rounds, or
  one too big for VRAM), and every bitmap with the GOP driver except a
  32-bit one exactly the screen's size, is RAM. The tick draws it into the
  current mode, scaled into the text area as now, with the border around it.
  It draws only the rows on pages written since the last tick: the CPU sets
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
- `SCREENLIST` lists the real modes the driver offers for a depth: a fixed
  list of common sizes (320x200 to 1920x1080) that fit in VRAM. With the
  GOP driver, only the screen's own size.
- `SCREENLOCK` and `SCREENUNLOCK` hold back the drawing of an offscreen
  bitmap: while the screen is locked the tick does not draw it, and
  unlocking shows everything drawn meanwhile at once, so a frame shows
  whole. A native bitmap has nothing to hold back.
- `SCREENSYNC` waits for the next tick. QEMU's standard VGA has no vertical
  blank interrupt, so the tick is the frame.
- Pages (`SCREENSET`, `FLIP`, `PCOPY`) fit the VRAM layout: each page is
  one more part of VRAM, and `FLIP` sets `Y_OFFSET`, with no copy. They
  come later.

## Each program its own screen (milestone 5)

Every program will have its own text memory and bitmap, at the same
addresses. The visible program's native bitmap is VRAM and its mode is the
card's mode; every other program's bitmap is RAM, offscreen. Switching
programs copies the outgoing bitmap from VRAM into its RAM and the incoming
one into VRAM, then sets the incoming one's mode: one copy each way per
switch, as with the GOP driver above.
