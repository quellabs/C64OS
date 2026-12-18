' Turbo Vision for SIXTYFOUR OS BASIC: TProgram and TApplication
' (tvision.bi), the root of the views, and the events it makes of the keys
' and the mouse. Before it waits for an event it draws the screen again if
' a view asked for that.
'
'     #include "tvision.bi"
'     DIM app AS TApplication
'     app.Run()
'     app.Done()

CONST tvDoubleClickTicks = 15 ' a quarter second: a second click within it is double
CONST tvAutoDelayTicks   = 12 ' a held button repeats after this ...
CONST tvAutoRepeatTicks  = 3  ' ... every this many ticks

' The mouse as it was, to make events of its changes.
DIM SHARED tvMouseWhere     AS TPoint
DIM SHARED tvMouseDownWhere AS TPoint
DIM SHARED tvMouseButtons   AS LONG
DIM SHARED tvMouseDownTicks AS DOUBLE
DIM SHARED tvMouseAutoTicks AS DOUBLE

' The program; Init sets it up, so that a program's own InitDeskTop runs.
CONSTRUCTOR TProgram ()
    BASE(TRect(0, 0, 0, 0))
END CONSTRUCTOR

' Gives the screen back if the program did not.
DESTRUCTOR TProgram ()
    Done()
END DESTRUCTOR

' Makes the desktop: the whole screen but its top and bottom rows, where
' the menu bar and the status line go.
SUB TProgram.InitDeskTop ()
    DIM r AS TRect = GetExtent()
    r.a.y += 1
    r.b.y -= 1
    deskTop = NEW TDeskTop(r)
    Insert(deskTop)
END SUB

' The menu bar: the top row, with no menu here; a program's own
' InitMenuBar gives it one.
SUB TProgram.InitMenuBar ()
    DIM r AS TRect = GetExtent()
    r.b.y   = r.a.y + 1
    menuBar = NEW TMenuBar(r, 0)
END SUB

' The status line: the bottom row, with Turbo Vision's keys: ALT+X quits,
' F10 opens the menu, ALT+F3 closes a window, F5 zooms it, CTRL+F5 moves
' it, F6 and SHIFT+F6 go to the next window and the one before. A
' program's own InitStatusLine gives its own keys.
SUB TProgram.InitStatusLine ()
    DIM r AS TRect = GetExtent()
    r.a.y      = r.b.y - 1
    statusLine = NEW TStatusLine(r, _
        NewStatusDef(0, &HFFFF, _
            NewStatusKey("~Alt+X~ Exit", kbAltX, cmQuit, _
            NewStatusKey("", kbF10, cmMenu, _
            NewStatusKey("", kbAltF3, cmClose, _
            NewStatusKey("", kbF5, cmZoom, _
            NewStatusKey("", kbCtrlF5, cmResize, _
            NewStatusKey("", kbF6, cmNext, _
            NewStatusKey("", kbShiftF6, cmPrev, 0))))))), 0))
END SUB

' Takes the screen and sets the program up: the style (Workbench unless
' SetStyle picked one), the commands (all but the window ones, which a
' selected window enables), the root view, the desktop, the status line
' and the menu bar.
SUB TProgram.Init ()
    IF started THEN EXIT SUB
    started = TRUE
    IF NOT tvStyleSet THEN SetStyle(stWorkbench)
    FOR i AS LONG = 0 TO 31
        tvCommands.bits(i) = &HFF
    NEXT
    tvCommands.DisableCmd(cmZoom)
    tvCommands.DisableCmd(cmClose)
    tvCommands.DisableCmd(cmResize)
    tvCommands.DisableCmd(cmNext)
    tvCommands.DisableCmd(cmPrev)

    ' The program is the root: modal, focused, the whole screen.
    tvScreenBegin()
    SetBounds(TRect(0, 0, tvScreenWidth, tvScreenHeight))
    state       = sfVisible OR sfSelected OR sfFocused OR sfModal OR sfExposed
    options     = 0
    application = @THIS
    InitDeskTop()
    InitStatusLine()
    InitMenuBar()
    IF statusLine THEN Insert(statusLine)
    IF menuBar THEN Insert(menuBar)
END SUB

' Runs the program until cmQuit. It idles first, so that the menu and the
' status line follow the commands the views set up enabled.
SUB TProgram.Run ()
    Init()
    Idle()
    Execute()
END SUB

' Destroys the views and gives the screen back.
SUB TProgram.Done ()
    IF NOT started THEN EXIT SUB
    started = FALSE
    ShutDown()
    tvScreenEnd()
    application = 0
    deskTop     = 0
    menuBar     = 0
    statusLine  = 0
    tvTopView   = 0
END SUB

' Draws one part of the screen again: it is blanked (what no view covers
' is black), then the views over it are drawn, cut to it.
SUB tvPaintPart (root AS TView PTR, BYREF part AS TRect)
    tvPaintClip = part
    FOR y AS LONG = part.a.y TO part.b.y - 1
        FOR x AS LONG = part.a.x TO part.b.x - 1
            tvCh(y * tvScreenWidth + x) = 32
            tvFg(y * tvScreenWidth + x) = &HAAAAAA
            tvBg(y * tvScreenWidth + x) = &H000000
        NEXT
    NEXT
    tvPaint(root)
END SUB

