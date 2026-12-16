' Turbo Vision for SIXTYFOUR OS BASIC: where views are (tvision.bi):
' bounds, local and global points, moving and sizing within the limits a
' view sets, how a view follows its owner's size, and dragging.

' Keeps a number between two others.
FUNCTION tvRange (value AS LONG, lo AS LONG, hi AS LONG) AS LONG
    IF value < lo THEN RETURN lo
    IF value > hi THEN RETURN hi
    RETURN value
END FUNCTION

' The view's place in its owner.
FUNCTION TView.GetBounds () AS TRect
    RETURN TRect(origin.x, origin.y, origin.x + size.x, origin.y + size.y)
END FUNCTION

' The view's own rectangle.
FUNCTION TView.GetExtent () AS TRect
    RETURN TRect(0, 0, size.x, size.y)
END FUNCTION

' Sets the view's place and size without drawing.
SUB TView.SetBounds (BYREF bounds AS TRect)
    origin = bounds.a
    size   = tvPoint(bounds.b.x - bounds.a.x, bounds.b.y - bounds.a.y)
END SUB

' A point in the view, as a point on the screen.
FUNCTION TView.MakeGlobal (BYREF p AS TPoint) AS TPoint
    DIM g AS TPoint = p
    DIM o AS TView PTR = @THIS
    WHILE o <> 0
        g.x += o->origin.x
        g.y += o->origin.y
        o = o->owner
    WEND
    RETURN g
END FUNCTION

' A point on the screen, as a point in the view.
FUNCTION TView.MakeLocal (BYREF p AS TPoint) AS TPoint
    DIM o AS TPoint = MakeGlobal(tvPoint(0, 0))
    RETURN tvPoint(p.x - o.x, p.y - o.y)
END FUNCTION

' Whether a point on the screen is in the view.
FUNCTION TView.MouseInView (BYREF where AS TPoint) AS BOOLEAN
    DIM extent AS TRect = GetExtent()
    RETURN extent.Contains(MakeLocal(where))
END FUNCTION

' Whether a mouse event happened in the view, if it is visible.
FUNCTION TView.ContainsMouse (BYREF event AS TEvent) AS BOOLEAN
    RETURN (state AND sfVisible) <> 0 ANDALSO MouseInView(event.mouse.where)
END FUNCTION

' Moves and sizes the view, within its size limits.
SUB TView.Locate (BYREF bounds AS TRect)
    DIM AS TPoint min, max
    SizeLimits(min, max)
    DIM r AS TRect = bounds
    r.b.x = r.a.x + tvRange(r.b.x - r.a.x, min.x, max.x)
    r.b.y = r.a.y + tvRange(r.b.y - r.a.y, min.y, max.y)

    DIM now AS TRect = GetBounds()
    IF NOT r.Equals(now) THEN
        tvMarkView(@THIS)
        ChangeBounds(r)
        tvMarkView(@THIS)
    END IF
END SUB

' Sets the view's size, keeping its place.
SUB TView.GrowTo (x AS LONG, y AS LONG)
    Locate(TRect(origin.x, origin.y, origin.x + x, origin.y + y))
END SUB

' Moves the view, keeping its size.
SUB TView.MoveTo (x AS LONG, y AS LONG)
    Locate(TRect(x, y, x + size.x, y + size.y))
END SUB

' Moves one edge of a view as its owner grows by d from size s: by the
' growth, or in proportion with gfGrowRel.
FUNCTION tvGrowEdge (mode AS UBYTE, i AS LONG, s AS LONG, d AS LONG) AS LONG
    IF (mode AND gfGrowRel) = 0 THEN RETURN i + d
    IF s - d = 0 THEN RETURN i
    RETURN (i * s + ((s - d) SHR 1)) \ (s - d)
END FUNCTION

' Where the view goes when its owner grew by delta, by its grow mode and
' within its limits.
FUNCTION TView.CalcBounds (BYREF delta AS TPoint) AS TRect
    DIM r AS TRect = GetBounds()
    DIM s AS TPoint = owner->size
    IF growMode AND gfGrowLoX THEN r.a.x = tvGrowEdge(growMode, r.a.x, s.x, delta.x)
    IF growMode AND gfGrowHiX THEN r.b.x = tvGrowEdge(growMode, r.b.x, s.x, delta.x)
    IF growMode AND gfGrowLoY THEN r.a.y = tvGrowEdge(growMode, r.a.y, s.y, delta.y)
    IF growMode AND gfGrowHiY THEN r.b.y = tvGrowEdge(growMode, r.b.y, s.y, delta.y)

    DIM AS TPoint min, max
    SizeLimits(min, max)
    r.b.x = r.a.x + tvRange(r.b.x - r.a.x, min.x, max.x)
    r.b.y = r.a.y + tvRange(r.b.y - r.a.y, min.y, max.y)
    RETURN r
