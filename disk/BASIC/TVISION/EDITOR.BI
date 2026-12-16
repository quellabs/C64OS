' Turbo Vision for SIXTYFOUR OS BASIC: TIndicator and TEditor (tvision.bi).
' The editor's keys, clipboard and searching are in EDKEYS.BI, TMemo,
' TFileEditor and TEditWindow in EDFILE.BI.

DECLARE FUNCTION StdEditorDialog (aDialog AS LONG, info AS ANY PTR) AS USHORT

DIM TEditor.clipboard    AS STRING
DIM TEditor.editorFlags  AS USHORT = efPromptOnReplace
DIM TEditor.findStr      AS STRING
DIM TEditor.replaceStr   AS STRING
DIM TEditor.editorDialog AS TEditorDialog = @StdEditorDialog

' An empty indicator.
CONSTRUCTOR TIndicator ()
    CONSTRUCTOR(TRect(0, 0, 0, 0))
END CONSTRUCTOR

' An indicator on the bottom line of its window, staying there as the
' window grows.
CONSTRUCTOR TIndicator (BYREF bounds AS TRect)
    BASE(bounds)
    growMode = gfGrowLoY OR gfGrowHiY
END CONSTRUCTOR

' cpIndicator: normal, while the window is dragged.
FUNCTION TIndicator.GetPalette () AS STRING
    RETURN CHR(2, 3)
END FUNCTION

' The frame's line, the mark of a changed text, and "line:column" with
' its colon in the 9th column.
SUB TIndicator.Draw ()
    DIM dragging AS BOOLEAN = (state AND sfDragging) <> 0
    DIM colour AS TColorAttr = GetColor(IIF(dragging, 2, 1))
    DIM b AS TDrawBuffer
    b.MoveChar(0, CHR(IIF(dragging, &HC4, &HCD)), colour, size.x)
    IF modified THEN b.PutChar(0, CHR(15))
    DIM s AS STRING = " " & (location.y + 1) & ":" & (location.x + 1) & " "
    b.MoveStr(9 - INSTR(s, ":"), s, colour)
    WriteLine(0, 0, size.x, 1, b)
END SUB

' Dragging the window changes the line's look.
SUB TIndicator.SetState (aState AS USHORT, enable AS BOOLEAN)
    BASE.SetState(aState, enable)
    IF aState = sfDragging THEN DrawView()
END SUB

' Shows a cursor's place (column and line, from 0) and whether the text
' changed.
SUB TIndicator.SetValue (BYREF aLocation AS TPoint, aModified AS BOOLEAN)
    DIM moved AS BOOLEAN = location.x <> aLocation.x ORELSE location.y <> aLocation.y
    IF moved ORELSE modified <> aModified THEN
        location = aLocation
        modified = aModified
        DrawView()
    END IF
END SUB

' A place moved for n bytes deleted at p: after them it moves back, inside
' them it goes to p.
FUNCTION tvShiftBack (x AS LONG, p AS LONG, n AS LONG) AS LONG
    IF x >= p + n THEN RETURN x - n
    IF x > p THEN RETURN p
    RETURN x
END FUNCTION

' Shows or hides a view, if there is one.
SUB tvShowView (p AS TView PTR, visible AS BOOLEAN)
    IF p = 0 THEN EXIT SUB
    IF visible THEN
        p->Show()
    ELSE
        p->Hide()
    END IF
END SUB

' An empty editor.
CONSTRUCTOR TEditor ()
    CONSTRUCTOR(TRect(0, 0, 0, 0), 0, 0, 0, 0)
END CONSTRUCTOR

' An editor, empty, inserting, with auto indent and tabs of 4, its scroll
' bars and indicator (or 0), for up to aBufSize bytes (0: no limit).
CONSTRUCTOR TEditor (BYREF bounds AS TRect, aHScrollBar AS TScrollBar PTR, _
                     aVScrollBar AS TScrollBar PTR, aIndicator AS TIndicator PTR, _
                     aBufSize AS LONG)
    BASE(bounds)
    growMode  = gfGrowHiX OR gfGrowHiY
    options   OR= ofSelectable
    eventMask OR= evBroadcast
    hScrollBar = aHScrollBar
    vScrollBar = aVScrollBar
    indicator  = aIndicator
    bufSize    = aBufSize
    tabSize    = 4
    autoIndent = TRUE
    isValid    = TRUE
    ShowCursor()
    Update()
