# fbc bug: `WAIT &H3DA, 8, 8` never returns in a graphics mode

*A report for the FreeBASIC project (<https://github.com/freebasic/fbc/issues>), against fbc 1.10.1. Not filed yet. SIXTYFOUR OS's BASIC does what the report suggests (see docs/basic.md, "Ports" and "Where fbc has a bug").*

## Summary

In a graphics mode, gfxlib2 emulates the VGA's input status register, port `&H3DA`, so that QB's vsync code keeps working. The emulation always gives 8 (bit 3 set, "in vertical retrace"). A real VGA sets bit 3 only during the short retrace and clears it the rest of the time, and QB's usual vsync code waits for both states:

```freebasic
WAIT &H3DA, 8, 8   ' wait until the retrace that may be going on is over
WAIT &H3DA, 8      ' then wait for the next one to start
```

The first line waits for bit 3 to be clear. With the emulation it never is, so the program hangs there for good.

## How to reproduce

```freebasic
SCREENRES 320, 200
PRINT "waiting..."
WAIT &H3DA, 8, 8
WAIT &H3DA, 8
PRINT "done"
SLEEP
```

Compile with `fbc wait3da.bas` and run it.

**Expected:** "done" after about one frame, as on a VGA under QB.

**Actual:** "waiting..." and nothing more. The program uses a full CPU core, waiting for vsync over and over, until it is closed.

The same happens with the read loop that some QB programs use instead of `WAIT`:

```freebasic
DO WHILE INP(&H3DA) AND 8: LOOP   ' never ends
DO UNTIL INP(&H3DA) AND 8: LOOP
```

## Where

`src/gfxlib2/gfx_vgaemu.c`, `fb_GfxIn`:

```c
case 0x3DA:
    if (__fb_gfx->driver->wait_vsync)
        __fb_gfx->driver->wait_vsync();
    value = 8;
    break;
```

Every read waits for the next vsync and then reports bit 3 set. That covers `WAIT &H3DA, 8` (the manual's example in `KeyPgWait`, and what `KeyPgScreensync` calls QB's way), but not a wait for bit 3 to clear. The FAQ (`FaqPgrtlib`) says the ports are intercepted "to emulate the widely used QB's palette manipulation and vsync methods", and the two-line form above is the most widely used of those methods: it is how QB programs avoid starting to draw at the end of a retrace that is already going on.

## Suggested fix

Let the emulated bit 3 alternate, as the real one does: one read out of retrace, the next in it. A read that finds it set waits for vsync first, as now; a read that finds it clear answers at once.

```c
case 0x3DA:
    /* Bit 3 is set during the vertical retrace and clear the rest of
     * the time: reads alternate, and the read that finds it set comes
     * at the next vsync. */
    if (next_in_retrace) {
        if (__fb_gfx->driver->wait_vsync)
            __fb_gfx->driver->wait_vsync();
        value = 8;
    } else {
        value = 0;
    }
    next_in_retrace = !next_in_retrace;
    break;
```

with `static int next_in_retrace = FALSE;` next to `idx`, `shift` and `color` (set back to FALSE when a mode is set, so that the first read after it is out of retrace).

Then:

| Code | Before | After |
|---|---|---|
| `WAIT &H3DA, 8` | one vsync | one vsync (the first read gives 0, the second waits and gives 8), from any state |
| `WAIT &H3DA, 8, 8` then `WAIT &H3DA, 8` | hangs | one vsync |
| `DO UNTIL INP(&H3DA) AND 8: LOOP` | one vsync | one vsync |
| `DO WHILE INP(&H3DA) AND 8: LOOP` | hangs | returns at once, or after one read |
| `INP(&H3DA)` on its own | 8, after a vsync | 8 after a vsync, or 0 at once, in turn |

The only code this changes is code that reads `&H3DA` once and expects 8 every time. On a VGA such code never got 8 every time either: bit 3 is off most of the time.
