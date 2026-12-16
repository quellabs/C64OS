' Turbo Vision for SIXTYFOUR OS BASIC: TStringCollection, TListViewer and
' TListBox (tvision.bi).

' The string at a place, from 0; "" past the end.
FUNCTION TStringCollection.At (index AS LONG) AS STRING
    IF index < 0 ORELSE index >= count THEN RETURN ""
    RETURN items(index)
END FUNCTION

' Puts a string in at a place, the ones from there on moving up.
SUB TStringCollection.AtInsert (index AS LONG, BYREF item AS STRING)
    REDIM PRESERVE items(0 TO count)
    FOR i AS LONG = count TO index + 1 STEP -1
        items(i) = items(i - 1)
    NEXT
    items(index) = item
    count += 1
END SUB

' Takes out the string at a place, the ones after it moving down.
SUB TStringCollection.AtDelete (index AS LONG)
    IF index < 0 ORELSE index >= count THEN EXIT SUB
    FOR i AS LONG = index TO count - 2
        items(i) = items(i + 1)
    NEXT
    count -= 1
    IF count = 0 THEN
        ERASE items
    ELSE
        REDIM PRESERVE items(0 TO count - 1)
    END IF
END SUB

' Looks for a string: true if it is there, at index; else index is where
' it would go.
FUNCTION TStringCollection.Search (BYREF key AS STRING, BYREF index AS LONG) AS BOOLEAN
    DIM lo AS LONG = 0
    DIM hi AS LONG = count - 1
    DIM found AS BOOLEAN = FALSE
    WHILE lo <= hi
        DIM m AS LONG = (lo + hi) \ 2
        IF items(m) < key THEN
            lo = m + 1
        ELSE
            hi = m - 1
            IF items(m) = key THEN
                found = TRUE
                IF NOT duplicates THEN lo = m
            END IF
        END IF
    WEND
    index = lo
    RETURN found
END FUNCTION

' Puts a string in its sorted place; one already there is not put in
' again unless duplicates is set.
SUB TStringCollection.Insert (BYREF item AS STRING)
    DIM index AS LONG
    IF Search(item, index) ANDALSO NOT duplicates THEN EXIT SUB
    AtInsert(index, item)
END SUB

' Where a string is, or -1.
FUNCTION TStringCollection.IndexOf (BYREF item AS STRING) AS LONG
    DIM index AS LONG
    IF Search(item, index) THEN RETURN index
    RETURN -1
END FUNCTION

' Takes out all strings.
SUB TStringCollection.FreeAll ()
    ERASE items
    count = 0
END SUB

' An empty list viewer.
CONSTRUCTOR TListViewer ()
    CONSTRUCTOR(TRect(0, 0, 0, 0), 1, 0, 0)
END CONSTRUCTOR

' A list viewer, empty, in columns, with scroll bars (or 0) it sets up.
CONSTRUCTOR TListViewer (BYREF bounds AS TRect, aNumCols AS LONG, aHScrollBar AS TScrollBar PTR, _
                         aVScrollBar AS TScrollBar PTR)
    BASE(bounds)
    options   OR= ofFirstClick OR ofSelectable
    eventMask OR= evBroadcast
    numCols    = IIF(aNumCols < 1, 1, aNumCols)
    hScrollBar = aHScrollBar
    vScrollBar = aVScrollBar
    IF vScrollBar <> 0 THEN
        DIM page AS LONG = IIF(numCols = 1, size.y - 1, Shown())
        vScrollBar->SetParams(0, 0, 0, IIF(page < 1, 1, page), 1)
    END IF
    IF hScrollBar <> 0 THEN
        hScrollBar->SetParams(0, 0, size.x \ numCols - 1, size.x \ numCols, 1)
    END IF
END CONSTRUCTOR

' cpListViewer: active, inactive, focused, selected, divider.
FUNCTION TListViewer.GetPalette () AS STRING
    RETURN CHR(26, 26, 27, 28, 29)
END FUNCTION

' An item's text: a descendant gives it.
FUNCTION TListViewer.GetText (item AS LONG, maxLen AS LONG) AS STRING
    RETURN ""
END FUNCTION

' Whether an item is selected: the focused one.
FUNCTION TListViewer.IsSelected (item AS LONG) AS BOOLEAN
    RETURN item = focused
