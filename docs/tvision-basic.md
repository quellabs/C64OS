# Turbo Vision in BASIC (tvision.bi)

The same library as [src/tvision](tvision.md), for BASIC programs: a
desktop with windows (and, as it grows, menus, dialogs and controls) in the
design of Borland's Turbo Vision 2.0, written in BASIC with Borland's
names. It is not Borland's code. It follows the design and the names of
Borland's guides, so that what they say of a class holds for its BASIC
version.

It lives on the disk: `BASIC/tvision.bi` and the files it includes,
`BASIC/TVISION/*.BI`. `#include "tvision.bi"` finds it there from any
folder, as it finds FreeBASIC's headers, and includes two of those,
`dir.bi` and `file.bi`, for the file dialog. `TVDEMO.BAS` shows what it
does; `TVHELLO.BAS` is a small program to start from: a window with a
clock that ticks (a view drawn again from the application's `Idle`), and
a dialog that asks a name.

The same program runs under FreeBASIC on a PC: there the library opens a
window of 80 by 50 cells of the 8x8 font and draws into it
(`fbc TVDEMO.BAS -i BASIC` in the disk folder).

## What there is

All six steps are built: views and groups, events from the keys and the
mouse, drawing, the desktop, windows that are moved, sized, zoomed and
closed with the mouse or the keys, the menu bar with its menu boxes and
submenus, the status line, dialogs with static texts and buttons, message
boxes, the controls (scroll bars, input lines, labels, check boxes, radio
buttons and list boxes), the file dialog and the editor.

## Names

The names are Borland's, with no prefix: `TView`, `TGroup`, `TWindow`,
`TDeskTop`, `TApplication`, `TRect`, `TPoint`, `TEvent`, `TDrawBuffer`;
`evKeyDown`, `cmQuit`, `sfVisible`, `ofSelectable`, `kbAltX`. Flags,
events, commands and keys have Turbo Vision's numbers. The globals are
`application`, `deskTop`, `menuBar` and `statusLine`. Menus and status
lines are built with the functions of Turbo Vision's Pascal version
(`NewMenu`, `NewItem`, `NewStatusDef` ...), as BASIC has no `operator+`
chains of the C++ one's kind.

Where BASIC needs another name:

| Turbo Vision        | BASIC                                        |
|---------------------|----------------------------------------------|
| `TView::select`     | `SelectView` (`SELECT` is a keyword)         |
| `TView::next`       | the field `link`; `NextView()` the method    |
| `TObject::destroy`  | `Destroy(p)`                                 |
| `TRect::union`      | not there (`UNION` is a keyword)             |
| a palette           | a string of colour numbers: `CHR(8, 9, 10)`  |
| `event.message.infoInt` | `event.message.infoPtr`, a number as `CAST(ANY PTR, CINT(n))` |
| `messageBox(r, ...)` | `MessageBoxRect(r, ...)` (and no format arguments) |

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
makes the desktop between the top row and the bottom row, the status line
and the menu bar, with the virtual `InitDeskTop`, `InitStatusLine` and
`InitMenuBar` a program may override. `Run` calls `Init` if the program
did not. `Done` destroys the views and puts the screen back, so BASIC goes
on where it left off.

## Menus and the status line

A program gives its menu in its own `InitMenuBar`, as data:

```
SUB TMyApp.InitMenuBar ()
    DIM r AS TRect = GetExtent()
    r.b.y   = r.a.y + 1
    menuBar = NEW TMenuBar(r, NewMenu( _
        NewSubMenu("~F~ile", hcNoContext, NewMenu( _
            NewItem("~N~ew", "F4", kbF4, cmNew, hcNoContext, _
            NewLine( _
            NewItem("E~x~it", "Alt+X", kbAltX, cmQuit, hcNoContext, 0)))), _
        NewSubMenu("~W~indow", hcNoContext, NewMenu( _
            NewItem("~Z~oom", "F5", kbF5, cmZoom, hcNoContext, 0)), 0))))
END SUB
```

`NewItem(name, keyName, key, command, helpCtx, next)` sends a command;
the key sends it from anywhere, and its name shows at the right of the
item. `NewSubMenu(name, helpCtx, menu, next)` opens a menu box beside it;
`NewLine(next)` is a line between items. The letter between the tildes
chooses an item; ALT with a menu's letter opens it from anywhere, F10
(`cmMenu`) opens the bar. In a menu the arrows move, RETURN chooses, ESC
goes back, and the mouse chooses by clicking or dragging. An item whose
command is disabled is greyed out and cannot be chosen. The menu bar frees
its menu.

The status line shows the keys that work now. Its definitions each cover a
range of help contexts; the one for the focused view's context shows:

```
SUB TMyApp.InitStatusLine ()
    DIM r AS TRect = GetExtent()
    r.a.y      = r.b.y - 1
    statusLine = NEW TStatusLine(r, _
        NewStatusDef(0, &HFFFF, _
            NewStatusKey("~Alt+X~ Exit", kbAltX, cmQuit, _
            NewStatusKey("~F10~ Menu", kbF10, cmMenu, _
            NewStatusKey("", kbF5, cmZoom, 0))), 0))
END SUB
```

A key with no text works but does not show. The status line sees every
key before the views do, so its keys work wherever the focus is; a click
on a key sends its command too. A program's status line may override
`Hint(helpCtx)` for a text after the keys; when the program is idle the
status line asks for the hint again and draws itself again if it
changed, so a hint such as where a cursor is follows along. Without its
own the program has Turbo Vision's: ALT+X, F10, ALT+F3, F5, CTRL+F5, F6 and SHIFT+F6.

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

When nothing happens the program is idle: the status line follows the
focused view's help context, `cmCommandSetChanged` is broadcast if the
enabled commands changed (`EnableCommand`, `DisableCommand`), so menus
grey out their items, and the program waits for the next frame.

`GetAltChar(keyCode)` gives the letter of an ALT key (`"X"` for `kbAltX`),
`GetAltCode("x")` the key.

## Drawing

A view's `Draw` fills a `TDrawBuffer` (`MoveChar`, `MoveStr`, `MoveCStr`
for texts with `~` around the shortcut) and writes it (`WriteLine`,
`WriteChar`, `WriteStr`), clipped to the view and its owners. `DrawView`
does not draw at once: it marks the view's part of the screen, and before
the program waits for the next event the parts marked are drawn again,
one at a time: the views over a part, from the back to the front, and
the cells that changed in it go on the screen. Up to four parts
(`tvDirtyParts`) wait apart; a part marked goes together with one
waiting when the rectangle around both holds no cells that neither does
(they overlap, or touch along a whole side), or when no more fit apart.
A view over two parts is drawn once for each, cut to it. A view hidden
behind one that covers all of a part is not drawn there, so a view's
`Draw` must write every cell of the view, as in Turbo Vision. Showing, hiding, moving, sizing and reordering a view mark
its place (with its shadow) too; moving only the cursor (`SetCursor`)
draws nothing. A view in front always covers the ones behind; one with
`sfShadow` darkens the cells right of it and below it in the classic
style.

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

