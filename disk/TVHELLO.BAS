' TVHELLO.BAS: a small Turbo Vision in BASIC program. A window with a
' clock that ticks, and a dialog that asks your name and says hello.
'
'   F2      the hello dialog (or File, Hello)
'   F10     the menu
'   ALT+X   quit
'
' The window moves and sizes with the mouse. TVDEMO.BAS shows the rest.
' LOAD "TVHELLO.BAS" and RUN. Under FreeBASIC: fbc TVHELLO.BAS -i BASIC.

#include "tvision.bi"

CONST cmHello = 2000

' The time, in the middle of its view.
TYPE TClockView EXTENDS TView
    shown AS STRING
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect)
    DECLARE SUB Draw () OVERRIDE
    DECLARE SUB Tick ()
END TYPE

' The program: a menu, a status line and the clock.
TYPE THelloApp EXTENDS TApplication
    clock AS TClockView PTR
    DECLARE SUB InitMenuBar () OVERRIDE
    DECLARE SUB InitStatusLine () OVERRIDE
    DECLARE SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE SUB Idle () OVERRIDE
    DECLARE SUB Hello ()
END TYPE

' The clock fills its window and grows with it.
CONSTRUCTOR TClockView (BYREF bounds AS TRect)
    BASE(bounds)
    growMode = gfGrowHiX OR gfGrowHiY
END CONSTRUCTOR

' The time on the middle line, the rest blank.
SUB TClockView.Draw ()
    DIM b AS TDrawBuffer
    DIM colour AS TColorAttr = GetColor(6)
    FOR y AS LONG = 0 TO size.y - 1
        b.MoveChar(0, " ", colour, size.x)
        IF y = size.y \ 2 THEN b.MoveStr((size.x - LEN(shown)) \ 2, shown, colour)
        WriteLine(0, y, size.x, 1, b)
    NEXT
END SUB

' Draws the clock again when the second changed.
SUB TClockView.Tick ()
    IF TIME = shown THEN EXIT SUB
    shown = TIME
    DrawView()
END SUB

' One menu: File, with Hello and Exit.
SUB THelloApp.InitMenuBar ()
    DIM r AS TRect = GetExtent()
    r.b.y   = r.a.y + 1
    menuBar = NEW TMenuBar(r, NewMenu( _
        NewSubMenu("~F~ile", hcNoContext, NewMenu( _
            NewItem("~H~ello...", "F2", kbF2, cmHello, hcNoContext, _
            NewLine( _
            NewItem("E~x~it", "Alt+X", kbAltX, cmQuit, hcNoContext, 0)))), 0)))
END SUB

' The status line: the three keys.
SUB THelloApp.InitStatusLine ()
    DIM r AS TRect = GetExtent()
    r.a.y      = r.b.y - 1
    statusLine = NEW TStatusLine(r, _
        NewStatusDef(0, &HFFFF, _
            NewStatusKey("~Alt+X~ Exit", kbAltX, cmQuit, _
            NewStatusKey("~F2~ Hello", kbF2, cmHello, _
            NewStatusKey("~F10~ Menu", kbF10, cmMenu, 0))), 0))
END SUB

' Hello is the program's own command.
SUB THelloApp.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    IF event.what = evCommand ANDALSO event.message.command = cmHello THEN
        Hello()
        ClearEvent(event)
    END IF
END SUB

' With nothing to do, the clock ticks.
SUB THelloApp.Idle ()
    BASE.Idle()
    IF clock THEN clock->Tick()
END SUB

' Asks a name, then says hello to it.
SUB THelloApp.Hello ()
    DIM d AS TDialog PTR = NEW TDialog(TRect(0, 0, 36, 8), "Hello")
    d->options OR= ofCentered
    DIM nameLine AS TInputLine PTR = NEW TInputLine(TRect(3, 3, 33, 4), 30)
    d->Insert(nameLine)
    d->Insert(NEW TLabel(TRect(2, 2, 20, 3), "Your ~n~ame", nameLine))
    d->Insert(NEW TButton(TRect(7, 5, 17, 7), "O~K~", cmOK, bfDefault))
    d->Insert(NEW TButton(TRect(19, 5, 29, 7), "Cancel", cmCancel, bfNormal))
    d->SelectNext(FALSE)

    DIM yourName AS ZSTRING * 31
    IF ExecuteDialog(d, @yourName) <> cmOK ORELSE yourName = "" THEN EXIT SUB
    MessageBox(CHR(3) & "Hello, " & yourName & "!", mfInformation OR mfOKButton)
END SUB

DIM app AS THelloApp
app.Init()
DIM w AS TWindow PTR = NEW TWindow(TRect(20, 6, 46, 13), "Clock", 1)
app.clock = NEW TClockView(w->Interior())
w->Insert(app.clock)
deskTop->Insert(w)
app.Run()
app.Done()