END CONSTRUCTOR

' cpEditor: normal text, selected text.
FUNCTION TEditor.GetPalette () AS STRING
    RETURN CHR(6, 7)
END FUNCTION

' The byte at a place, or 0 outside the text.
FUNCTION TEditor.BufChar (p AS LONG) AS LONG
    IF p < 0 ORELSE p >= LEN(buffer) THEN RETURN 0
    RETURN buffer[p]
END FUNCTION

' Where the line with a place starts.
FUNCTION TEditor.LineStart (p AS LONG) AS LONG
    IF p <= 0 THEN RETURN 0
    RETURN INSTRREV(buffer, CHR(10), p)
END FUNCTION

' Where the line with a place ends: its LF, or the text's end.
FUNCTION TEditor.LineEnd (p AS LONG) AS LONG
    DIM i AS LONG = INSTR(p + 1, buffer, CHR(10))
    RETURN IIF(i = 0, LEN(buffer), i - 1)
END FUNCTION

' Where the line after a place's line starts, or -1 after the last.
FUNCTION TEditor.NextLine (p AS LONG) AS LONG
    DIM e AS LONG = LineEnd(p)
    RETURN IIF(e < LEN(buffer), e + 1, -1)
END FUNCTION

' Where the line before a place's line starts, or -1 before the first.
FUNCTION TEditor.PrevLine (p AS LONG) AS LONG
    DIM s AS LONG = LineStart(p)
    RETURN IIF(s > 0, LineStart(s - 1), -1)
END FUNCTION

' The start of the line count lines after (or before) a line, as far as
' the text goes.
FUNCTION TEditor.LineMove (p AS LONG, count AS LONG) AS LONG
    DIM q AS LONG
    WHILE count < 0
        q = PrevLine(p)
        IF q < 0 THEN EXIT WHILE
        p = q
        count += 1
    WEND
    WHILE count > 0
        q = NextLine(p)
        IF q < 0 THEN EXIT WHILE
        p = q
        count -= 1
    WEND
    RETURN p
END FUNCTION

' The column after a character: a tab goes on to the next tab stop.
FUNCTION TEditor.NextColumn (col AS LONG, c AS LONG) AS LONG
    IF c = 9 THEN RETURN (col \ tabSize + 1) * tabSize
    RETURN col + 1
END FUNCTION

' The column of target, in the line that starts at p.
FUNCTION TEditor.CharPos (p AS LONG, target AS LONG) AS LONG
    DIM col AS LONG = 0
    FOR i AS LONG = p TO target - 1
        col = NextColumn(col, buffer[i])
    NEXT
    RETURN col
END FUNCTION

' The place in the line that starts at p which is at column target, or
' its end if the line is shorter.
FUNCTION TEditor.CharPtr (p AS LONG, target AS LONG) AS LONG
    DIM e AS LONG = LineEnd(p)
    DIM col AS LONG = 0
    WHILE p < e
        DIM nextCol AS LONG = NextColumn(col, buffer[p])
        IF nextCol > target THEN EXIT WHILE
        col = nextCol
        p += 1
    WEND
    RETURN p
END FUNCTION

' How many line ends there are from one place up to another.
FUNCTION TEditor.CountLines (from AS LONG, upTo AS LONG) AS LONG
    DIM n AS LONG = 0
    DIM i AS LONG = INSTR(from + 1, buffer, CHR(10))
    WHILE i > 0 ANDALSO i <= upTo
        n += 1
        i = INSTR(i + 1, buffer, CHR(10))
    WEND
    RETURN n
END FUNCTION

' Whether a character is part of a word: a letter, a digit or _.
FUNCTION TEditor.IsWordChar (c AS LONG) AS BOOLEAN
    DIM letter AS LONG = (c OR &H20) - ASC("a")
    RETURN (letter >= 0 ANDALSO letter < 26) ORELSE (c >= 48 ANDALSO c <= 57) ORELSE c = 95