## Dialogs

A dialog (`TDialog`) is a grey window without a number that moves and
closes but does not size. It runs modally: `ExecuteDialog(d, rec)` of the
program sets its controls from a record, runs it on the desktop until a
command ends it, copies the controls back unless it was cancelled, and
destroys it; it gives the command. ESC cancels, RETURN presses the default
button, and `cmOK`, `cmCancel`, `cmYes` and `cmNo` end it.

```
DIM d AS TDialog PTR = NEW TDialog(TRect(0, 0, 40, 11), "About")
d->options OR= ofCentered
d->Insert(NEW TStaticText(TRect(2, 2, 38, 6), CHR(3) & "My program"))
d->Insert(NEW TButton(TRect(15, 7, 25, 9), "O~K~", cmOK, bfDefault))
d->SelectNext(FALSE)
application->ExecuteDialog(d, 0)
```

`TStaticText` wraps its text at spaces; `CHR(10)` starts a new line, and
a line starting with `CHR(3)` is centred. `TButton(bounds, title,
command, flags)` sends its command when it is clicked, its letter is typed
(with ALT, or alone where the focused view does not take it), SPACE is
pressed while it is focused, or RETURN while it is the default one (a
focused button is the default while it has the focus). `bfDefault`,
`bfLeftJust`, `bfBroadcast` (the command goes to the dialog as a
broadcast) and `bfGrabFocus` change it. A button whose command is
disabled is greyed out. In the classic style buttons are green with a
shadow, in the Workbench one white with round ends.

