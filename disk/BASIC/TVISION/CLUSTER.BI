' Turbo Vision for SIXTYFOUR OS BASIC: TLabel, and TCluster with its kinds
' TCheckBoxes and TRadioButtons (tvision.bi).

' An empty label.
CONSTRUCTOR TLabel ()
    CONSTRUCTOR(TRect(0, 0, 0, 0), "", 0)
END CONSTRUCTOR

' A label for a view; it sees keys before and after the focused view, and
' broadcasts, to follow the view's focus.
CONSTRUCTOR TLabel (BYREF bounds AS TRect, BYREF aText AS STRING, aLink AS TView PTR)
    BASE(bounds, aText)
    link      = aLink
    options   OR= ofPreProcess OR ofPostProcess
    eventMask OR= evBroadcast
END CONSTRUCTOR

' cpLabel: normal, selected, shortcut, selected shortcut.
FUNCTION TLabel.GetPalette () AS STRING
    RETURN CHR(7, 8, 9, 9)
END FUNCTION

' The text from the second column, bright while its view has the focus.
SUB TLabel.Draw ()
    DIM colour AS TColorAttr = GetColor(IIF(light, 2, 1))
    DIM b AS TDrawBuffer
    b.MoveChar(0, " ", colour, size.x)
    b.MoveCStr(1, text, colour, GetColor(IIF(light, 4, 3)))
    WriteLine(0, 0, size.x, 1, b)
END SUB

' Whether a key is the label's: ALT and its letter, or the letter alone
' after the focused view left it.
FUNCTION TLabel.IsLabelKey (BYREF event AS TEvent) AS BOOLEAN
    DIM c AS STRING = HotKey(text)
    IF c = "" THEN RETURN FALSE
    IF event.keyDown.keyCode = GetAltCode(c) THEN RETURN TRUE
    RETURN owner->phase = phPostProcess ANDALSO UCASE(CHR(event.keyDown.charCode)) = c
END FUNCTION

' A click or its key focuses its view; it follows that view getting and
' losing the focus.
SUB TLabel.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    IF event.what = evMouseDown ORELSE (event.what = evKeyDown ANDALSO IsLabelKey(event)) THEN
        IF link <> 0 ANDALSO (link->options AND ofSelectable) <> 0 THEN link->Focus()
        ClearEvent(event)
    ELSEIF event.what = evBroadcast ANDALSO link <> 0 ANDALSO _
           (event.message.command = cmReceivedFocus ORELSE _
            event.message.command = cmReleasedFocus) THEN
        light = (link->state AND sfFocused) <> 0
        DrawView()
    END IF
END SUB

' One string of a list of them, in front of the rest (aNext, or 0).
FUNCTION NewSItem (BYREF aStr AS STRING, aNext AS TSItem PTR) AS TSItem PTR
    DIM p AS TSItem PTR = NEW TSItem
    p->value = aStr
    p->next  = aNext
    RETURN p
END FUNCTION

' An empty cluster.
CONSTRUCTOR TCluster ()
    CONSTRUCTOR(TRect(0, 0, 0, 0), 0)
END CONSTRUCTOR

' A cluster of the strings of a list, which it frees: selectable, seeing
' keys before and after the focused view, with the cursor in its current
' item's box.
CONSTRUCTOR TCluster (BYREF bounds AS TRect, aStrings AS TSItem PTR)
    BASE(bounds)
    options OR= ofSelectable OR ofFirstClick OR ofPreProcess OR ofPostProcess
    state   OR= sfCursorVis
    WHILE aStrings <> 0
        DIM p AS TSItem PTR = aStrings
        REDIM PRESERVE strings(0 TO count)
        strings(count) = p->value
        count += 1
        aStrings = p->next
        DELETE p
    WEND
END CONSTRUCTOR

' cpCluster: normal, selected, shortcut, selected shortcut, disabled.
FUNCTION TCluster.GetPalette () AS STRING
    RETURN CHR(16, 17, 18, 18, 31)
END FUNCTION

