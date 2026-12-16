' TVDEMO.BAS: Turbo Vision in BASIC. A desktop with windows to move,
' size, zoom and close, a menu bar, a status line, an About dialog and a
' message box (File, Close all); with the mouse or the keys:
'
'   F10            the menu; ALT and a menu's letter opens that menu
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

CONST cmNewWindow      = 1000
CONST cmToggleStyle    = 1001
CONST cmStyleWorkbench = 1002
CONST cmStyleClassic   = 1003
CONST cmAbout          = 1004
CONST cmCloseAll       = 1005

' A window that shows some lines of text.
TYPE TTextWindow EXTENDS TWindow
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, BYREF aTitle AS STRING, aNumber AS LONG)
END TYPE

' The text inside a TTextWindow, following its size.
TYPE TTextView EXTENDS TView
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect)
    DECLARE SUB Draw () OVERRIDE
END TYPE

' The demo: its menu, its status line and its commands.
TYPE TDemoApp EXTENDS TApplication
    windows AS LONG
    DECLARE SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE SUB InitMenuBar () OVERRIDE
    DECLARE SUB InitStatusLine () OVERRIDE
    DECLARE SUB NewWindow ()
    DECLARE SUB ChangeStyle (style AS LONG)
    DECLARE SUB About ()
    DECLARE SUB CloseAll ()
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
        "F10 opens the menu.", _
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

' The menu: File, Window and Options, which has a submenu.
SUB TDemoApp.InitMenuBar ()
    DIM r AS TRect = GetExtent()
    r.b.y   = r.a.y + 1
    menuBar = NEW TMenuBar(r, NewMenu( _
        NewSubMenu("~F~ile", hcNoContext, NewMenu( _
            NewItem("~N~ew window", "F4", kbF4, cmNewWindow, hcNoContext, _
            NewItem("~A~bout...", "", 0, cmAbout, hcNoContext, _
            NewItem("~C~lose all...", "", 0, cmCloseAll, hcNoContext, _
            NewLine( _
            NewItem("E~x~it", "Alt+X", kbAltX, cmQuit, hcNoContext, 0)))))), _
        NewSubMenu("~W~indow", hcNoContext, NewMenu( _
            NewItem("~S~ize/Move", "F8", kbF8, cmResize, hcNoContext, _
            NewItem("~Z~oom", "F5", kbF5, cmZoom, hcNoContext, _
            NewItem("~N~ext", "F6", kbF6, cmNext, hcNoContext, _
            NewItem("~P~revious", "F7", kbF7, cmPrev, hcNoContext, _
            NewItem("~C~lose", "F3", kbF3, cmClose, hcNoContext, 0)))))), _
        NewSubMenu("~O~ptions", hcNoContext, NewMenu( _
            NewSubMenu("~S~tyle", hcNoContext, NewMenu( _
                NewItem("~W~orkbench 1.3", "", 0, cmStyleWorkbench, hcNoContext, _
                NewItem("~T~urbo Vision", "", 0, cmStyleClassic, hcNoContext, 0))), _
            NewItem("~T~oggle style", "Alt+S", kbAltS, cmToggleStyle, hcNoContext, 0))), 0)))))
END SUB

' The status line: the keys most used.
SUB TDemoApp.InitStatusLine ()
    DIM r AS TRect = GetExtent()
    r.a.y      = r.b.y - 1
    statusLine = NEW TStatusLine(r, _
        NewStatusDef(0, &HFFFF, _
            NewStatusKey("~Alt+X~ Exit", kbAltX, cmQuit, _
            NewStatusKey("~F4~ New", kbF4, cmNewWindow, _
            NewStatusKey("~F5~ Zoom", kbF5, cmZoom, _
            NewStatusKey("~F6~ Next", kbF6, cmNext, _
            NewStatusKey("~F10~ Menu", kbF10, cmMenu, 0))))), 0))
END SUB

' Opens one more window, a little lower and right of the one before.
SUB TDemoApp.NewWindow ()
    windows += 1
    DIM at AS LONG = (windows - 1) MOD 10
    DIM r AS TRect = TRect(2 + 4 * at, 1 + 2 * at, 40 + 4 * at, 12 + 2 * at)
    deskTop->Insert(NEW TTextWindow(r, "Window " & windows, IIF(windows < 10, windows, 0)))
END SUB

' The demo's own commands.
SUB TDemoApp.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    IF event.what <> evCommand THEN EXIT SUB
    SELECT CASE event.message.command
    CASE cmNewWindow
        NewWindow()
    CASE cmToggleStyle
        ChangeStyle(IIF(tvStyle.name = "classic", stWorkbench, stClassic))
    CASE cmStyleWorkbench
        ChangeStyle(stWorkbench)
    CASE cmStyleClassic
        ChangeStyle(stClassic)
    CASE cmAbout
        About()
    CASE cmCloseAll
        CloseAll()
    CASE ELSE
        EXIT SUB
    END SELECT
    ClearEvent(event)
END SUB

' Switches to a style; the desktop takes its pattern.
SUB TDemoApp.ChangeStyle (style AS LONG)
    SetStyle(style)
    CAST(TBackground PTR, deskTop->background)->pattern = tvStyle.desktop
    DrawView()
END SUB

' A dialog about the demo, with an OK button.
SUB TDemoApp.About ()
    DIM d AS TDialog PTR = NEW TDialog(TRect(0, 0, 40, 11), "About")
    d->options OR= ofCentered
    d->Insert(NEW TStaticText(TRect(2, 2, 38, 6), _
        CHR(3) & "Turbo Vision in BASIC" & CHR(10) & CHR(10) & _
        CHR(3) & "A desktop, windows, menus" & CHR(10) & _
        CHR(3) & "and dialogs, in BASIC."))
    d->Insert(NEW TButton(TRect(15, 7, 25, 9), "O~K~", cmOK, bfDefault))
    d->SelectNext(FALSE)
    ExecuteDialog(d, 0)
END SUB

' Asks, and closes all windows.
SUB TDemoApp.CloseAll ()
    IF MessageBox("Close all windows?", mfConfirmation OR mfYesButton OR mfNoButton) <> cmYes THEN
        EXIT SUB
    END IF
    WHILE deskTop->current <> 0
        Message(deskTop->current, evCommand, cmClose, 0)
    WEND
END SUB

DIM app AS TDemoApp
app.Init()
FOR i AS LONG = 1 TO 3
    app.NewWindow()
NEXT
app.Run()
app.Done()
