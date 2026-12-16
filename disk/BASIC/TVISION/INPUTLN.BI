' Turbo Vision for SIXTYFOUR OS BASIC: TInputLine (tvision.bi).

' An empty input line.
CONSTRUCTOR TInputLine ()
    CONSTRUCTOR(TRect(0, 0, 0, 0), 0)
END CONSTRUCTOR

' An input line for up to aMaxLen characters, empty, inserting.
CONSTRUCTOR TInputLine (BYREF bounds AS TRect, aMaxLen AS LONG)
    BASE(bounds)
    state   OR= sfCursorVis OR sfCursorIns
    options OR= ofSelectable OR ofFirstClick
    maxLen  = aMaxLen
END CONSTRUCTOR

' cpInputLine: passive, active, selected text, arrows.
FUNCTION TInputLine.GetPalette () AS STRING
    RETURN CHR(19, 19, 20, 21)
END FUNCTION

' Whether the field can scroll a way: back (delta < 0) or on.
FUNCTION TInputLine.CanScroll (delta AS LONG) AS BOOLEAN
    IF delta < 0 THEN RETURN firstPos > 0
    RETURN LEN(data) - firstPos + 2 > size.x
END FUNCTION

' The text from the first column shown, the selection, the arrows that
' show there is more, and the cursor.
SUB TInputLine.Draw ()
    DIM focus AS BOOLEAN = (state AND sfFocused) <> 0
    DIM b AS TDrawBuffer
    b.MoveChar(0, " ", GetColor(IIF(focus, 2, 1)), size.x)
    b.MoveStr(1, MID(data, firstPos + 1, size.x - 2), GetColor(IIF(focus, 2, 1)))
    IF CanScroll(1) THEN b.MoveChar(size.x - 1, CHR(16), GetColor(4), 1)
    IF focus THEN
        IF CanScroll(-1) THEN b.MoveChar(0, CHR(17), GetColor(4), 1)
        DIM l AS LONG = selStart - firstPos
        DIM r AS LONG = selEnd - firstPos
        IF l < 0 THEN l = 0
        IF r > size.x - 2 THEN r = size.x - 2
        FOR i AS LONG = l TO r - 1
            b.PutAttribute(i + 1, GetColor(3))
        NEXT
    END IF
    WriteLine(0, 0, size.x, 1, b)
    SetCursor(curPos - firstPos + 1, 0)
END SUB

' Selects from one place to another, in either order.
SUB TInputLine.SelectRange (a AS LONG, b AS LONG)
    selStart = IIF(a < b, a, b)
    selEnd   = IIF(a < b, b, a)
END SUB

' Selects all of the text, or nothing; the cursor goes to its end.
SUB TInputLine.SelectAll (enable AS BOOLEAN)
    selStart = 0
    selEnd   = IIF(enable, LEN(data), 0)
    curPos   = selEnd
    firstPos = curPos - size.x + 2
    IF firstPos < 0 THEN firstPos = 0
    anchor = 0
    DrawView()
END SUB

' Deletes the selected text, if any.
SUB TInputLine.DeleteSelect ()
    IF selStart < selEnd THEN
        data   = LEFT(data, selStart) & MID(data, selEnd + 1)
        curPos = selStart
    END IF
    selStart = curPos
    selEnd   = curPos
END SUB

' Types a character at the cursor: in place of the selection, over the
' next character when overwriting; nothing when the line is full.
SUB TInputLine.TypeChar (c AS STRING)
    DeleteSelect()
    IF (state AND sfCursorIns) = 0 ANDALSO curPos < LEN(data) THEN
        data = LEFT(data, curPos) & MID(data, curPos + 2)
    END IF
    IF LEN(data) < maxLen THEN
        data   = LEFT(data, curPos) & c & MID(data, curPos + 1)
        curPos += 1
    END IF
    selStart = curPos
    selEnd   = curPos
END SUB

' Deletes the character before (BACKSPACE) or at (DEL) the cursor, or the
' selection.
SUB TInputLine.DeleteChar (before AS BOOLEAN)
    IF selStart = selEnd THEN
        IF before ANDALSO curPos > 0 THEN
            SelectRange(curPos - 1, curPos)
        ELSEIF NOT before ANDALSO curPos < LEN(data) THEN
            SelectRange(curPos, curPos + 1)
        END IF
    END IF
    DeleteSelect()
END SUB

