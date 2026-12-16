' Turbo Vision for SIXTYFOUR OS BASIC: TFrame (tvision.bi), a window's
' border and its background inside it. A selected window's frame is a
' double line with its icons (the close box, the zoom box, the corner to
' size it with); any other is a single line, and one being dragged is in
' the icon colour. The title is centred in the top line, the window's
' number near its right end. With the mouse: the close box closes the
' window, the zoom box or a double click on the top line zooms it,
' dragging the top line moves it and dragging the corner sizes it.

' Code page 437's lines: corners and lines, top-left, across, top-right,
' down, bottom-left, bottom-right.
#define tvSingleFrame CHR(&HDA, &HC4, &HBF, &HB3, &HC0, &HD9)
#define tvDoubleFrame CHR(&HC9, &HCD, &HBB, &HBA, &HC8, &HBC)

' An empty frame.
CONSTRUCTOR TFrame ()
    CONSTRUCTOR(TRect(0, 0, 0, 0))
END CONSTRUCTOR

' A frame that follows its window's size.
CONSTRUCTOR TFrame (BYREF bounds AS TRect)
    BASE(bounds)
    growMode  = gfGrowHiX OR gfGrowHiY
    eventMask OR= evBroadcast
END CONSTRUCTOR

' Passive frame and title, active frame and title, icons.
FUNCTION TFrame.GetPalette () AS STRING
    RETURN CHR(1, 1, 2, 2, 3)
END FUNCTION

' Fills a buffer with one line of the frame: a left character, the middle
' ones, a right one (three characters of a string).
SUB tvFrameLine (BYREF b AS TDrawBuffer, w AS LONG, BYREF chars AS STRING, BYREF attr AS TColorAttr)
    b.MoveChar(0, MID(chars, 2, 1), attr, w)
    b.PutChar(0, MID(chars, 1, 1))
    b.PutChar(w - 1, MID(chars, 3, 1))
END SUB

' Puts the title, centred, and the window's number into the top line.
SUB TFrame.PutTitle (BYREF b AS TDrawBuffer, BYREF attr AS TColorAttr)
    DIM w AS TWindow PTR = CAST(TWindow PTR, owner)
    DIM title AS STRING = w->GetTitle()
    IF LEN(title) > 0 THEN
        DIM n AS LONG = LEN(title)
        IF n > size.x - 10 THEN n = size.x - 10
        DIM l AS LONG = (size.x - n) \ 2
        IF l < 1 THEN l = 1
        IF n > 0 THEN
            b.MoveChar(l - 1, " ", attr, n + 2)
            b.MoveStr(l, LEFT(title, n), attr)
        END IF
    END IF
    IF w->number > 0 ANDALSO w->number < 10 THEN
        b.PutChar(size.x - IIF(w->flags AND wfZoom, 7, 3), CHR(48 + w->number))
    END IF
END SUB

' Puts a selected window's icons into the top line: the close box at the
' left, the zoom box at the right.
SUB TFrame.PutIcons (BYREF b AS TDrawBuffer, BYREF frame AS TColorAttr, BYREF icons AS TColorAttr)
    DIM w AS TWindow PTR = CAST(TWindow PTR, owner)
    IF w->flags AND wfClose THEN b.MoveCStr(2, "[~" & CHR(&HFE) & "~]", frame, icons)
    IF w->flags AND wfZoom THEN
        DIM icon AS STRING = CHR(IIF(w->IsZoomed(), &H12, &H18))
        b.MoveCStr(size.x - 5, "[~" & icon & "~]", frame, icons)
    END IF
END SUB