END FUNCTION

' Tells the owner an item was chosen.
SUB TListViewer.SelectItem (item AS LONG)
    Message(owner, evBroadcast, cmListItemSelected, @THIS)
END SUB

' How many items the view shows at once.
FUNCTION TListViewer.Shown () AS LONG
    RETURN size.y * numCols
END FUNCTION

' The width of a column, its divider included.
FUNCTION TListViewer.ColumnWidth () AS LONG
    RETURN size.x \ numCols + 1
END FUNCTION

' One item in its cell of a row: in the colours of the focused, a
' selected or a normal item, from the horizontal bar's column on, then
' the column's divider.
SUB TListViewer.DrawItem (BYREF b AS TDrawBuffer, item AS LONG, x AS LONG, y AS LONG)
    DIM active AS BOOLEAN = (state AND (sfSelected OR sfActive)) = (sfSelected OR sfActive)
    DIM w AS LONG = ColumnWidth()
    DIM colour AS LONG = IIF(active, 1, 2)
    IF active ANDALSO item = focused ANDALSO range > 0 THEN
        colour = 3
        SetCursor(x + 1, y)
    ELSEIF item < range ANDALSO IsSelected(item) THEN
        colour = 4
    END IF

    b.MoveChar(x, " ", GetColor(colour), w)
    IF item < range THEN
        DIM indent AS LONG = 0
        IF hScrollBar <> 0 THEN indent = hScrollBar->value
        DIM s AS STRING = MID(GetText(item, 255), indent + 1, w - 2)
        b.MoveStr(x + 1, LEFT(s, size.x - x - 1), GetColor(colour))
    END IF
    IF x + w - 1 < size.x THEN b.MoveChar(x + w - 1, CHR(&HB3), GetColor(5), 1)
END SUB

' The items shown, column by column.
SUB TListViewer.Draw ()
    DIM w AS LONG = ColumnWidth()
    FOR y AS LONG = 0 TO size.y - 1
        DIM b AS TDrawBuffer
        FOR c AS LONG = 0 TO numCols - 1
            DrawItem(b, c * size.y + y + topItem, c * w, y)
        NEXT
        WriteLine(0, y, size.x, 1, b)
    NEXT
END SUB

' Focuses an item and scrolls it into view.
SUB TListViewer.FocusItem (item AS LONG)
    focused = item
    IF item < topItem THEN
        topItem = IIF(numCols = 1, item, item - item MOD size.y)
    ELSEIF item >= topItem + Shown() THEN
        IF numCols = 1 THEN
            topItem = item - size.y + 1
        ELSE
            topItem = item - item MOD size.y - size.y * (numCols - 1)
        END IF
    END IF
    IF vScrollBar <> 0 ANDALSO vScrollBar->value <> item THEN vScrollBar->SetValue(item)
    DrawView()
END SUB

' Focuses an item, kept in the list.
SUB TListViewer.FocusItemNum (item AS LONG)
    IF item >= range THEN item = range - 1
    IF item < 0 THEN item = 0
    IF item <> focused ORELSE range = 0 THEN FocusItem(item)
END SUB

' Sets how many items there are; the focus goes back to the first if it
' is past the end.
SUB TListViewer.SetRange (aRange AS LONG)
    range = aRange
    IF focused >= range THEN focused = 0
    IF vScrollBar <> 0 THEN
        DIM page AS LONG = Shown() - 1
        vScrollBar->SetParams(focused, 0, range - 1, IIF(page < 1, 1, page), 1)
    END IF
    DrawView()
END SUB

' The item under the mouse, or where dragging past an end leads.
FUNCTION TListViewer.ItemAtMouse (BYREF event AS TEvent) AS LONG
    DIM at AS TPoint = MakeLocal(event.mouse.where)
    IF at.y < 0 THEN RETURN focused - 1
    IF at.y >= size.y THEN RETURN focused + 1
    DIM c AS LONG = at.x \ ColumnWidth()
    IF c >= numCols THEN c = numCols - 1
    RETURN at.y + size.y * c + topItem
END FUNCTION