END FUNCTION

' Moves and sizes a dragged view to a place and size, kept within the
' limits: at least one column of it in the area, unless the mode limits
' that side too.
SUB tvMoveGrow (v AS TView PTR, mode AS UBYTE, BYREF limits AS TRect, BYREF min AS TPoint, _
                BYREF max AS TPoint, BYVAL where AS TPoint, BYVAL size AS TPoint)
    size.x  = tvRange(size.x, min.x, max.x)
    size.y  = tvRange(size.y, min.y, max.y)
    where.x = tvRange(where.x, limits.a.x - size.x + 1, limits.b.x - 1)
    where.y = tvRange(where.y, limits.a.y - size.y + 1, limits.b.y - 1)
    IF (mode AND dmLimitLoX) ANDALSO where.x < limits.a.x THEN where.x = limits.a.x
    IF (mode AND dmLimitLoY) ANDALSO where.y < limits.a.y THEN where.y = limits.a.y
    IF (mode AND dmLimitHiX) ANDALSO where.x + size.x > limits.b.x THEN where.x = limits.b.x - size.x
    IF (mode AND dmLimitHiY) ANDALSO where.y + size.y > limits.b.y THEN where.y = limits.b.y - size.y
    v->Locate(TRect(where.x, where.y, where.x + size.x, where.y + size.y))
END SUB

' Drags with the mouse until its button goes up: moving keeps the point
' grabbed under the pointer, growing moves the bottom-right corner.
SUB tvDragWithMouse (v AS TView PTR, BYREF event AS TEvent, mode AS UBYTE, BYREF limits AS TRect, _
                     BYREF min AS TPoint, BYREF max AS TPoint)
    DIM mouse AS TPoint = v->owner->MakeLocal(event.mouse.where)
    DIM grab AS TPoint = tvPoint(v->origin.x - mouse.x, v->origin.y - mouse.y)
    IF mode AND dmDragGrow THEN grab = tvPoint(v->size.x - mouse.x, v->size.y - mouse.y)

    WHILE v->MouseEvent(event, evMouseMove)
        mouse = v->owner->MakeLocal(event.mouse.where)
        IF mode AND dmDragMove THEN
            tvMoveGrow(v, mode, limits, min, max, tvPoint(mouse.x + grab.x, mouse.y + grab.y), v->size)
        ELSE
            tvMoveGrow(v, mode, limits, min, max, v->origin, tvPoint(mouse.x + grab.x, mouse.y + grab.y))
        END IF
    WEND
END SUB

' Drags with the keys: the arrows move the view, SHIFT with them sizes it
' (each if the mode allows it), ENTER keeps where it is, ESC puts it back.
SUB tvDragWithKeys (v AS TView PTR, BYREF event AS TEvent, mode AS UBYTE, BYREF limits AS TRect, _
                    BYREF min AS TPoint, BYREF max AS TPoint)
    DIM saved AS TRect = v->GetBounds()
    DO
        v->KeyEvent(event)
        DIM k AS LONG = event.keyDown.keyCode
        DIM grow AS BOOLEAN = (event.keyDown.shiftState AND kbShift) <> 0
        ' A comparison that holds is -1: d is the step the other way round.
        DIM d AS TPoint = tvPoint((k = kbRight) - (k = kbLeft), (k = kbDown) - (k = kbUp))
        IF k = kbEnter THEN EXIT SUB
        IF k = kbEsc THEN
            v->Locate(saved)
            EXIT SUB
        END IF
        IF grow ANDALSO (mode AND dmDragGrow) <> 0 THEN
            tvMoveGrow(v, mode, limits, min, max, v->origin, tvPoint(v->size.x - d.x, v->size.y - d.y))
        ELSEIF NOT grow ANDALSO (mode AND dmDragMove) <> 0 THEN
            tvMoveGrow(v, mode, limits, min, max, tvPoint(v->origin.x - d.x, v->origin.y - d.y), v->size)
        END IF
    LOOP
END SUB

' Lets the user move or size the view: with the mouse if a mouse event
' started it, else with the keys.
SUB TView.DragView (BYREF event AS TEvent, mode AS UBYTE, BYREF limits AS TRect, _
                    BYREF min AS TPoint, BYREF max AS TPoint)
    SetState(sfDragging, TRUE)
    IF event.what = evMouseDown THEN
        tvDragWithMouse(@THIS, event, mode, limits, min, max)
    ELSE
        tvDragWithKeys(@THIS, event, mode, limits, min, max)
    END IF
    SetState(sfDragging, FALSE)
END SUB