A view's data is what `DataSize`, `GetData` and `SetData` copy; a group's
is its views' one after the other, in the order they were put in.
Buttons, labels, static texts and scroll bars have none.

## Controls

```
TYPE TMyData FIELD = 1          ' packed, as the controls copy it
    name  AS ZSTRING * 31       ' TInputLine(..., 30): 30 characters and a 0
    style AS USHORT             ' TCheckBoxes: a bit per box
    align AS USHORT             ' TRadioButtons: the button on
    list  AS TListBoxRec        ' TListBox: the strings and the one focused
END TYPE

DIM line AS TInputLine PTR = NEW TInputLine(TRect(3, 3, 34, 4), 30)
d->Insert(line)
d->Insert(NEW TLabel(TRect(2, 2, 9, 3), "~N~ame", line))
d->Insert(NEW TCheckBoxes(TRect(3, 6, 19, 9), _
    NewSItem("~B~old", NewSItem("~I~talic", NewSItem("~U~nderline", 0)))))
...
IF application->ExecuteDialog(d, @data) = cmOK THEN ...
```

- `TInputLine(bounds, maxLen)`: a line to type in, scrolling sideways.
  The arrows, HOME and END move the cursor, with SHIFT they select;
  BACKSPACE and DEL delete, INS switches to overwriting, CTRL+Y empties
  it. A click puts the cursor, dragging selects, a double click selects
  all; all of it is selected when the line gets the focus. Its data is a
  `ZSTRING * (maxLen + 1)`.
- `TLabel(bounds, text, link)`: names a view; a click on it or its letter
  (with ALT, or alone where the focused view does not take it) focuses
  the view, and it shows brighter while the view has the focus.
- `TCheckBoxes` and `TRadioButtons(bounds, items)`, of a list made with
  `NewSItem(text, next)`: items one per row, more rows make columns. The
  arrows move between them, SPACE or a click presses one, an item's letter
  goes to it and presses it. Their data is `value`, a `USHORT`: a bit per
  check box, the number of the radio button on. A cluster's virtual
  `Mark`, `Press` and `MovedTo` say what its items do.
- `TScrollBar(bounds)`: vertical if one column wide. `SetParams(value,
  min, max, pgStep, arStep)`, `SetValue`, `SetRange` and `SetStep`; the
  arrows step by `arStep`, the page areas by `pgStep`, the indicator
  drags, and each change is broadcast to the owner (`cmScrollBarChanged`).
  `TWindow.StandardScrollBar(sbVertical)` puts one in a window's frame.
- `TListViewer(bounds, numCols, hScrollBar, vScrollBar)`: items in
  columns, of which a descendant gives the texts (`GetText`). The arrows,
  PGUP, PGDN, HOME and END move the focus, the mouse focuses an item, and
  a double click or SPACE selects it (`SelectItem`: the owner gets
  `cmListItemSelected`).
- `TListBox(bounds, numCols, scrollBar)`: a list viewer of a
  `TStringCollection`. `NewList` gives it one and frees the one before;
  the last one is the program's to free, as its data record holds it. Its
  data is a `TListBoxRec` (`list`, `selection`).
