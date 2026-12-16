' Turbo Vision for SIXTYFOUR OS BASIC: TScrollBar (tvision.bi), and the
' scroll bars of a window's frame.

' The parts of a bar a click can be on (TScrollBar.ScrollStep's part).
CONST sbLeftArrow  = 0
CONST sbRightArrow = 1
CONST sbPageLeft   = 2
CONST sbPageRight  = 3
CONST sbUpArrow    = 4
CONST sbDownArrow  = 5
CONST sbPageUp     = 6
CONST sbPageDown   = 7
CONST sbIndicator  = 8

' An empty bar.
CONSTRUCTOR TScrollBar ()
    CONSTRUCTOR(TRect(0, 0, 1, 1))
END CONSTRUCTOR

' A bar, vertical if it is one column wide, drawn with the style's
' characters. It keeps to its owner's right or bottom edge as the owner
' grows.
CONSTRUCTOR TScrollBar (BYREF bounds AS TRect)
    BASE(bounds)
    pgStep = 1
    arStep = 1
    IF IsVertical() THEN
        chars    = tvStyle.vScroll
        growMode = gfGrowLoX OR gfGrowHiX OR gfGrowHiY
    ELSE
        chars    = tvStyle.hScroll
        growMode = gfGrowLoY OR gfGrowHiX OR gfGrowHiY
    END IF
END CONSTRUCTOR

' cpScrollBar: the page area, the arrows, the indicator.
FUNCTION TScrollBar.GetPalette () AS STRING
    RETURN CHR(4, 5, 5)
END FUNCTION

' Whether the bar is vertical: one column wide.
FUNCTION TScrollBar.IsVertical () AS BOOLEAN
    RETURN size.x = 1
END FUNCTION

' The bar's length, at least 3.
FUNCTION TScrollBar.GetSize () AS LONG
    DIM s AS LONG = IIF(IsVertical(), size.y, size.x)
    IF s < 3 THEN s = 3
    RETURN s
END FUNCTION

' Where the indicator is for the value.
FUNCTION TScrollBar.GetPos () AS LONG
    DIM r AS LONG = max - min
    IF r = 0 THEN RETURN 1
    RETURN ((value - min) * (GetSize() - 3) + r \ 2) \ r + 1
END FUNCTION

' The bar with the indicator at a cell: the arrows at the ends, the page
' area between them, and the indicator unless the range is empty.
SUB TScrollBar.DrawPos (pos AS LONG)
    DIM last AS LONG = GetSize() - 1
    DIM b AS TDrawBuffer
    b.MoveChar(0, MID(chars, 1, 1), GetColor(2), 1)
    IF max = min THEN
        b.MoveChar(1, MID(chars, 5, 1), GetColor(1), last - 1)
    ELSE
        b.MoveChar(1, MID(chars, 3, 1), GetColor(1), last - 1)
        b.MoveChar(pos, MID(chars, 4, 1), GetColor(3), 1)
    END IF
    b.MoveChar(last, MID(chars, 2, 1), GetColor(2), 1)

    ' A vertical bar's cells go down its column.
    IF IsVertical() THEN
        FOR y AS LONG = 0 TO size.y - 1
            DIM attr AS TColorAttr
            attr.fg = b.fg(y)
            attr.bg = b.bg(y)
            WriteChar(0, y, CHR(b.ch(y)), attr, 1)
        NEXT
    ELSE
        WriteLine(0, 0, size.x, 1, b)
    END IF
END SUB

' The bar as it is.
SUB TScrollBar.Draw ()
    DrawPos(GetPos())
END SUB

' Called when the value changed: tells the owner.
SUB TScrollBar.ScrollDraw ()
    IF owner <> 0 THEN Message(owner, evBroadcast, cmScrollBarChanged, @THIS)
END SUB

' How much a part moves the value: the arrows arStep, the page areas
' pgStep, back or forward.
FUNCTION TScrollBar.ScrollStep (part AS LONG) AS LONG
    DIM s AS LONG = IIF((part AND 2) <> 0, pgStep, arStep)
    IF (part AND 1) = 0 THEN s = -s
    RETURN s
END FUNCTION

' Sets the value, the range and the steps; the value is kept in the
' range, and a change of it told to the owner.
SUB TScrollBar.SetParams (aValue AS LONG, aMin AS LONG, aMax AS LONG, aPgStep AS LONG, _
                          aArStep AS LONG)
    IF aMax < aMin THEN aMax = aMin
    IF aValue < aMin THEN aValue = aMin
    IF aValue > aMax THEN aValue = aMax

    DIM moved AS BOOLEAN = aValue <> value
    IF moved ORELSE aMin <> min ORELSE aMax <> max THEN
        value = aValue
        min   = aMin
        max   = aMax
        DrawView()
    END IF
    pgStep = aPgStep
    arStep = aArStep
    IF moved THEN ScrollDraw()
END SUB

' Sets the value.
SUB TScrollBar.SetValue (aValue AS LONG)
    SetParams(aValue, min, max, pgStep, arStep)
END SUB

' Sets the range.
SUB TScrollBar.SetRange (aMin AS LONG, aMax AS LONG)
    SetParams(value, aMin, aMax, pgStep, arStep)