' Draws again the parts of the screen views asked for, if they did, and
' puts the cursor again if it may have moved; then shows those parts.
' Views that ask while being drawn are drawn the next time.
SUB TProgram.Redraw ()
    IF tvDirtyCount = 0 ANDALSO NOT tvCursorMoved THEN EXIT SUB

    ' Take the parts asked for, so that new ones wait, and draw each.
    DIM parts(0 TO tvDirtyParts - 1) AS TRect
    DIM n AS LONG = tvDirtyCount
    FOR i AS LONG = 0 TO n - 1
        parts(i) = tvDirty(i)
    NEXT
    tvDirtyCount = 0
    FOR i AS LONG = 0 TO n - 1
        tvPaintPart(@THIS, parts(i))
    NEXT

    ' Show what was drawn, and the cursor (with nothing drawn, only that).
    tvCursorMoved = FALSE
    tvPlaceCursor(@THIS)
    tvPaintClip = TRect()
    IF n = 0 THEN tvScreenShow()
    FOR i AS LONG = 0 TO n - 1
        tvPaintClip = parts(i)
        tvScreenShow()
    NEXT
    tvPaintClip = TRect(0, 0, tvScreenWidth, tvScreenHeight)
END SUB

' Puts an event back, to be the next one.
SUB TProgram.PutEvent (BYREF event AS TEvent)
    pending = event
END SUB

' Makes an event of what the mouse did since the last look: a button going
' down (twice quickly on the same cell is a double click) or up, a move,
' or a held button repeating.
SUB tvMouseEvent (BYREF event AS TEvent)
    DIM where AS TPoint
    DIM buttons AS LONG
    event.what = evNothing
    IF NOT tvReadMouse(where, buttons) THEN EXIT SUB
    DIM now AS DOUBLE = TIMER * 60
    DIM same AS BOOLEAN = where.x = tvMouseWhere.x ANDALSO where.y = tvMouseWhere.y

    IF buttons <> 0 ANDALSO tvMouseButtons = 0 THEN
        DIM again AS BOOLEAN = now - tvMouseDownTicks <= tvDoubleClickTicks ANDALSO _
                               where.x = tvMouseDownWhere.x ANDALSO where.y = tvMouseDownWhere.y
        event.what              = evMouseDown
        event.mouse.doubleClick = again
        tvMouseDownTicks        = IIF(again, -1000, now)
        tvMouseDownWhere        = where
        tvMouseAutoTicks        = now + tvAutoDelayTicks
    ELSEIF buttons = 0 ANDALSO tvMouseButtons <> 0 THEN
        event.what = evMouseUp
    ELSEIF NOT same THEN
        event.what = evMouseMove
    ELSEIF buttons <> 0 ANDALSO now >= tvMouseAutoTicks THEN
        event.what       = evMouseAuto
        tvMouseAutoTicks = now + tvAutoRepeatTicks
    END IF

    event.mouse.where   = where
    event.mouse.buttons = IIF(buttons <> 0, buttons, tvMouseButtons)
    tvMouseWhere        = where
    tvMouseButtons      = buttons
END SUB

' The status line follows the focused view, and the views are told when
' the enabled commands changed.
' Runs a dialog modally on the desktop: sets its data from a record (if
' not 0) first, copies it back unless cancelled, and destroys the dialog.
' Gives the command that ended it.
FUNCTION TProgram.ExecuteDialog (d AS TDialog PTR, rec AS ANY PTR) AS USHORT
    IF d = 0 THEN RETURN cmCancel
    IF rec <> 0 THEN d->SetData(rec)
    DIM result AS USHORT = deskTop->ExecView(d)
    IF result <> cmCancel ANDALSO rec <> 0 THEN d->GetData(rec)
    Destroy(d)
    RETURN result
END FUNCTION

SUB TProgram.Idle ()
    IF statusLine THEN statusLine->Update()
    IF tvCommandsChanged THEN
        tvCommandsChanged = FALSE
        Message(@THIS, evBroadcast, cmCommandSetChanged, 0)
    END IF
END SUB

' The next event: one put back, else the mouse's, else a key; with none,
' the program idles and waits for the next frame (evNothing). The screen
' is drawn first if a view asked for it. The status line sees keys and
' its clicks first, so its keys work wherever the focus is.
SUB TProgram.GetEvent (BYREF event AS TEvent)
    IF pending.what <> evNothing THEN
        event        = pending
        pending.what = evNothing
        EXIT SUB
    END IF

    Redraw()
    tvMouseEvent(event)
    IF event.what = evNothing ANDALSO NOT tvReadKey(event) THEN
        event.what = evNothing
        Idle()
        Redraw()
        tvWait()
    END IF

    IF statusLine = 0 THEN EXIT SUB
    IF event.what = evKeyDown ORELSE _
       (event.what = evMouseDown ANDALSO statusLine->ContainsMouse(event)) THEN
        statusLine->HandleEvent(event)
    END IF
END SUB

' ALT with a window's number selects it; cmQuit ends the program.
SUB TProgram.HandleEvent (BYREF event AS TEvent)
    IF event.what = evKeyDown THEN
        DIM k AS LONG = event.keyDown.keyCode
        IF k >= kbAlt1 ANDALSO k <= kbAlt9 THEN
            IF Message(deskTop, evBroadcast, cmSelectWindowNum, CAST(ANY PTR, CINT((k - kbAlt1) \ 256 + 1))) THEN
                ClearEvent(event)
            END IF
        END IF
    END IF

    BASE.HandleEvent(event)
    IF event.what = evCommand ANDALSO event.message.command = cmQuit THEN
        EndModal(cmQuit)
        ClearEvent(event)
    END IF
END SUB

' The application: the program a program extends.
CONSTRUCTOR TApplication ()
    BASE()
END CONSTRUCTOR