END FUNCTION

' A line with its tabs turned into spaces, up to the next tab stop.
FUNCTION tvExpandTabs (BYREF text AS STRING, tabSize AS LONG) AS STRING
    IF INSTR(text, CHR(9)) = 0 THEN RETURN text
    DIM result AS STRING = ""
    FOR i AS LONG = 0 TO LEN(text) - 1
        IF text[i] = 9 THEN
            result &= SPACE(tabSize - LEN(result) MOD tabSize)
        ELSE
            result &= CHR(text[i])
        END IF
    NEXT
    RETURN result
END FUNCTION

' One line of the text on a row, from the first column shown, with the
' selection in the selected colour; p is the line's start, -1 past the
' text's end. The line goes in whole, then its selected part over it.
SUB TEditor.DrawLine (y AS LONG, p AS LONG)
    DIM normal AS TColorAttr = GetColor(1)
    DIM selected AS TColorAttr = GetColor(2)
    DIM b AS TDrawBuffer
    b.MoveChar(0, " ", normal, size.x)
    IF p >= 0 THEN
        DIM e AS LONG = LineEnd(p)
        DIM text AS STRING = tvExpandTabs(MID(buffer, p + 1, e - p), tabSize)
        b.MoveStr(0, MID(text, delta.x + 1, size.x), normal)
        IF selEnd > p ANDALSO selStart < e THEN
            DIM first AS LONG = CharPos(p, IIF(selStart > p, selStart, p)) - delta.x
            DIM last AS LONG = CharPos(p, IIF(selEnd < e, selEnd, e)) - delta.x
            IF first < 0 THEN first = 0
            IF last > size.x THEN last = size.x
            IF last > first THEN b.MoveStr(first, MID(text, delta.x + first + 1, last - first), selected)
        END IF
    END IF
    WriteLine(0, y, size.x, 1, b)
END SUB

' The lines shown, and the cursor at its place.
SUB TEditor.Draw ()
    DIM p AS LONG = drawPtr
    FOR y AS LONG = 0 TO size.y - 1
        DrawLine(y, p)
        IF p >= 0 THEN p = NextLine(p)
    NEXT
    SetCursor(curPos.x - delta.x, curPos.y - delta.y)
END SUB

' Measures the text: limit gets its widest line's columns and its lines.
SUB TEditor.TextSize ()
    DIM p AS LONG = 0
    limit = tvPoint(0, 1)
    DO
        DIM e AS LONG = LineEnd(p)
        DIM w AS LONG = e - p
        IF INSTR(MID(buffer, p + 1, w), CHR(9)) > 0 THEN w = CharPos(p, e)
        IF w > limit.x THEN limit.x = w
        IF e >= LEN(buffer) THEN EXIT DO
        limit.y += 1
        p = e + 1
    LOOP
END SUB

' Shows the text from a column and a line on; the cursor stays.
SUB TEditor.ScrollTo (x AS LONG, y AS LONG)
    IF y > limit.y - 1 THEN y = limit.y - 1
    IF y < 0 THEN y = 0
    IF x < 0 THEN x = 0
    IF x = delta.x ANDALSO y = delta.y THEN EXIT SUB
    drawPtr = LineMove(drawPtr, y - delta.y)
    delta   = tvPoint(x, y)
    DrawView()
END SUB

' Moves the view so that the cursor is in it.
SUB TEditor.TrackCursor ()
    DIM x AS LONG = delta.x
    DIM y AS LONG = delta.y
    IF curPos.y < y THEN y = curPos.y
    IF curPos.y >= y + size.y THEN y = curPos.y - size.y + 1
    IF curPos.x < x THEN x = curPos.x
    IF curPos.x >= x + size.x THEN x = curPos.x - size.x + 1
    ScrollTo(x, y)
END SUB