END SUB

' Sets the steps.
SUB TScrollBar.SetStep (aPgStep AS LONG, aArStep AS LONG)
    SetParams(value, min, max, aPgStep, aArStep)
END SUB

' The part of the bar at a cell along it: an arrow, a page area or the
' indicator, as sbUpArrow ... for a vertical bar, sbLeftArrow ... else.
FUNCTION TScrollBar.PartAt (mark AS LONG) AS LONG
    DIM p AS LONG = GetPos()
    DIM part AS LONG
    IF mark = p ANDALSO max <> min THEN RETURN sbIndicator
    IF mark < 1 THEN
        part = sbLeftArrow
    ELSEIF mark >= GetSize() - 1 THEN
        part = sbRightArrow
    ELSE
        part = IIF(mark < p, sbPageLeft, sbPageRight)
    END IF
    IF IsVertical() THEN part += 4
    RETURN part
END FUNCTION

' The cell along the bar that the mouse is at.
FUNCTION TScrollBar.MouseMark (BYREF event AS TEvent) AS LONG
    DIM at AS TPoint = MakeLocal(event.mouse.where)
    RETURN IIF(IsVertical(), at.y, at.x)
END FUNCTION

' Drags the indicator while the button is down; let go near the bar, the
' value follows where it is.
SUB TScrollBar.DragIndicator (BYREF event AS TEvent)
    DIM near AS TRect = GetExtent()
    near.Grow(1, 1)
    DIM last AS LONG = GetSize() - 1
    DIM p AS LONG
    DIM isOn AS BOOLEAN
    DO
        isOn = near.Contains(MakeLocal(event.mouse.where))
        IF isOn THEN
            p = MouseMark(event)
            IF p < 1 THEN p = 1
            IF p >= last THEN p = last - 1
        ELSE
            p = GetPos()
        END IF
        DrawPos(p)
    LOOP WHILE MouseEvent(event, evMouseMove)

    IF isOn ANDALSO last > 2 THEN
        SetValue(((p - 1) * (max - min) + (last - 2) \ 2) \ (last - 2) + min)
    END IF
END SUB

' A click: on an arrow or a page area the value steps, again and again
' while the button is held; on the indicator it is dragged.
SUB TScrollBar.Click (BYREF event AS TEvent)
    Message(owner, evBroadcast, cmScrollBarClicked, @THIS)
    DIM part AS LONG = PartAt(MouseMark(event))
    IF part = sbIndicator THEN
        DragIndicator(event)
        EXIT SUB
    END IF
    DO
        IF PartAt(MouseMark(event)) = part THEN SetValue(value + ScrollStep(part))
    LOOP WHILE MouseEvent(event, evMouseAuto)
END SUB

' The value a key moves to: on a vertical bar the arrows step by arStep,
' PGUP and PGDN by a page; on a horizontal one LEFT and RIGHT step, with
' SHIFT by a page, and HOME and END go to the ends.
FUNCTION TScrollBar.KeyValue (BYREF event AS TEvent, BYREF target AS LONG) AS BOOLEAN
    DIM k AS LONG = event.keyDown.keyCode
    DIM shifted AS BOOLEAN = (event.keyDown.shiftState AND kbShift) <> 0
    IF IsVertical() THEN
        SELECT CASE k
        CASE kbUp: target = value - arStep
        CASE kbDown: target = value + arStep
        CASE kbPgUp: target = value - pgStep
        CASE kbPgDn: target = value + pgStep
        CASE ELSE: RETURN FALSE
        END SELECT
        RETURN TRUE
    END IF
    SELECT CASE k
    CASE kbLeft: target = value - IIF(shifted, pgStep, arStep)
    CASE kbRight: target = value + IIF(shifted, pgStep, arStep)
    CASE kbHome: target = min
    CASE kbEnd: target = max
    CASE ELSE: RETURN FALSE
    END SELECT
    RETURN TRUE
END FUNCTION

' Clicks, and the keys while the bar is shown.
SUB TScrollBar.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    DIM target AS LONG
    IF event.what = evMouseDown THEN
        Click(event)
        ClearEvent(event)
    ELSEIF event.what = evKeyDown ANDALSO (state AND sfVisible) <> 0 THEN
        IF KeyValue(event, target) THEN
            SetValue(target)
            ClearEvent(event)
        END IF
    END IF
END SUB

' Puts a scroll bar in the window's frame: down its right side or along
' its bottom; with sbHandleKeyboard it takes the keys the focused view
' leaves.
FUNCTION TWindow.StandardScrollBar (aOptions AS USHORT) AS TScrollBar PTR
    DIM r AS TRect
    IF aOptions AND sbVertical THEN
        r = TRect(size.x - 1, 1, size.x, size.y - 1)
    ELSE
        r = TRect(2, size.y - 1, size.x - 2, size.y)
    END IF
    DIM s AS TScrollBar PTR = NEW TScrollBar(r)
    IF aOptions AND sbHandleKeyboard THEN s->options OR= ofPostProcess
    Insert(s)
    RETURN s
END FUNCTION