- `TStringCollection`: strings kept sorted (`Insert`, `At`, `IndexOf`,
  `Search`, `AtInsert`, `AtDelete`, `FreeAll`, `count`), without
  duplicates unless `duplicates` is set.

`MessageBox(text, options)` shows a box of 40 by 9 in the middle of the
desktop and gives the command of the button pressed; `MessageBoxRect`
puts it at a place. The options give the title (`mfWarning`, `mfError`,
`mfInformation`, `mfConfirmation`) and the buttons (`mfYesButton`,
`mfNoButton`, `mfOKButton`, `mfCancelButton`, `mfYesNoCancel`,
`mfOKCancel`); the first is the default.

## The file dialog

```
DIM d AS TFileDialog PTR = NEW TFileDialog("*.BAS", "Open a File", "", fdOpenButton, 1)
DIM file AS ZSTRING * 80
IF application->ExecuteDialog(d, @file) <> cmCancel THEN
    OPEN file FOR INPUT AS #1
    ...
```

`TFileDialog(wildCard, title, inputName, options, histId)` lets the user
choose a file: a name line, the entries of a directory in two columns,
the buttons the options ask for (`fdOpenButton`, `fdOKButton`,
`fdReplaceButton`, `fdClearButton`, `fdHelpButton`; the first one the
default, Cancel after them) and a pane. It ends with the button's command
(`cmFileOpen`, `cmFileReplace`, `cmFileClear`) or `cmCancel`; its data,
and `GetFileName(s)`, is the file's whole path. `histId` is for the name
line's history list, which is not there yet.

- The list (`TFileList`) has `..` first (but at the top), the
  directories with `/` after them, the files the wildcard matches, and
  on SIXTYFOUR OS the drives, `#8`, `#9` .... Each entry is a
  `TSearchRec` (`attr`, `size`, `name`); a drive's has the volume bit,
  `&H08`.
- Moving in the list shows the entry in the name line (`TFileInputLine`,
  unless the user is typing in it) and in the pane (`TFileInfoPane`):
  its size, or what it is. The pane's first line is the directory with
  the wildcard, and the drive on SIXTYFOUR OS.
- Open, ENTER, a double click or SPACE takes the name typed, or the
  entry focused if none is: a directory (`GAMES`, `GAMES/`, `..`,
  `/`) is gone to, a wildcard (`*.TXT`, `GAMES/*.TXT`) lists those files,
  a drive (`#9`) is gone to, in its current directory; anything else is
  the file chosen. A name without an extension gets the wildcard's
  (`NOTES` with `*.TXT` is `NOTES.TXT`).
- The dialog keeps its own directory (`directory`, ending in `/`) and
  reads it with FreeBASIC's `DIR` and its attributes; it changes no
  directory. Paths carry no drive on SIXTYFOUR OS, so going to a drive
  selects it (`SixtyFour.Device`); cancelled, the dialog puts back the
  drive the program had, but after a file is chosen its drive stays
  selected, where the path leads. Under FreeBASIC the paths are the PC's,
  with `/` (`C:/WORK/`), and there are no drive entries.

## The editor

```
deskTop->Insert(NEW TEditWindow(deskTop->GetExtent(), "NOTES.TXT", 1))
```

`TEditWindow(bounds, fileName, number)` is a window with a `TFileEditor`
filling it, its scroll bars on the frame and a `TIndicator` (the cursor's
`line:column`, with a mark once the text changed) on its bottom line; they
show while the window is active. Its title is the file's name, or
Untitled for `""`. A file that does not exist yet starts empty and is made
when it is saved; one that cannot be read is said so, and the editor's
`Valid(cmValid)` is false, so a program does not insert the window.

