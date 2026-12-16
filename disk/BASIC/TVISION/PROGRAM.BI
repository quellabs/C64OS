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

' Takes the screen and sets the program up: the style (Workbench unless
' SetStyle picked one), the commands (all but the window ones, which a
' selected window enables), the root view and the desktop.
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
END SUB

' Runs the program until cmQuit.
SUB TProgram.Run ()
    Init()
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
    tvTopView   = 0
END SUB

' Draws the screen again, if a view asked for it: whatever no view covers
' is black.
SUB TProgram.Redraw ()
    IF NOT tvScreenDirty THEN EXIT SUB
    tvScreenDirty = FALSE
    FOR i AS LONG = 0 TO tvScreenWidth * tvScreenHeight - 1
        tvCh(i) = 32
        tvFg(i) = &HAAAAAA
        tvBg(i) = &H000000
    NEXT
    tvPaint(@THIS)
    tvPlaceCursor(@THIS)
    tvScreenShow()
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

' Tells the views when the enabled commands changed.
SUB TProgram.Idle ()
    IF tvCommandsChanged THEN
        tvCommandsChanged = FALSE
        Message(@THIS, evBroadcast, cmCommandSetChanged, 0)
    END IF
END SUB

' The next event: one put back, else the mouse's, else a key; with none,
' the program idles and waits for the next frame (evNothing). The screen
' is drawn first if a view asked for it.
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