' Moves the cursor for LEFT, RIGHT, HOME or END; with SHIFT the selection
' follows it from where it was.
FUNCTION TInputLine.MoveKey (BYREF event AS TEvent) AS BOOLEAN
    DIM target AS LONG
    SELECT CASE event.keyDown.keyCode
    CASE kbLeft: target = curPos - 1
    CASE kbRight: target = curPos + 1
    CASE kbHome: target = 0
    CASE kbEnd: target = LEN(data)
    CASE ELSE: RETURN FALSE
    END SELECT

    IF selStart = selEnd THEN anchor = curPos
    curPos = target
    IF curPos < 0 THEN curPos = 0
    IF curPos > LEN(data) THEN curPos = LEN(data)
    IF event.keyDown.shiftState AND kbShift THEN
        SelectRange(anchor, curPos)
    ELSE
        selStart = curPos
        selEnd   = curPos
    END IF
    RETURN TRUE
END FUNCTION

' A key; the ones it does not take (TAB, RETURN, ESC) go on.
FUNCTION TInputLine.InputKey (BYREF event AS TEvent) AS BOOLEAN
    IF MoveKey(event) THEN RETURN TRUE
    DIM k AS LONG = event.keyDown.keyCode
    IF k = kbBack ORELSE k = kbDel THEN
        DeleteChar(k = kbBack)
    ELSEIF k = kbIns THEN
        SetState(sfCursorIns, (state AND sfCursorIns) = 0)
    ELSEIF k = 25 THEN ' CTRL+Y
        data     = ""
        curPos   = 0
        selStart = 0
        selEnd   = 0
    ELSEIF event.keyDown.charCode >= 32 THEN
        TypeChar(CHR(event.keyDown.charCode))
    ELSE
        RETURN FALSE
    END IF
    RETURN TRUE
END FUNCTION

' Scrolls so that the cursor is in the field.
SUB TInputLine.KeepCursorInView ()
    IF firstPos > curPos THEN firstPos = curPos
    IF firstPos < curPos - size.x + 2 THEN firstPos = curPos - size.x + 2
END SUB

' The place in the text under the mouse.
FUNCTION TInputLine.MousePos (BYREF event AS TEvent) AS LONG
    DIM x AS LONG = MakeLocal(event.mouse.where).x
    IF x < 1 THEN x = 1
    DIM p AS LONG = firstPos + x - 1
    IF p < 0 THEN p = 0
    IF p > LEN(data) THEN p = LEN(data)
    RETURN p
END FUNCTION

' A click: on an arrow it scrolls while the button is held; a double
' click selects all; else the cursor goes there and dragging selects.
SUB TInputLine.ClickLine (BYREF event AS TEvent)
    DIM x AS LONG = MakeLocal(event.mouse.where).x
    IF (x = 0 ANDALSO CanScroll(-1)) ORELSE (x = size.x - 1 ANDALSO CanScroll(1)) THEN
        DIM delta AS LONG = IIF(x = 0, -1, 1)
        DO
            IF CanScroll(delta) THEN
                firstPos += delta
                DrawView()
            END IF
        LOOP WHILE MouseEvent(event, evMouseAuto)
        EXIT SUB
    END IF
    IF event.mouse.doubleClick THEN
        SelectAll(TRUE)
        EXIT SUB
    END IF
    anchor = MousePos(event)
    DO
        curPos = MousePos(event)
        SelectRange(anchor, curPos)
        KeepCursorInView()
        DrawView()
    LOOP WHILE MouseEvent(event, evMouseMove OR evMouseAuto)
END SUB

' Clicks and keys while it is selected.
SUB TInputLine.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    IF (state AND sfSelected) = 0 THEN EXIT SUB
    IF event.what = evMouseDown THEN
        ClickLine(event)
    ELSEIF event.what <> evKeyDown ORELSE NOT InputKey(event) THEN
        EXIT SUB
    END IF
    KeepCursorInView()
    DrawView()
    ClearEvent(event)
END SUB

' All the text is selected when the line gets the focus.
SUB TInputLine.SetState (aState AS USHORT, enable AS BOOLEAN)
    BASE.SetState(aState, enable)
    IF (aState AND sfSelected) <> 0 ORELSE _
       ((aState AND sfActive) <> 0 ANDALSO (state AND sfSelected) <> 0) THEN SelectAll(enable)
END SUB

' The data: the text and a 0, maxLen + 1 bytes.
FUNCTION TInputLine.DataSize () AS LONG
    RETURN maxLen + 1
END FUNCTION

' Copies the text out, as a ZSTRING * (maxLen + 1).
SUB TInputLine.GetData (rec AS ANY PTR)
    DIM p AS UBYTE PTR = rec
    FOR i AS LONG = 0 TO maxLen
        p[i] = 0
        IF i < LEN(data) THEN p[i] = data[i]
    NEXT
END SUB

' Copies a text in, up to its 0 or maxLen characters, and selects all of
' it.
SUB TInputLine.SetData (rec AS ANY PTR)
    DIM p AS UBYTE PTR = rec
    data = ""
    DIM i AS LONG = 0
    WHILE i < maxLen ANDALSO p[i] <> 0
        data &= CHR(p[i])
        i += 1
    WEND
    SelectAll(TRUE)
END SUB
