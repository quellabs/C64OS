# Turbo Vision in BASIC (tvision.bi)

The same library as [src/tvision](tvision.md), for BASIC programs: a
desktop with windows (and, as it grows, menus, dialogs and controls) in the
design of Borland's Turbo Vision 2.0, written in BASIC with Borland's
names. It is not Borland's code. It follows the design and the names of
Borland's guides, so that what they say of a class holds for its BASIC
version.

It lives on the disk: `BASIC/tvision.bi` and the files it includes,
`BASIC/TVISION/*.BI`. `#include "tvision.bi"` finds it there from any
folder, as it finds FreeBASIC's headers. `TVDEMO.BAS` shows what it does.

The same program runs under FreeBASIC on a PC: there the library opens a
window of 80 by 50 cells of the 8x8 font and draws into it
(`fbc TVDEMO.BAS -i BASIC` in the disk folder).

## What there is

Built so far (step 1 of 6): views and groups, events from the keys and the
mouse, drawing, the desktop, and windows that are moved, sized, zoomed and
closed with the mouse or the keys. Then come the menu bar and the status
line, dialogs and buttons, controls, the file dialog and the editor.

## Names

The names are Borland's, with no prefix: `TView`, `TGroup`, `TWindow`,
`TDeskTop`, `TApplication`, `TRect`, `TPoint`, `TEvent`, `TDrawBuffer`;
`evKeyDown`, `cmQuit`, `sfVisible`, `ofSelectable`, `kbAltX`. Flags,
events, commands and keys have Turbo Vision's numbers. The globals are
`application` and `deskTop`.

Where BASIC needs another name:

| Turbo Vision        | BASIC                                        |
|---------------------|----------------------------------------------|
| `TView::select`     | `SelectView` (`SELECT` is a keyword)         |
| `TView::next`       | the field `link`; `NextView()` the method    |
| `TObject::destroy`  | `Destroy(p)`                                 |
| `TRect::union`      | not there (`UNION` is a keyword)             |
| a palette           | a string of colour numbers: `CHR(8, 9, 10)`  |
| `event.message.infoInt` | `event.message.infoPtr`, a number as `CAST(ANY PTR, CINT(n))` |

Names the library keeps for itself start with `tv`.

## A program

```
#include "tvision.bi"

TYPE TMyApp EXTENDS TApplication
    DECLARE SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
END TYPE

SUB TMyApp.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    ' ... the program's own commands
END SUB

DIM app AS TMyApp
app.Init()
deskTop->Insert(NEW TWindow(TRect(5, 3, 45, 15), "Hello", 1))
app.Run()   ' until cmQuit
app.Done()  ' the screen as it was
```

`Init` takes the screen in text mode, puts its text and cursor aside, and
makes the desktop (the virtual `InitDeskTop`) between the top row and the
bottom row, where the menu bar and the status line go. `Run` calls `Init`
if the program did not. `Done` destroys the views and puts the screen
back, so BASIC goes on where it left off.

## Objects

A view is a `TYPE` that `EXTENDS` `TView` or one of its descendants, and
overrides the virtual methods it changes: `Draw`, `HandleEvent`,
`GetPalette`, `SetState`, `ChangeBounds`, `SizeLimits`, `Valid`,
`EndModal`, `Execute`, `ShutDown`, `GetHelpCtx`. An override calls its
base's with `BASE.HandleEvent(event)`. Every class has a constructor
without arguments as well as Borland's, which FreeBASIC needs for the
classes made from it.

Views are made with `NEW` and given to a group with `Insert`; a group
destroys its views with itself. `Destroy(p)` takes a view out of its
group, lets it give back what it holds (`ShutDown`) and deletes it.

## Events

The program makes events of the keys (`evKeyDown`; `keyCode` is a
character's code or Turbo Vision's code of the key, `kbF6` or `kbAltX`)
and of the mouse (`evMouseDown`, `evMouseUp`, `evMouseMove`, `evMouseAuto`
while a button is held; a second click on the same cell within a quarter
second is a double click). Groups pass them on as Turbo Vision does: keys
and commands to the views that pre-process, the focused view, and the
views that post-process; mouse events to the view under the mouse;
broadcasts to all. `Message` sends a command or broadcast to a view;
`ExecView` runs a view modally until `EndModal`.

SIXTYFOUR OS's keyboard gives ALT with letters and digits, F1 to F12 and
SHIFT+TAB, but not SHIFT, CTRL or ALT with a function key (ALT+F1 to F12
choose the screen); `TVDEMO.BAS` uses plain function keys for what Turbo
Vision does with those. A key's `shiftState` comes from `MULTIKEY` when
the key is handled, as INKEY does not give it: SHIFT must still be held
then.

When nothing happens the program is idle: it broadcasts
`cmCommandSetChanged` if the enabled commands changed (`EnableCommand`,
`DisableCommand`), and waits for the next frame.

## Drawing

A view's `Draw` fills a `TDrawBuffer` (`MoveChar`, `MoveStr`, `MoveCStr`
for texts with `~` around the shortcut) and writes it (`WriteLine`,
`WriteChar`, `WriteStr`), clipped to the view and its owners. `DrawView`
does not draw at once: it marks the screen, and before the program waits
for the next event it draws all views from the back to the front and
puts the cells that changed on the screen. A view in front always covers
the ones behind; one with `sfShadow` darkens the cells right of it and
below it in the classic style.

## Windows

`NEW TWindow(bounds, "Title", 1)` is a blue window with a frame (`TFrame`):
with the close box, the zoom box and the sizing corner while it is
selected (a double line), a single line otherwise, the title centred and
the number at the right. Views go inside `Interior()`. With the mouse the
close box closes it, the zoom box or a double click on the top line zooms
it to fill the desktop and back, dragging the top line moves it and
dragging the corner sizes it. The commands do the same with keys: `cmClose`,
`cmZoom`, `cmResize` (the arrows move it, SHIFT and the arrows size it,
ENTER keeps it, ESC puts it back), and on the desktop `cmNext` and
`cmPrev`; ALT and a window's number select it, TAB and SHIFT+TAB move
between its views. `palette` picks `wpBlueWindow`, `wpCyanWindow` or
`wpGrayWindow`; `flags` what the user may do (`wfMove`, `wfGrow`,
`wfClose`, `wfZoom`).

## Colours and styles

Colours are pairs of RGB colours, as in the C library: a view's colour
number goes through its palette and its owners' up to the theme. A style
is a look, chosen with `SetStyle` before `Init`:

- `stWorkbench`, the default: Amiga Workbench 1.3, in its blue, white,
  black and orange. Plain blue desktop, white frames with orange icons, no
  shadows.
- `stClassic`: Turbo Vision's own colours (its application palette in the
  EGA's 16 colours), with the shaded desktop and drop shadows.

`TVDEMO.BAS` switches between them with ALT+S.

## Tests

`tests/basic/test_tvision.c` runs `TVDEMO.BAS` on the PC on BASIC's test
machine, with keys and mouse moves typed in, and checks snapshots of its
screen; and runs a program of its own that calls the library's parts.
`tools/run-basic.ps1 PROGRAM.BAS [KEY ...]` runs any program that way and
prints its screen (`snap` among the keys takes a snapshot, `mouse:X,Y,B`
moves the mouse).