- `TEditor(bounds, hScrollBar, vScrollBar, indicator, bufSize)` edits a
  text: `buffer`, its lines ending in LF; `curPtr` the cursor's place in
  it, `selStart` to `selEnd` the selection; `curPos` the cursor's column
  and line, `delta` the first column and line shown, `limit` the text's
  width and lines. `bufSize` 0 is no limit. Tabs are drawn to every 4th
  column (`tabSize`).
- Keys: the arrows, HOME, END, PAGE UP and PAGE DOWN move, with SHIFT they
  select; typing replaces the selection; RETURN indents as the line
  before (`autoIndent`); TAB puts spaces up to the next tab stop; INS
  switches overwriting (a block cursor); BACKSPACE and DEL delete. A click
  puts the cursor, dragging selects, a double click selects a word.
- Commands, also on CTRL and a letter: `cmUndo` (Z), `cmCut` (X), `cmCopy`
  (C), `cmPaste` (V), `cmSelectAll` (A), `cmFind` (F), `cmReplace` (R),
  `cmSearchAgain` (L), and `cmClear` (deletes the selection). An active
  editor enables the ones that can be done (`UpdateCommands`): Cut, Copy
  and Clear with a selection, Paste with text in the clipboard, Undo with
  a change to undo. Undo takes back the last group of changes (typing a
  word, deleting it again, replacing a selection) once; there is no redo.
- `TFileEditor` adds `fileName`, `cmSave` and `cmSaveAs`; closing it, or
  quitting, with unsaved changes asks whether to save them. Files are
  loaded with CR LF made LF and saved with LF.
- `TMemo` is an editor for a dialog: TAB goes on to the next control, and
  its data is the text's length (a `USHORT`) then the text.
- The clipboard (`TEditor.clipboard`), what was searched for
  (`findStr`, `replaceStr`) and the options (`editorFlags`: `efCaseSensitive`,
  `efWholeWordsOnly`, `efPromptOnReplace`, `efReplaceAll`) are STATIC fields:
  the same for every editor.
- An editor asks the user through `TEditor.editorDialog`, a function
  `(aDialog, info) AS USHORT` for `edFind` (`info` a `TFindDialogRec`),
  `edReplace` (a `TReplaceDialogRec`), `edSaveAs` (a `ZSTRING * 80` with
  the name), `edSearchFailed`, `edReplacePrompt`, `edSaveModify`,
  `edSaveUntitled` and the errors. It is `StdEditorDialog` unless the
  program sets its own: message boxes, the Find and Replace dialogs
  (`CreateFindDialog`, `CreateReplaceDialog`) and the file dialog.
  `defEditorDialog` cancels everything.

`TVDEMO.BAS` opens editor windows from its File menu (New, and Open with
the file dialog), saves with F2 or Save as, and has the Edit and Search
menus. Without an editor their commands are off.

## Colours and styles

Colours are pairs of RGB colours, as in the C library: a view's colour
number goes through its palette and its owners' up to the theme. A style
is a look, chosen with `SetStyle` before `Init`:

- `stWorkbench`, the default: Amiga Workbench 1.3, in its blue, white,
  black and orange. Plain blue desktop, white frames with orange icons, no
  shadows.
- `stClassic`: Turbo Vision's own colours (its application palette in the
  EGA's 16 colours), with the shaded desktop and drop shadows.

`TVDEMO.BAS` switches between them with ALT+S, or its Options menu; its
File menu has editors (New, Open with the file dialog), an About dialog
and a message box (Close all), its Options menu a dialog of controls. A
menu box's frame is a cell in from its edge in the classic style, on its
edge in the Workbench one.

## Tests

`tests/basic/test_tvision.c` runs `TVDEMO.BAS` on the PC on BASIC's test
machine, with keys and mouse moves typed in, and checks snapshots of its
screen; and runs a program of its own that calls the library's parts.
`tools/run-basic.ps1 PROGRAM.BAS [KEY ...]` runs any program that way and
prints its screen (`snap` among the keys takes a snapshot, `mouse:X,Y,B`
moves the mouse).