' Draws the border, the title and number, and for a selected window its
' icons; the inside is spaces.
SUB TFrame.Draw ()
    DIM active AS BOOLEAN = (state AND sfActive) <> 0 ANDALSO (state AND sfDragging) = 0
    DIM chars AS STRING = IIF(active, tvDoubleFrame, tvSingleFrame)
    DIM icons AS TColorAttr = GetColor(5)
    DIM frame AS TColorAttr = GetColor(IIF(active, 3, 1))
    DIM title AS TColorAttr = GetColor(IIF(active, 4, 2))
    IF state AND sfDragging THEN frame = icons
    DIM b AS TDrawBuffer

    ' The top line.
    tvFrameLine(b, size.x, chars, frame)
    PutTitle(b, title)
    IF active THEN PutIcons(b, frame, icons)
    WriteLine(0, 0, size.x, 1, b)

    ' The sides with spaces between them, and the bottom line with the
    ' sizing corner.
    tvFrameLine(b, size.x, MID(chars, 4, 1) & " " & MID(chars, 4, 1), frame)
    WriteLine(0, 1, size.x, size.y - 2, b)
    tvFrameLine(b, size.x, MID(chars, 5, 1) & MID(chars, 2, 1) & MID(chars, 6, 1), frame)
    IF active ANDALSO (CAST(TWindow PTR, owner)->flags AND wfGrow) <> 0 THEN
        b.MoveCStr(size.x - 2, "~" & CHR(&HC4, &HD9) & "~", frame, icons)
    END IF
    WriteLine(0, size.y - 1, size.x, 1, b)
END SUB

' Follows the mouse while its button is down over an icon, as Turbo Vision
' does: TRUE if it went up over the icon, columns l up to r of the top line.
FUNCTION TFrame.TrackIcon (BYREF event AS TEvent, l AS LONG, r AS LONG) AS BOOLEAN
    WHILE MouseEvent(event, evMouseMove OR evMouseAuto)
    WEND
    DIM m AS TPoint = MakeLocal(event.mouse.where)
    RETURN m.y = 0 ANDALSO m.x >= l ANDALSO m.x < r
END FUNCTION

' Sends the window a command, as an event that names it.
SUB TFrame.SendCommand (command AS USHORT)
    DIM event AS TEvent
    event.what            = evCommand
    event.message.command = command
    event.message.infoPtr = owner
    PutEvent(event)
END SUB

' Lets the user move or size the window with the mouse, within its owner.
SUB TFrame.DragWindow (BYREF event AS TEvent, mode AS UBYTE)
    DIM w AS TView PTR = owner
    DIM limits AS TRect = w->owner->GetExtent()
    DIM AS TPoint min, max
    w->SizeLimits(min, max)
    w->DragView(event, w->dragMode OR mode, limits, min, max)
END SUB

' The icons, moving and sizing, all with the mouse.
SUB TFrame.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    IF event.what <> evMouseDown THEN EXIT SUB
    DIM w AS TWindow PTR = CAST(TWindow PTR, owner)
    DIM m AS TPoint = MakeLocal(event.mouse.where)
    DIM active AS BOOLEAN = (state AND sfActive) <> 0
    DIM top AS BOOLEAN = m.y = 0

    ' Where on the frame the click is.
    DIM onClose AS BOOLEAN = top ANDALSO m.x >= 2 ANDALSO m.x < 5
    DIM onZoom AS BOOLEAN = top ANDALSO m.x >= size.x - 5 ANDALSO m.x < size.x - 2
    DIM onCorner AS BOOLEAN = m.x >= size.x - 2 ANDALSO m.y >= size.y - 1
    IF event.mouse.doubleClick ANDALSO top THEN onZoom = TRUE

    IF active ANDALSO onClose ANDALSO (w->flags AND wfClose) <> 0 THEN
        IF TrackIcon(event, 2, 5) THEN SendCommand(cmClose)
    ELSEIF active ANDALSO onZoom ANDALSO (w->flags AND wfZoom) <> 0 THEN
        SendCommand(cmZoom)
    ELSEIF top ANDALSO (w->flags AND wfMove) <> 0 THEN
        DragWindow(event, dmDragMove)
    ELSEIF active ANDALSO onCorner ANDALSO (w->flags AND wfGrow) <> 0 THEN
        DragWindow(event, dmDragGrow)
    END IF
    ClearEvent(event)
END SUB
