' Turbo Vision for SIXTYFOUR OS BASIC: TStatusLine, the bottom row, with
' the keys that work now ("~F1~ Help") and a hint (tvision.bi). Which keys
' show depends on the help context of the view that has the focus: each
' definition covers a range of contexts. The program gives it every key
' first (TProgram.GetEvent), so its keys work wherever the focus is; a
' click on an item sends its command too.
'
'     NewStatusDef(0, &HFFFF, _
'         NewStatusKey("~Alt+X~ Exit", kbAltX, cmQuit, _
'         NewStatusKey("~F10~ Menu", kbF10, cmMenu, 0)), 0)

' The keys shown while the focused view's help context is from aMin to
' aMax.
FUNCTION NewStatusDef (aMin AS USHORT, aMax AS USHORT, aItems AS TStatusItem PTR, _
                       aNext AS TStatusDef PTR) AS TStatusDef PTR
    DIM d AS TStatusDef PTR = NEW TStatusDef
    d->min   = aMin
    d->max   = aMax
    d->items = aItems
    d->next  = aNext
    RETURN d
END FUNCTION

' A key and the command it sends; aText "" for one that does not show.
FUNCTION NewStatusKey (BYREF aText AS STRING, aKeyCode AS USHORT, aCommand AS USHORT, _
                       aNext AS TStatusItem PTR) AS TStatusItem PTR
    DIM k AS TStatusItem PTR = NEW TStatusItem
    k->text    = aText
    k->keyCode = aKeyCode
    k->command = aCommand
    k->next    = aNext
    RETURN k
END FUNCTION

CONSTRUCTOR TStatusLine ()
    BASE()
END CONSTRUCTOR

' A status line: one row, at the bottom as its owner grows, seeing keys
' before the focused view, and the broadcasts. It frees its definitions.
CONSTRUCTOR TStatusLine (BYREF bounds AS TRect, aDefs AS TStatusDef PTR)
    BASE(bounds)
    growMode = gfGrowLoY OR gfGrowHiX OR gfGrowHiY
    options OR= ofPreProcess
    eventMask OR= evBroadcast
    defs = aDefs
    Update()
END CONSTRUCTOR

' The status line colours: normal, disabled, shortcut; selected normal,
' disabled, shortcut.
FUNCTION TStatusLine.GetPalette () AS STRING
    RETURN CHR(2, 3, 4, 5, 6, 7)
END FUNCTION

' The text after the keys for a help context; none here. A program's own
' status line may give one.
FUNCTION TStatusLine.Hint (aHelpCtx AS USHORT) AS STRING
    RETURN ""
END FUNCTION

' The keys, one of them pressed, and the hint after them.
SUB TStatusLine.DrawSelect (selected AS TStatusItem PTR)
    DIM b AS TDrawBuffer
    DIM normal AS TColorAttr = GetColor(1)
    b.MoveChar(0, " ", normal, size.x)

    DIM i AS LONG = 0
    DIM t AS TStatusItem PTR = items
    WHILE t
        IF t->text <> "" THEN
            DIM length AS LONG = CStrLen(t->text)
            IF i + length < size.x THEN
                DIM pressedNow AS BOOLEAN = t = selected
                DIM tx AS LONG = IIF(pressedNow, 4, 1)
                DIM k AS LONG = IIF(pressedNow, 6, 3)
                IF NOT CommandEnabled(t->command) THEN
                    tx = IIF(pressedNow, 5, 2)
                    k  = tx
                END IF
                b.MoveChar(i, " ", GetColor(tx), length + 2)
                b.MoveCStr(i + 1, t->text, GetColor(tx), GetColor(k))
            END IF
            i += length + 2
        END IF
        t = t->next
    WEND

    ' The hint, after a line.
    DIM text AS STRING = Hint(helpCtx)
    shownHint = text
    IF text <> "" ANDALSO i < size.x - 2 THEN
        i += b.MoveStr(i, CHR(179) & " ", normal)
        b.MoveStr(i, text, normal)
    END IF
    WriteLine(0, 0, size.x, 1, b)
END SUB

' The keys and the hint.
SUB TStatusLine.Draw ()
    DrawSelect(pressed)
END SUB

' The key at a place on the status line, or none.
FUNCTION TStatusLine.ItemMouseIsIn (BYREF mouse AS TPoint) AS TStatusItem PTR
    IF mouse.y <> 0 THEN RETURN 0
    DIM i AS LONG = 0
    DIM t AS TStatusItem PTR = items
    WHILE t
        IF t->text <> "" THEN
            DIM k AS LONG = i + CStrLen(t->text) + 2
            IF mouse.x >= i ANDALSO mouse.x < k THEN RETURN t
            i = k
        END IF
        t = t->next
    WEND
    RETURN 0
END FUNCTION

' Follows the mouse while its button is down: the key under it shows
' pressed; letting go on one sends its command.
SUB TStatusLine.TrackItem (BYREF event AS TEvent)
    DO
        pressed = ItemMouseIsIn(MakeLocal(event.mouse.where))
        DrawView()
    LOOP WHILE MouseEvent(event, evMouseMove)

    DIM t AS TStatusItem PTR = pressed
    pressed = 0
    DrawView()
    IF t <> 0 ANDALSO CommandEnabled(t->command) THEN
        DIM c AS TEvent
        c.what            = evCommand
        c.message.command = t->command
        PutEvent(c)
    END IF
END SUB

' Clicks on keys, keys (turned into their commands in place), and drawing
' again when the enabled commands change.
SUB TStatusLine.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    IF event.what = evMouseDown THEN
        TrackItem(event)
        ClearEvent(event)
    ELSEIF event.what = evKeyDown THEN
        DIM t AS TStatusItem PTR = items
        WHILE t
            IF event.keyDown.keyCode = t->keyCode ANDALSO CommandEnabled(t->command) THEN
                event.what            = evCommand
                event.message.command = t->command
                event.message.infoPtr = 0
                EXIT SUB
            END IF
            t = t->next
        WEND
    ELSEIF event.what = evBroadcast ANDALSO event.message.command = cmCommandSetChanged THEN
        DrawView()
    END IF
END SUB

' Frees the definitions and their keys.
SUB TStatusLine.ShutDown ()
    DIM d AS TStatusDef PTR = defs
    WHILE d
        DIM nextDef AS TStatusDef PTR = d->next
        DIM t AS TStatusItem PTR = d->items
        WHILE t
            DIM nextItem AS TStatusItem PTR = t->next
            DELETE t
            t = nextItem
        WEND
        DELETE d
        d = nextDef
    WEND
    defs  = 0
    items = 0
    BASE.ShutDown()
END SUB

' Shows the keys for the focused view's help context, when that changed,
' and the hint, when that changed; the program calls it when it is idle.
SUB TStatusLine.Update ()
    DIM top AS TView PTR = TopView()
    DIM h AS USHORT = hcNoContext
    IF top THEN h = top->GetHelpCtx()
    IF items <> 0 ANDALSO h = helpCtx THEN
        IF Hint(helpCtx) <> shownHint THEN DrawView()
        EXIT SUB
    END IF
    helpCtx = h

    DIM d AS TStatusDef PTR = defs
    WHILE d <> 0 ANDALSO (h < d->min ORELSE h > d->max)
        d = d->next
    WEND
    items = 0
    IF d THEN items = d->items
    DrawView()
END SUB