' A click: the focus follows the mouse while the button is held; a
' double click selects the item.
SUB TListViewer.ClickList (BYREF event AS TEvent)
    DIM twice AS BOOLEAN = event.mouse.doubleClick
    DO
        IF MouseInView(event.mouse.where) ORELSE event.what = evMouseAuto THEN
            FocusItemNum(ItemAtMouse(event))
        END IF
    LOOP WHILE MouseEvent(event, evMouseMove OR evMouseAuto)
    IF twice ANDALSO focused < range THEN SelectItem(focused)
END SUB

' The item a key moves the focus to.
FUNCTION TListViewer.KeyItem (BYREF event AS TEvent, BYREF target AS LONG) AS BOOLEAN
    SELECT CASE event.keyDown.keyCode
    CASE kbUp: target = focused - 1
    CASE kbDown: target = focused + 1
    CASE kbLeft, kbRight
        IF numCols = 1 THEN RETURN FALSE
        target = focused + IIF(event.keyDown.keyCode = kbLeft, -size.y, size.y)
    CASE kbPgUp: target = focused - Shown()
    CASE kbPgDn: target = focused + Shown()
    CASE kbHome: target = topItem
    CASE kbEnd: target = topItem + Shown() - 1
    CASE ELSE: RETURN FALSE
    END SELECT
    RETURN TRUE
END FUNCTION

' The scroll bars' broadcasts: clicked, the list is selected; moved, it
' follows them.
SUB TListViewer.ScrollBroadcast (BYREF event AS TEvent)
    DIM bar AS ANY PTR = event.message.infoPtr
    IF bar = 0 ORELSE (bar <> vScrollBar ANDALSO bar <> hScrollBar) THEN EXIT SUB
    IF event.message.command = cmScrollBarClicked ANDALSO (options AND ofSelectable) <> 0 THEN
        SelectView()
    ELSEIF event.message.command = cmScrollBarChanged THEN
        IF bar = vScrollBar THEN FocusItemNum(vScrollBar->value)
        DrawView()
    END IF
END SUB

' Clicks, keys and the scroll bars.
SUB TListViewer.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    DIM target AS LONG
    IF event.what = evMouseDown THEN
        ClickList(event)
        ClearEvent(event)
    ELSEIF event.what = evKeyDown ANDALSO event.keyDown.charCode = 32 ANDALSO focused < range THEN
        SelectItem(focused)
        ClearEvent(event)
    ELSEIF event.what = evKeyDown ANDALSO KeyItem(event, target) THEN
        FocusItemNum(target)
        ClearEvent(event)
    ELSEIF event.what = evBroadcast THEN
        ScrollBroadcast(event)
    END IF
END SUB

' An empty list box.
CONSTRUCTOR TListBox ()
    CONSTRUCTOR(TRect(0, 0, 0, 0), 1, 0)
END CONSTRUCTOR

' A list box, empty, in columns, with a vertical scroll bar (or 0).
CONSTRUCTOR TListBox (BYREF bounds AS TRect, aNumCols AS LONG, aScrollBar AS TScrollBar PTR)
    BASE(bounds, aNumCols, 0, aScrollBar)
END CONSTRUCTOR

' An item's string.
FUNCTION TListBox.GetText (item AS LONG, maxLen AS LONG) AS STRING
    IF list = 0 THEN RETURN ""
    RETURN LEFT(list->At(item), maxLen)
END FUNCTION

' Shows other strings, focusing the first; the ones before are freed.
SUB TListBox.NewList (aList AS TStringCollection PTR)
    IF list <> 0 ANDALSO list <> aList THEN DELETE list
    list    = aList
    focused = 0
    topItem = 0
    SetRange(IIF(aList <> 0, aList->count, 0))
    FocusItemNum(0)
END SUB

' The data: a TListBoxRec.
FUNCTION TListBox.DataSize () AS LONG
    RETURN SIZEOF(TListBoxRec)
END FUNCTION

' Copies the strings and the focused item out.
SUB TListBox.GetData (rec AS ANY PTR)
    DIM r AS TListBoxRec PTR = rec
    r->list      = list
    r->selection = focused
END SUB

' Takes the strings of a record and focuses its item.
SUB TListBox.SetData (rec AS ANY PTR)
    DIM r AS TListBoxRec PTR = rec
    NewList(r->list)
    FocusItemNum(r->selection)
END SUB
