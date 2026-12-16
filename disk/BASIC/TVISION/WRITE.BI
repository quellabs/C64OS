' Turbo Vision for SIXTYFOUR OS BASIC: putting views on the screen
' (tvision.bi). A view's writes go to the screen buffer at its place,
' clipped to it and to each of its owners. tvPaint draws a view and, for a
' group, its views from the back to the front, so a view in front always
' covers the ones behind; then the drop shadows.

' The part of the screen a view may write to: its own rectangle on the
' screen, cut down to each owner's and to the screen.
FUNCTION tvClipOf (v AS TView PTR) AS TRect
    DIM g AS TPoint = v->MakeGlobal(tvPoint(0, 0))
    DIM r AS TRect = TRect(g.x, g.y, g.x + v->size.x, g.y + v->size.y)
    DIM o AS TView PTR = v->owner
    WHILE o <> 0
        DIM og AS TPoint = o->MakeGlobal(tvPoint(0, 0))
        r.Intersect(TRect(og.x, og.y, og.x + o->size.x, og.y + o->size.y))
        o = o->owner
    WEND
    r.Intersect(TRect(0, 0, tvScreenWidth, tvScreenHeight))
    RETURN r
END FUNCTION

' Whether the view and all its owners are visible (Turbo Vision's exposed,
' without looking at the views in front).
FUNCTION TView.Exposed () AS BOOLEAN
    DIM p AS TView PTR = @THIS
    WHILE p <> 0
        IF (p->state AND sfVisible) = 0 THEN RETURN FALSE
        p = p->owner
    WEND
    RETURN TRUE
END FUNCTION

' Writes the cells of a buffer from index 0 on into h rows of the view,
' the same cells in each, w of them from column x of row y.
SUB TView.WriteLine (x AS LONG, y AS LONG, w AS LONG, h AS LONG, BYREF b AS TDrawBuffer)
    IF tvScreenWidth = 0 ORELSE NOT Exposed() THEN EXIT SUB
    DIM clip AS TRect = tvClipOf(@THIS)
    DIM g AS TPoint = MakeGlobal(tvPoint(x, y))
    IF w > maxViewWidth THEN w = maxViewWidth

    ' The rows and columns of the block that lie inside the clip.
    DIM AS LONG top = IIF(g.y < clip.a.y, clip.a.y, g.y)
    DIM AS LONG bottom = IIF(g.y + h > clip.b.y, clip.b.y, g.y + h)
    DIM AS LONG lft = IIF(g.x < clip.a.x, clip.a.x, g.x)
    DIM AS LONG rgt = IIF(g.x + w > clip.b.x, clip.b.x, g.x + w)
    FOR sy AS LONG = top TO bottom - 1
        DIM at AS LONG = sy * tvScreenWidth
        FOR sx AS LONG = lft TO rgt - 1
            tvCh(at + sx) = b.ch(sx - g.x)
            tvFg(at + sx) = b.fg(sx - g.x)
            tvBg(at + sx) = b.bg(sx - g.x)
        NEXT
    NEXT
END SUB

' Writes a character count times along a row of the view.
SUB TView.WriteChar (x AS LONG, y AS LONG, c AS STRING, BYREF attr AS TColorAttr, count AS LONG)
    DIM b AS TDrawBuffer
    b.MoveChar(0, c, attr, count)
    WriteLine(x, y, count, 1, b)
END SUB

' Writes a text along a row of the view.
SUB TView.WriteStr (x AS LONG, y AS LONG, BYREF s AS STRING, BYREF attr AS TColorAttr)
    DIM b AS TDrawBuffer
    WriteLine(x, y, b.MoveStr(0, s, attr), 1, b)
END SUB

' Darkens the cells of a view's drop shadow, within its owner: the style's
' columns right of it and rows below it, offset by as many.
SUB tvPaintShadow (v AS TView PTR)
    DIM clip AS TRect = tvClipOf(v->owner)
    DIM g AS TPoint = v->MakeGlobal(tvPoint(0, 0))
    DIM shade AS TColorAttr = tvColorFromAttr(tvStyle.shadowAttr)
    DIM s AS TPoint = tvStyle.shadow
    DIM parts(0 TO 1) AS TRect
    parts(0) = TRect(g.x + v->size.x, g.y + s.y, g.x + v->size.x + s.x, g.y + v->size.y + s.y)
    parts(1) = TRect(g.x + s.x, g.y + v->size.y, g.x + v->size.x, g.y + v->size.y + s.y)

    FOR i AS LONG = 0 TO 1
        parts(i).Intersect(clip)
        FOR y AS LONG = parts(i).a.y TO parts(i).b.y - 1
            FOR x AS LONG = parts(i).a.x TO parts(i).b.x - 1
                tvFg(y * tvScreenWidth + x) = shade.fg
                tvBg(y * tvScreenWidth + x) = shade.bg
            NEXT
        NEXT
    NEXT
END SUB

' Draws a visible view, its views if it is a group (from the back, the
' last, to the front), and its shadow, into the screen buffer.
SUB tvPaint (v AS TView PTR)
    IF (v->state AND sfVisible) = 0 THEN EXIT SUB
    v->Draw()
    IF *v IS TGroup THEN
        DIM g AS TGroup PTR = CAST(TGroup PTR, v)
        DIM ring(0 TO 255) AS TView PTR
        DIM n AS LONG = 0
        DIM p AS TView PTR = g->First()
        WHILE p <> 0 ANDALSO n <= 255
            ring(n) = p
            n += 1
            p = p->NextView()
        WEND
        FOR i AS LONG = n - 1 TO 0 STEP -1
            tvPaint(ring(i))
        NEXT
    END IF
    IF (v->state AND sfShadow) ANDALSO v->owner <> 0 THEN tvPaintShadow(v)
END SUB

' Puts the screen's cursor where the focused view has its cursor, if that
' view shows one and the place is on the view.
SUB tvPlaceCursor (top AS TView PTR)
    DIM v AS TView PTR = top
    WHILE *v IS TGroup
        IF CAST(TGroup PTR, v)->current = 0 THEN EXIT WHILE
        v = CAST(TGroup PTR, v)->current
    WEND

    tvCursorOn = FALSE
    IF NOT v->GetState(sfCursorVis OR sfFocused) ORELSE NOT v->Exposed() THEN EXIT SUB
    DIM clip AS TRect = tvClipOf(v)
    DIM at AS TPoint = v->MakeGlobal(v->cursor)
    IF clip.Contains(at) THEN
        tvCursor   = at
        tvCursorOn = TRUE
    END IF
END SUB
