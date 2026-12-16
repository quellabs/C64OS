' Turbo Vision for SIXTYFOUR OS BASIC: TWindow (tvision.bi), a group with a
' frame, a title and a number, which can be moved, sized, zoomed and
' closed. The window's commands (cmClose, cmZoom, cmResize, cmNext,
' cmPrev) are enabled while a window that allows them is selected.

CONST tvMinWinWidth  = 16 ' minWinSize
CONST tvMinWinHeight = 6

' An empty window without a title.
CONSTRUCTOR TWindow ()
    CONSTRUCTOR(TRect(0, 0, 0, 0), "", wnNoNumber)
END CONSTRUCTOR

' A window with a frame: it moves, sizes, closes and zooms, has a shadow,
' comes to the front when selected, and keeps its size in proportion to
' its owner's.
CONSTRUCTOR TWindow (BYREF bounds AS TRect, BYREF aTitle AS STRING, aNumber AS LONG)
    BASE(bounds)
    state    OR= sfShadow
    options  OR= ofSelectable OR ofTopSelect
    growMode = gfGrowAll OR gfGrowRel
    flags    = wfMove OR wfGrow OR wfClose OR wfZoom
    zoomRect = GetBounds()
    number   = aNumber
    palette  = wpBlueWindow
    title    = aTitle
    frame    = NEW TFrame(GetExtent())
    Insert(frame)
END CONSTRUCTOR

' The palette of blue, cyan or grey windows: frame passive and active,
' icons, scroll bar page and arrows, text, selected text, reserved.
FUNCTION TWindow.GetPalette () AS STRING
    DIM first AS LONG = 8 + 8 * palette
    RETURN CHR(first, first + 1, first + 2, first + 3, first + 4, first + 5, first + 6, first + 7)
END FUNCTION

' A window is at least 16 by 6, at most its owner's size.
SUB TWindow.SizeLimits (BYREF min AS TPoint, BYREF max AS TPoint)
    BASE.SizeLimits(min, max)
    min = tvPoint(tvMinWinWidth, tvMinWinHeight)
END SUB

' Selected means active, with the window's commands enabled.
SUB TWindow.SetState (aState AS USHORT, enable AS BOOLEAN)
    BASE.SetState(aState, enable)
    IF (aState AND sfSelected) = 0 THEN EXIT SUB
    SetState(sfActive, enable)

    DIM commands AS TCommandSet
    commands.EnableCmd(cmNext)
    commands.EnableCmd(cmPrev)
    IF flags AND (wfMove OR wfGrow) THEN commands.EnableCmd(cmResize)
    IF flags AND wfClose THEN commands.EnableCmd(cmClose)
    IF flags AND wfZoom THEN commands.EnableCmd(cmZoom)
    IF enable THEN EnableCommands(commands) ELSE DisableCommands(commands)
END SUB

' Closes the window, if it agrees to.
SUB TWindow.Close ()
    IF Valid(cmClose) THEN
        frame = 0
        Destroy(@THIS)
    END IF
END SUB

' Whether the window has its largest size: then its zoom box unzooms.
FUNCTION TWindow.IsZoomed () AS BOOLEAN
    DIM AS TPoint min, max
    SizeLimits(min, max)
    RETURN size.x = max.x ANDALSO size.y = max.y
END FUNCTION

' Makes the window as large as it may be, or back to its size before.
SUB TWindow.Zoom ()
    DIM AS TPoint min, max
    SizeLimits(min, max)
    IF NOT IsZoomed() THEN
        zoomRect = GetBounds()
        Locate(TRect(0, 0, max.x, max.y))
    ELSE
        Locate(zoomRect)
    END IF
END SUB

' The window's title.
FUNCTION TWindow.GetTitle () AS STRING
    RETURN title
END FUNCTION

' Changes the window's title.
SUB TWindow.SetTitle (BYREF aTitle AS STRING)
    title = aTitle
    DrawView()
END SUB

' The window's inside, within its frame.
FUNCTION TWindow.Interior () AS TRect
    DIM r AS TRect = GetExtent()
    r.Grow(-1, -1)
    RETURN r
END FUNCTION

' Gives back the window's views.
SUB TWindow.ShutDown ()
    frame = 0
    BASE.ShutDown()
END SUB

' Whether a command event is for this window: it names it, or none.
FUNCTION tvForWindow (w AS TView PTR, BYREF event AS TEvent) AS BOOLEAN
    RETURN event.message.infoPtr = 0 ORELSE event.message.infoPtr = w
END FUNCTION

' The window's commands: cmResize drags it with the keys, cmClose closes it
' (a modal one ends with cmCancel), cmZoom zooms it.
SUB TWindow.WindowCommand (BYREF event AS TEvent)
    DIM command AS USHORT = event.message.command
    IF command = cmResize ANDALSO (flags AND (wfMove OR wfGrow)) <> 0 THEN
        DIM limits AS TRect = owner->GetExtent()
        DIM AS TPoint min, max
        SizeLimits(min, max)
        ClearEvent(event)
        DragView(event, dragMode OR (flags AND (wfMove OR wfGrow)), limits, min, max)
    ELSEIF command = cmClose ANDALSO tvForWindow(@THIS, event) ANDALSO (flags AND wfClose) <> 0 THEN
        ClearEvent(event)
        IF state AND sfModal THEN
            DIM cancel AS TEvent
            cancel.what            = evCommand
            cancel.message.command = cmCancel
            PutEvent(cancel)
        ELSE
            Close()
        END IF
    ELSEIF command = cmZoom ANDALSO tvForWindow(@THIS, event) ANDALSO (flags AND wfZoom) <> 0 THEN
        ClearEvent(event)
        Zoom()
    END IF
END SUB

' The window's commands; TAB and SHIFT+TAB move the focus between its
' views; ALT with its number selects it.
SUB TWindow.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    IF event.what = evCommand THEN
        WindowCommand(event)
    ELSEIF event.what = evKeyDown ANDALSO (event.keyDown.keyCode = kbTab ORELSE _
                                          event.keyDown.keyCode = kbShiftTab) THEN
        FocusNext(event.keyDown.keyCode = kbShiftTab)
        ClearEvent(event)
    ELSEIF event.what = evBroadcast ANDALSO event.message.command = cmSelectWindowNum ANDALSO _
           event.message.infoPtr = CAST(ANY PTR, CINT(number)) ANDALSO (options AND ofSelectable) <> 0 THEN
        SelectView()
        ClearEvent(event)
    END IF
END SUB