' Whether an item is on: a kind of cluster tells.
FUNCTION TCluster.Mark (item AS LONG) AS BOOLEAN
    RETURN FALSE
END FUNCTION

' Presses an item: a kind of cluster tells what that does.
SUB TCluster.Press (item AS LONG)
END SUB

' Called when the arrows move to an item.
SUB TCluster.MovedTo (item AS LONG)
    sel = item
END SUB

' The width of a column: the widest item, its box and a space.
FUNCTION TCluster.ColumnWidth () AS LONG
    DIM w AS LONG = 0
    FOR i AS LONG = 0 TO count - 1
        IF CStrLen(strings(i)) > w THEN w = CStrLen(strings(i))
    NEXT
    RETURN w + 6
END FUNCTION

' The left column of an item's column.
FUNCTION TCluster.Column (item AS LONG) AS LONG
    RETURN item \ IIF(size.y < 1, 1, size.y) * ColumnWidth()
END FUNCTION

' An item's row.
FUNCTION TCluster.Row (item AS LONG) AS LONG
    RETURN item MOD IIF(size.y < 1, 1, size.y)
END FUNCTION

' Each row's items with their boxes and marks, the current one in the
' selected colours while the cluster has the focus, and the cursor in its
' box.
SUB TCluster.DrawBox (BYREF icon AS STRING, BYREF marker AS STRING)
    DIM focus AS BOOLEAN = (state AND sfFocused) <> 0
    FOR y AS LONG = 0 TO size.y - 1
        DIM b AS TDrawBuffer
        b.MoveChar(0, " ", GetColor(1), size.x)
        DIM i AS LONG = y
        WHILE i < count
            DIM x AS LONG = Column(i)
            IF x + 5 >= size.x THEN EXIT WHILE
            DIM isOn AS BOOLEAN = focus ANDALSO i = sel
            DIM colour AS TColorAttr = GetColor(IIF(isOn, 2, 1))
            b.MoveStr(x, icon, colour)
            IF Mark(i) THEN b.PutChar(x + 2, marker)
            b.MoveCStr(x + 5, strings(i), colour, GetColor(IIF(isOn, 4, 3)))
            i += size.y
        WEND
        WriteLine(0, y, size.x, 1, b)
    NEXT
    SetCursor(Column(sel) + 2, Row(sel))
END SUB

' The item at a place in the cluster, or -1.
FUNCTION TCluster.FindSel (BYREF p AS TPoint) AS LONG
    IF p.x < 0 ORELSE p.y < 0 ORELSE p.y >= size.y THEN RETURN -1
    DIM item AS LONG = p.x \ ColumnWidth() * size.y + p.y
    RETURN IIF(item < count, item, -1)
END FUNCTION

' A click: the item under it is pressed when the button is let go on it.
SUB TCluster.ClickItem (BYREF event AS TEvent)
    DIM item AS LONG = FindSel(MakeLocal(event.mouse.where))
    IF item < 0 THEN EXIT SUB
    sel = item
    DO
        DrawView()
    LOOP WHILE MouseEvent(event, evMouseMove)
    IF FindSel(MakeLocal(event.mouse.where)) = item THEN
        Press(item)
        DrawView()
    END IF
END SUB

' The item whose letter a key is: ALT with it, or the letter alone while
' the cluster has the focus or post-processes; -1 if none.
FUNCTION TCluster.ItemOfKey (BYREF event AS TEvent) AS LONG
    DIM c AS STRING = UCASE(CHR(event.keyDown.charCode))
    DIM alone AS BOOLEAN = (state AND sfFocused) <> 0 ORELSE owner->phase = phPostProcess
    FOR i AS LONG = 0 TO count - 1
        DIM h AS STRING = HotKey(strings(i))
        IF h <> "" ANDALSO (event.keyDown.keyCode = GetAltCode(h) ORELSE _
                            (alone ANDALSO c = h)) THEN RETURN i
    NEXT
    RETURN -1
END FUNCTION

