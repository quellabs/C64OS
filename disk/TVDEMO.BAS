' TVDEMO.BAS: Turbo Vision in BASIC. A desktop with three windows to move,
' size, zoom and close, with the mouse or the keys:
'
'   F6, F7         the next window, the one before
'   F8             move the window with the arrows, size it with SHIFT
'                  and the arrows; ENTER keeps it, ESC puts it back
'   F5             zoom the window
'   F3             close the window
'   ALT+1 .. 9     select window 1 to 9
'   F4             a new window
'   ALT+S          the other style: Workbench 1.3 or Turbo Vision's own
'   ALT+X          quit
'
' LOAD "TVDEMO.BAS" and RUN. Under FreeBASIC: fbc TVDEMO.BAS -i BASIC.

#include "tvision.bi"

CONST cmNewWindow = 1000
CONST cmToggleStyle = 1001

' A window that shows some lines of text.
TYPE TTextWindow EXTENDS TWindow
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, BYREF aTitle AS STRING, aNumber AS LONG)
END TYPE

' The text inside a TTextWindow, following its size.
TYPE TTextView EXTENDS TView
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect)
    DECLARE SUB Draw () OVERRIDE
END TYPE

' The demo: its keys, as the status line will give them.
TYPE TDemoApp EXTENDS TApplication
    windows AS LONG
    DECLARE SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE SUB NewWindow ()
    DECLARE SUB ToggleStyle ()
END TYPE

' The text view fills its window and grows with it.
CONSTRUCTOR TTextView (BYREF bounds AS TRect)
    BASE(bounds)
    growMode = gfGrowHiX OR gfGrowHiY
END CONSTRUCTOR

' Some lines about the window, in the window's text colour.
SUB TTextView.Draw ()
    DIM lines(0 TO 5) AS STRING = { _
        "Turbo Vision in BASIC.", _
        "", _
        "Drag the top line to move me,", _
        "the corner to size me.", _
        "F6 goes to the next window.", _
        "ALT+X quits." }
    DIM b AS TDrawBuffer
    DIM colour AS TColorAttr = GetColor(6)
    FOR y AS LONG = 0 TO size.y - 1
        b.MoveChar(0, " ", colour, size.x)
        IF y <= 5 THEN b.MoveStr(1, lines(y), colour)
        WriteLine(0, y, size.x, 1, b)
    NEXT
END SUB

' A window with a text view inside its frame.
CONSTRUCTOR TTextWindow (BYREF bounds AS TRect, BYREF aTitle AS STRING, aNumber AS LONG)
    BASE(bounds, aTitle, aNumber)
    Insert(NEW TTextView(Interior()))
END CONSTRUCTOR

' Opens one more window, a little lower and right of the one before.
SUB TDemoApp.NewWindow ()
    windows += 1
    DIM at AS LONG = (windows - 1) MOD 10
    DIM r AS TRect = TRect(2 + 4 * at, 1 + 2 * at, 40 + 4 * at, 12 + 2 * at)
    deskTop->Insert(NEW TTextWindow(r, "Window " & windows, IIF(windows < 10, windows, 0)))
END SUB

' The demo's keys become commands.
SUB TDemoApp.HandleEvent (BYREF event AS TEvent)
    IF event.what = evKeyDown THEN
        DIM command AS LONG = 0
        SELECT CASE event.keyDown.keyCode
        CASE kbAltX : command = cmQuit
        CASE kbF3 : command = cmClose
        CASE kbF4 : command = cmNewWindow
        CASE kbF5 : command = cmZoom
        CASE kbF6 : command = cmNext
        CASE kbF7 : command = cmPrev
        CASE kbF8 : command = cmResize
        CASE kbAltS : command = cmToggleStyle
        END SELECT
        IF command <> 0 ANDALSO CommandEnabled(command) THEN
            event.what            = evCommand
            event.message.command = command
            event.message.infoPtr = 0
        END IF
    END IF

    BASE.HandleEvent(event)
    IF event.what = evCommand ANDALSO event.message.command = cmNewWindow THEN
        NewWindow()
        ClearEvent(event)
    ELSEIF event.what = evCommand ANDALSO event.message.command = cmToggleStyle THEN
        ToggleStyle()
        ClearEvent(event)
    END IF
END SUB

' Switches to the other style; the desktop takes its pattern.
SUB TDemoApp.ToggleStyle ()
    SetStyle(IIF(tvStyle.name = "classic", stWorkbench, stClassic))
    CAST(TBackground PTR, deskTop->background)->pattern = tvStyle.desktop
    DrawView()
END SUB

DIM app AS TDemoApp
app.Init()
FOR i AS LONG = 1 TO 3
    app.NewWindow()
NEXT
app.Run()
app.Done()