' After the cursor moved or the text changed: the cursor's place, the
' view following it, the scroll bars, the indicator and the commands.
SUB TEditor.Update ()
    drawPtr = LineStart(drawPtr)
    delta.y = CountLines(0, drawPtr)
    curPos  = tvPoint(CharPos(LineStart(curPtr), curPtr), CountLines(0, curPtr))
    TextSize()
    TrackCursor()
    IF vScrollBar <> 0 THEN
        DIM most AS LONG = limit.y - size.y
        vScrollBar->SetParams(delta.y, 0, IIF(most > delta.y, most, delta.y), size.y - 1, 1)
    END IF
    IF hScrollBar <> 0 THEN
        DIM most AS LONG = limit.x - size.x + 1
        hScrollBar->SetParams(delta.x, 0, IIF(most > delta.x, most, delta.x), size.x \ 2, 1)
    END IF
    IF indicator <> 0 THEN indicator->SetValue(curPos, modified)
    DrawView()
    IF Active() THEN UpdateCommands()
END SUB

' Whether the editor's commands are on: its window is active and it is
' the window's selected view.
FUNCTION TEditor.Active () AS BOOLEAN
    RETURN (state AND (sfActive OR sfSelected)) = (sfActive OR sfSelected)
END FUNCTION

' Enables a command while the editor is active and enable is true, else
' disables it.
SUB TEditor.SetCmdState (command AS LONG, enable AS BOOLEAN)
    IF enable ANDALSO Active() THEN
        EnableCommand(command)
    ELSE
        DisableCommand(command)
    END IF
END SUB

' The editing commands that can be done now: Cut, Copy and Clear with a
' selection, Paste with text in the clipboard, Undo with a change to
' undo, the others always.
SUB TEditor.UpdateCommands ()
    SetCmdState(cmUndo, canUndo)
    SetCmdState(cmCut, HasSelection())
    SetCmdState(cmCopy, HasSelection())
    SetCmdState(cmClear, HasSelection())
    SetCmdState(cmPaste, LEN(clipboard) > 0)
    SetCmdState(cmSelectAll, TRUE)
    SetCmdState(cmFind, TRUE)
    SetCmdState(cmReplace, TRUE)
    SetCmdState(cmSearchAgain, TRUE)
END SUB

' Active, the editor shows its scroll bars and indicator and enables its
' commands; else it hides them and disables its commands.
SUB TEditor.SetState (aState AS USHORT, enable AS BOOLEAN)
    BASE.SetState(aState, enable)
    IF aState AND sfActive THEN
        tvShowView(hScrollBar, enable)
        tvShowView(vScrollBar, enable)
        tvShowView(indicator, enable)
    END IF
    IF aState AND (sfActive OR sfSelected OR sfFocused) THEN UpdateCommands()
END SUB

' A new size: the view and the scroll bars' pages follow it.
SUB TEditor.ChangeBounds (BYREF bounds AS TRect)
    BASE.ChangeBounds(bounds)
    Update()
END SUB

' Going away: its commands go off if they were its.
SUB TEditor.ShutDown ()
    IF Active() THEN
        state AND= NOT sfActive
        UpdateCommands()
    END IF
    hScrollBar = 0
    vScrollBar = 0
    indicator  = 0
    BASE.ShutDown()
END SUB

' cmValid asks whether the editor could be made.
FUNCTION TEditor.Valid (command AS USHORT) AS BOOLEAN
    IF command = cmValid THEN RETURN isValid
    RETURN TRUE
END FUNCTION

' Selects from one place to another; the cursor goes to the start or the
' end, and up and down keep its column.
SUB TEditor.SetSelect (newStart AS LONG, newEnd AS LONG, curStart AS BOOLEAN)
    selStart = newStart
    selEnd   = newEnd
    curPtr   = IIF(curStart, newStart, newEnd)
    goalCol  = CharPos(LineStart(curPtr), curPtr)
END SUB

' Whether text is selected.
FUNCTION TEditor.HasSelection () AS BOOLEAN
    RETURN selEnd > selStart
END FUNCTION

