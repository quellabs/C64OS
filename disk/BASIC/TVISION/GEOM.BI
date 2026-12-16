' Turbo Vision for SIXTYFOUR OS BASIC: points and rectangles (tvision.bi).

' A point.
FUNCTION tvPoint (x AS LONG, y AS LONG) AS TPoint
    DIM p AS TPoint
    p.x = x
    p.y = y
    RETURN p
END FUNCTION

' An empty rectangle at the top-left corner.
CONSTRUCTOR TRect ()
END CONSTRUCTOR

' A rectangle from its corners: (ax, ay) its top-left one, (bx, by) the
' one just past its bottom-right one.
CONSTRUCTOR TRect (ax AS LONG, ay AS LONG, bx AS LONG, by AS LONG)
    a.x = ax
    a.y = ay
    b.x = bx
    b.y = by
END CONSTRUCTOR

' Moves the rectangle.
SUB TRect.Move (dx AS LONG, dy AS LONG)
    a.x += dx
    a.y += dy
    b.x += dx
    b.y += dy
END SUB

' Makes the rectangle larger on every side, or smaller for less than 0.
SUB TRect.Grow (dx AS LONG, dy AS LONG)
    a.x -= dx
    a.y -= dy
    b.x += dx
    b.y += dy
END SUB

' Cuts the rectangle down to the part it shares with another.
SUB TRect.Intersect (BYREF r AS TRect)
    IF r.a.x > a.x THEN a.x = r.a.x
    IF r.a.y > a.y THEN a.y = r.a.y
    IF r.b.x < b.x THEN b.x = r.b.x
    IF r.b.y < b.y THEN b.y = r.b.y
END SUB

' Whether a point is inside the rectangle.
FUNCTION TRect.Contains (BYREF p AS TPoint) AS BOOLEAN
    RETURN p.x >= a.x ANDALSO p.x < b.x ANDALSO p.y >= a.y ANDALSO p.y < b.y
END FUNCTION

' Whether the rectangle holds no cell.
FUNCTION TRect.IsEmpty () AS BOOLEAN
    RETURN a.x >= b.x ORELSE a.y >= b.y
END FUNCTION

' Whether two rectangles are the same.
FUNCTION TRect.Equals (BYREF r AS TRect) AS BOOLEAN
    RETURN a.x = r.a.x ANDALSO a.y = r.a.y ANDALSO b.x = r.b.x ANDALSO b.y = r.b.y
END FUNCTION