' A key: the arrows move between items (round at the ends), SPACE presses
' the current one, an item's letter focuses the cluster, moves to the item
' and presses it.
FUNCTION TCluster.ClusterKey (BYREF event AS TEvent) AS BOOLEAN
    DIM hasFocus AS BOOLEAN = (state AND sfFocused) <> 0
    DIM rows AS LONG = IIF(size.y < 1, 1, size.y)
    DIM stepBy AS LONG = 0
    SELECT CASE event.keyDown.keyCode
    CASE kbUp: stepBy = -1
    CASE kbDown: stepBy = 1
    CASE kbLeft: stepBy = -rows
    CASE kbRight: stepBy = rows
    END SELECT
    IF hasFocus ANDALSO stepBy <> 0 THEN
        MovedTo(((sel + stepBy) MOD count + count) MOD count)
        RETURN TRUE
    END IF
    IF hasFocus ANDALSO event.keyDown.charCode = 32 THEN
        Press(sel)
        RETURN TRUE
    END IF

    DIM item AS LONG = ItemOfKey(event)
    IF item < 0 THEN RETURN FALSE
    Focus()
    sel = item
    Press(item)
    RETURN TRUE
END FUNCTION

' Clicks and keys.
SUB TCluster.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    IF count = 0 THEN EXIT SUB
    IF event.what = evMouseDown THEN
        ClickItem(event)
    ELSEIF event.what <> evKeyDown ORELSE NOT ClusterKey(event) THEN
        EXIT SUB
    END IF
    DrawView()
    ClearEvent(event)
END SUB

' The data: value, a USHORT.
FUNCTION TCluster.DataSize () AS LONG
    RETURN SIZEOF(USHORT)
END FUNCTION

' Copies the value out.
SUB TCluster.GetData (rec AS ANY PTR)
    *CAST(USHORT PTR, rec) = value
END SUB

' Copies a value in.
SUB TCluster.SetData (rec AS ANY PTR)
    value = *CAST(USHORT PTR, rec)
    DrawView()
END SUB

' Empty check boxes.
CONSTRUCTOR TCheckBoxes ()
    CONSTRUCTOR(TRect(0, 0, 0, 0), 0)
END CONSTRUCTOR

' Check boxes of the strings of a list.
CONSTRUCTOR TCheckBoxes (BYREF bounds AS TRect, aStrings AS TSItem PTR)
    BASE(bounds, aStrings)
END CONSTRUCTOR

' " [X] " boxes.
SUB TCheckBoxes.Draw ()
    DrawBox(" [ ] ", "X")
END SUB

' A box is on when its bit of value is.
FUNCTION TCheckBoxes.Mark (item AS LONG) AS BOOLEAN
    RETURN (value AND (1 SHL item)) <> 0
END FUNCTION

' Pressing a box turns it over.
SUB TCheckBoxes.Press (item AS LONG)
    value XOR= 1 SHL item
END SUB

' Empty radio buttons.
CONSTRUCTOR TRadioButtons ()
    CONSTRUCTOR(TRect(0, 0, 0, 0), 0)
END CONSTRUCTOR

' Radio buttons of the strings of a list.
CONSTRUCTOR TRadioButtons (BYREF bounds AS TRect, aStrings AS TSItem PTR)
    BASE(bounds, aStrings)
END CONSTRUCTOR

' " (*) " buttons, the dot CHR(7).
SUB TRadioButtons.Draw ()
    DrawBox(" ( ) ", CHR(7))
END SUB

' The button whose number value is is on.
FUNCTION TRadioButtons.Mark (item AS LONG) AS BOOLEAN
    RETURN item = value
END FUNCTION

' Pressing a button turns it on.
SUB TRadioButtons.Press (item AS LONG)
    value = item
END SUB

' Moving to a button turns it on.
SUB TRadioButtons.MovedTo (item AS LONG)
    sel   = item
    value = item
END SUB

' A value in: the button on becomes the current one.
SUB TRadioButtons.SetData (rec AS ANY PTR)
    BASE.SetData(rec)
    IF value < count THEN sel = value
END SUB