' Inserts text at a place, kept for Undo; the cursor and the selection
' move with the text after it. False if the text would grow past
' bufSize: it then stays as it was.
FUNCTION TEditor.InsertAt (p AS LONG, BYREF s AS STRING) AS BOOLEAN
    DIM n AS LONG = LEN(s)
    IF bufSize > 0 ANDALSO LEN(buffer) + n > bufSize THEN
        editorDialog(edOutOfMemory, 0)
        RETURN FALSE
    END IF
    buffer = LEFT(buffer, p) & s & MID(buffer, p + 1)

    ' Typing on where the last change ended adds to it; else a new one.
    IF NOT canUndo ORELSE p <> undoPtr + insCount THEN
        canUndo  = TRUE
        undoPtr  = p
        insCount = 0
        delText  = ""
    END IF
    insCount += n
    IF curPtr >= p THEN curPtr += n
    IF selStart >= p THEN selStart += n
    IF selEnd >= p THEN selEnd += n
    modified = TRUE
    RETURN TRUE
END FUNCTION

' Deletes n bytes at a place, kept for Undo; the cursor and the selection
' move with the text. Deleting what was just typed takes it out of the
' change; deleting right before or at the change's place adds to what it
' deleted; anything else starts a new change.
SUB TEditor.DeleteRange (p AS LONG, n AS LONG)
    IF n > LEN(buffer) - p THEN n = LEN(buffer) - p
    IF n <= 0 THEN EXIT SUB
    DIM deleted AS STRING = MID(buffer, p + 1, n)
    IF canUndo ANDALSO p + n = undoPtr + insCount ANDALSO n <= insCount THEN
        insCount -= n
    ELSEIF canUndo ANDALSO insCount = 0 ANDALSO p + n = undoPtr THEN
        delText = deleted & delText
        undoPtr = p
    ELSEIF canUndo ANDALSO insCount = 0 ANDALSO p = undoPtr THEN
        delText &= deleted
    ELSE
        canUndo  = TRUE
        undoPtr  = p
        insCount = 0
        delText  = deleted
    END IF

    buffer   = LEFT(buffer, p) & MID(buffer, p + n + 1)
    curPtr   = tvShiftBack(curPtr, p, n)
    selStart = tvShiftBack(selStart, p, n)
    selEnd   = tvShiftBack(selEnd, p, n)
    drawPtr  = LineStart(tvShiftBack(drawPtr, p, n))
    modified = TRUE
END SUB

' Deletes the selection, if there is one.
SUB TEditor.DeleteSelect ()
    IF HasSelection() THEN
        DIM p AS LONG = selStart
        DeleteRange(p, selEnd - p)
        SetSelect(p, p, TRUE)
    END IF
END SUB

' Puts text in place of the selection; selected, or with the cursor after
' it. False if there is no room for it.
FUNCTION TEditor.InsertText (BYREF s AS STRING, selectText AS BOOLEAN) AS BOOLEAN
    DeleteSelect()
    DIM p AS LONG = curPtr
    IF NOT InsertAt(p, s) THEN RETURN FALSE
    IF selectText THEN
        SetSelect(p, p + LEN(s), FALSE)
    ELSE
        SetSelect(p + LEN(s), p + LEN(s), TRUE)
    END IF
    RETURN TRUE
END FUNCTION

' Starts over with a text: unchanged, nothing to undo, the cursor at its
' start.
SUB TEditor.SetText (BYREF s AS STRING)
    buffer   = s
    curPtr   = 0
    selStart = 0
    selEnd   = 0
    drawPtr  = 0
    goalCol  = 0
    delta    = tvPoint(0, 0)
    canUndo  = FALSE
    modified = FALSE
    Update()
END SUB

' Undoes the last change: what it inserted goes, what it deleted comes
' back, selected. Once only: there is no redo.
SUB TEditor.Undo ()
    IF NOT canUndo THEN EXIT SUB
    buffer = LEFT(buffer, undoPtr) & delText & MID(buffer, undoPtr + insCount + 1)
    SetSelect(undoPtr, undoPtr + LEN(delText), FALSE)
    IF drawPtr > LEN(buffer) THEN drawPtr = undoPtr
    canUndo  = FALSE
    modified = TRUE
END SUB
