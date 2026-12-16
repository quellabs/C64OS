' Turbo Vision for SIXTYFOUR OS BASIC: TDialog, TStaticText, TButton and
' message boxes (tvision.bi).

' An empty dialog without a title.
CONSTRUCTOR TDialog ()
    CONSTRUCTOR(TRect(0, 0, 0, 0), "")
END CONSTRUCTOR

' A grey window without a number that moves and closes but does not size
' or zoom, and keeps its size when its owner's changes.
CONSTRUCTOR TDialog (BYREF bounds AS TRect, BYREF aTitle AS STRING)
    BASE(bounds, aTitle, wnNoNumber)
    growMode = 0
    flags    = wfMove OR wfClose
    palette  = wpGrayWindow
END CONSTRUCTOR

' cpGrayDialog: entries 32 to 63 of the program's palette.
FUNCTION TDialog.GetPalette () AS STRING
    DIM s AS STRING = SPACE(32)
    FOR i AS LONG = 0 TO 31
        s[i] = 32 + i
    NEXT
    RETURN s
END FUNCTION

' ESC cancels; RETURN asks the default button to press itself; while the
' dialog runs modally cmOK, cmCancel, cmYes and cmNo end it.
SUB TDialog.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    DIM sent AS TEvent
    IF event.what = evKeyDown ANDALSO event.keyDown.keyCode = kbEsc THEN
        sent.what            = evCommand
        sent.message.command = cmCancel
        PutEvent(sent)
        ClearEvent(event)
    ELSEIF event.what = evKeyDown ANDALSO event.keyDown.keyCode = kbEnter THEN
        sent.what            = evBroadcast
        sent.message.command = cmDefault
        PutEvent(sent)
        ClearEvent(event)
    ELSEIF event.what = evCommand ANDALSO (state AND sfModal) <> 0 THEN
        SELECT CASE event.message.command
        CASE cmOK, cmCancel, cmYes, cmNo
            EndModal(event.message.command)
            ClearEvent(event)
        END SELECT
    END IF
END SUB

' Cancelling is always allowed; anything else asks the views.
FUNCTION TDialog.Valid (command AS USHORT) AS BOOLEAN
    IF command = cmCancel THEN RETURN TRUE
    RETURN BASE.Valid(command)
END FUNCTION

' An empty static text.
CONSTRUCTOR TStaticText ()
    CONSTRUCTOR(TRect(0, 0, 0, 0), "")
END CONSTRUCTOR

' A static text.
CONSTRUCTOR TStaticText (BYREF bounds AS TRect, BYREF aText AS STRING)
    BASE(bounds)
    text = aText
END CONSTRUCTOR

' The static text colour.
FUNCTION TStaticText.GetPalette () AS STRING
    RETURN CHR(6)
END FUNCTION

' The text it shows.
SUB TStaticText.GetText (BYREF s AS STRING)
    s = text
END SUB

' Where the line from p on (from 0) ends: after the last word that fits,
' or at the width if one word is longer.
FUNCTION tvLineEnd (BYREF s AS STRING, p AS LONG, w AS LONG) AS LONG
    DIM start AS LONG = p
    DIM last AS LONG = p
    WHILE p < LEN(s) ANDALSO s[p] <> 10
        WHILE p < LEN(s) ANDALSO s[p] = 32
            p += 1
        WEND
        WHILE p < LEN(s) ANDALSO s[p] <> 32 ANDALSO s[p] <> 10
            p += 1
        WEND
        IF p - start > w THEN
            IF last > start THEN RETURN last
            RETURN start + w
        END IF
        last = p
    WEND
    RETURN p
END FUNCTION

' The text line by line, wrapped at spaces; CHR(3) at a line's start
' centres it and the lines after it up to the next CHR(10).
SUB TStaticText.Draw ()
    DIM s AS STRING
    GetText(s)
    DIM colour AS TColorAttr = GetColor(1)
    DIM p AS LONG = 0
    DIM center AS BOOLEAN = FALSE
    DIM b AS TDrawBuffer

    FOR y AS LONG = 0 TO size.y - 1
        b.MoveChar(0, " ", colour, size.x)
        IF p < LEN(s) THEN
            IF s[p] = 3 THEN
                center = TRUE
                p += 1
            END IF
            DIM e AS LONG = tvLineEnd(s, p, size.x)
            DIM x AS LONG = 0
            IF center THEN x = (size.x - (e - p)) \ 2
            b.MoveStr(x, MID(s, p + 1, e - p), colour)

            ' The next line starts after the spaces, or the line break.
            p = e
            WHILE p < LEN(s) ANDALSO s[p] = 32
                p += 1
            WEND
            IF p < LEN(s) ANDALSO s[p] = 10 THEN
                center = FALSE
                p += 1
            END IF
        END IF
        WriteLine(0, y, size.x, 1, b)
    NEXT
END SUB

' An empty button.
CONSTRUCTOR TButton ()
    CONSTRUCTOR(TRect(0, 0, 0, 0), "", 0, bfNormal)
END CONSTRUCTOR

' A button: selectable, seeing keys before and after the focused view and
' broadcasts; disabled while its command is.
CONSTRUCTOR TButton (BYREF bounds AS TRect, BYREF aTitle AS STRING, aCommand AS USHORT, _
                     aFlags AS UBYTE)
    BASE(bounds)
    options   OR= ofSelectable OR ofFirstClick OR ofPreProcess OR ofPostProcess
    eventMask OR= evBroadcast
    title     = aTitle
    command   = aCommand
    flags     = aFlags
    amDefault = (aFlags AND bfDefault) <> 0
    IF NOT CommandEnabled(aCommand) THEN state OR= sfDisabled
END CONSTRUCTOR

' cpButton: normal, default and selected text, disabled, the shortcut
' (normal, default, selected), the shadow.
FUNCTION TButton.GetPalette () AS STRING
    RETURN CHR(10, 11, 12, 13, 14, 14, 14, 15)
END FUNCTION

' The text and shortcut colours the button is drawn in now.
SUB TButton.ButtonColors (BYREF text AS TColorAttr, BYREF shortcut AS TColorAttr)
    DIM t AS LONG = 1
    DIM k AS LONG = 5
    IF state AND sfDisabled THEN
        t = 4
        k = 4
    ELSEIF (state AND sfActive) <> 0 ANDALSO (state AND sfSelected) <> 0 THEN
        t = 3
        k = 7
    ELSEIF (state AND sfActive) <> 0 ANDALSO amDefault THEN
        t = 2
        k = 6
    END IF
    text     = GetColor(t)
    shortcut = GetColor(k)
END SUB

' Puts the title into a row, centred or at the left, from a column on;
' gives the column after it.
FUNCTION TButton.PutTitle (BYREF b AS TDrawBuffer, at AS LONG, BYREF text AS TColorAttr, _
                           BYREF shortcut AS TColorAttr) AS LONG
    DIM s AS LONG = size.x - 1
    DIM l AS LONG = (s - CStrLen(title) - 1) \ 2
    IF flags AND bfLeftJust THEN l = 1
    IF l < 1 THEN l = 1
    b.MoveCStr(at + l, title, text, shortcut)
    RETURN at + l + CStrLen(title)
END FUNCTION

' The button up or pressed down (TButton.drawState): the title on the
' middle row, the shadow right of it and below it; pressed, it moves a
' column right and loses its shadow. A style with round buttons draws
' them so instead.
SUB TButton.DrawState (isDown AS BOOLEAN)
    IF tvStyle.roundedButtons THEN
        DrawRounded(isDown)
        EXIT SUB
    END IF
    DIM AS TColorAttr text, shortcut
    ButtonColors(text, shortcut)
    DIM shadow AS TColorAttr = GetColor(8)
    DIM s AS LONG = size.x - 1
    DIM b AS TDrawBuffer

    FOR y AS LONG = 0 TO size.y - 2
        b.MoveChar(0, " ", text, size.x)
        b.PutAttribute(0, shadow)
        IF isDown THEN
            b.PutAttribute(1, shadow)
        ELSE
            b.PutAttribute(s, shadow)
            b.PutChar(s, IIF(y = 0, CHR(&HDC), CHR(&HDB)))
        END IF
        IF y = size.y \ 2 - 1 ANDALSO title <> "" THEN PutTitle(b, IIF(isDown, 2, 1), text, shortcut)
        WriteLine(0, y, size.x, 1, b)
    NEXT

    b.MoveChar(0, " ", shadow, 2)
    b.MoveChar(2, IIF(isDown, " ", CHR(&HDF)), shadow, s - 1)
    WriteLine(0, size.y - 1, size.x, 1, b)
END SUB

' The button with round ends, in the Workbench style: half blocks at
' either end. The focused button has a triangle inside either end; a
' pressed one is in the pressed colour (the text colour of colour 8). The
' last row is the dialog's background: there is no shadow.
SUB TButton.DrawRounded (isDown AS BOOLEAN)
    DIM AS TColorAttr text, shortcut
    ButtonColors(text, shortcut)
    DIM around AS TColorAttr = GetColor(8)
    DIM s AS LONG = size.x - 1
    DIM focused AS BOOLEAN = (state AND sfActive) <> 0 ANDALSO (state AND sfSelected) <> 0
    DIM b AS TDrawBuffer

    ' Pressed, the body takes the pressed colour; the ends follow it.
    IF isDown THEN
        text.bg     = around.fg
        shortcut.bg = around.fg
    END IF
    DIM ends AS TColorAttr
    ends.fg = text.bg
    ends.bg = around.bg

    FOR y AS LONG = 0 TO size.y - 2
        b.MoveChar(0, " ", text, size.x)
        b.MoveChar(0, CHR(&HDE), ends, 1)
        b.MoveChar(s, CHR(&HDD), ends, 1)
        IF y = size.y \ 2 - 1 ANDALSO title <> "" THEN
            DIM e AS LONG = PutTitle(b, 1, text, shortcut)
            IF focused ANDALSO e < s - 1 THEN
                b.PutChar(1, CHR(16))
                b.PutChar(s - 1, CHR(17))
            END IF
        END IF
        WriteLine(0, y, size.x, 1, b)
    NEXT
    b.MoveChar(0, " ", around, size.x)
    WriteLine(0, size.y - 1, size.x, 1, b)
END SUB

' The button as it is, up or pressed.
SUB TButton.Draw ()
    DrawState(down)
END SUB

' Presses the button: sends its command, as an event or a broadcast to its
' owner.
SUB TButton.Press ()
    Message(owner, evBroadcast, cmRecordHistory, 0)
    IF flags AND bfBroadcast THEN
        Message(owner, evBroadcast, command, @THIS)
        EXIT SUB
    END IF
    DIM e AS TEvent
    e.what            = evCommand
    e.message.command = command
    e.message.infoPtr = @THIS
    PutEvent(e)
END SUB

' Follows the mouse while its button is down: the button shows pressed
' while the mouse is on it, and is pressed if let go there.
SUB TButton.TrackMouse (BYREF event AS TEvent)
    DIM click AS TRect = TRect(1, 0, size.x, size.y - 1)
    DO
        DIM isOn AS BOOLEAN = click.Contains(MakeLocal(event.mouse.where))
        IF isOn <> down THEN
            down = isOn
            DrawView()
        END IF
    LOOP WHILE MouseEvent(event, evMouseMove)

    IF down THEN
        down = FALSE
        DrawView()
        Press()
    END IF
END SUB

' Whether a key presses the button: its shortcut with ALT, the shortcut
' alone after the focused view passed it on, or SPACE while it is focused.
FUNCTION TButton.Presses (BYREF event AS TEvent) AS BOOLEAN
    DIM c AS STRING = HotKey(title)
    IF c <> "" THEN
        IF event.keyDown.keyCode = GetAltCode(c) THEN RETURN TRUE
        IF owner->phase = phPostProcess ANDALSO UCASE(CHR(event.keyDown.charCode)) = c THEN
            RETURN TRUE
        END IF
    END IF
    RETURN (state AND sfFocused) <> 0 ANDALSO event.keyDown.charCode = 32
END FUNCTION

' The broadcasts a button answers: RETURN's default press, the default
' moving to and from a focused button, and its command being enabled or
' disabled.
SUB TButton.Broadcast (BYREF event AS TEvent)
    SELECT CASE event.message.command
    CASE cmDefault
        IF amDefault ANDALSO (state AND sfDisabled) = 0 THEN
            Press()
            ClearEvent(event)
        END IF
    CASE cmGrabDefault, cmReleaseDefault
        IF flags AND bfDefault THEN
            amDefault = event.message.command = cmReleaseDefault
            DrawView()
        END IF
    CASE cmCommandSetChanged
        SetState(sfDisabled, NOT CommandEnabled(command))
        DrawView()
    END SELECT
END SUB

' Clicks (on the button, not its shadow), keys and broadcasts.
SUB TButton.HandleEvent (BYREF event AS TEvent)
    DIM click AS TRect = TRect(1, 0, size.x - 1, size.y - 1)
    IF event.what = evMouseDown ANDALSO NOT click.Contains(MakeLocal(event.mouse.where)) THEN
        ClearEvent(event)
    END IF
    IF flags AND bfGrabFocus THEN BASE.HandleEvent(event)

    IF event.what = evMouseDown THEN
        IF (state AND sfDisabled) = 0 THEN TrackMouse(event)
        ClearEvent(event)
    ELSEIF event.what = evKeyDown ANDALSO Presses(event) THEN
        Press()
        ClearEvent(event)
    ELSEIF event.what = evBroadcast THEN
        Broadcast(event)
    END IF
END SUB

' A button that is not the default takes the default while it is focused.
SUB TButton.MakeDefault (enable AS BOOLEAN)
    IF (flags AND bfDefault) <> 0 ORELSE owner = 0 THEN EXIT SUB
    Message(owner, evBroadcast, IIF(enable, cmGrabDefault, cmReleaseDefault), @THIS)
    amDefault = enable
    DrawView()
END SUB

' Redraws when selected or active changes; focused, it takes the default.
SUB TButton.SetState (aState AS USHORT, enable AS BOOLEAN)
    BASE.SetState(aState, enable)
    IF aState AND (sfSelected OR sfActive) THEN DrawView()
    IF aState AND sfFocused THEN MakeDefault(enable)
END SUB

' The commands of a message box's buttons.
DIM SHARED tvBoxCommands(0 TO 3) AS USHORT = {cmYes, cmNo, cmOK, cmCancel}

' A message box's title, from its options' lowest two bits.
FUNCTION tvBoxTitle (i AS LONG) AS STRING
    SELECT CASE i AND 3
    CASE mfWarning
        RETURN "Warning"
    CASE mfError
        RETURN "Error"
    CASE mfInformation
        RETURN "Information"
    END SELECT
    RETURN "Confirm"
END FUNCTION

' The title of a message box's button: Yes, No, OK or Cancel.
FUNCTION tvBoxButton (i AS LONG) AS STRING
    SELECT CASE i
    CASE 0
        RETURN "~Y~es"
    CASE 1
        RETURN "~N~o"
    CASE 2
        RETURN "O~K~"
    END SELECT
    RETURN "Cancel"
END FUNCTION

' Puts the buttons the options name into a message box, centred in a row
' above its bottom line.
SUB tvAddBoxButtons (d AS TDialog PTR, aOptions AS USHORT)
    DIM buttons(0 TO 3) AS TButton PTR
    DIM count AS LONG = 0
    DIM w AS LONG = -2
    FOR i AS LONG = 0 TO 3
        IF aOptions AND (mfYesButton SHL i) THEN
            buttons(count) = NEW TButton(TRect(0, 0, 10, 2), tvBoxButton(i), tvBoxCommands(i), _
                                         bfNormal)
            count += 1
            w += 12
        END IF
    NEXT

    DIM x AS LONG = (d->size.x - w) \ 2
    FOR i AS LONG = 0 TO count - 1
        buttons(i)->origin = tvPoint(x, d->size.y - 3)
        d->Insert(buttons(i))
        x += 12
    NEXT
END SUB

' Shows a message box at a place and waits for the answer: the command of
' the button pressed, cmCancel if ESC.
FUNCTION MessageBoxRect (BYREF r AS TRect, BYREF msg AS STRING, aOptions AS USHORT) AS USHORT
    DIM d AS TDialog PTR = NEW TDialog(r, tvBoxTitle(aOptions))
    d->Insert(NEW TStaticText(TRect(3, 2, d->size.x - 2, d->size.y - 3), msg))
    tvAddBoxButtons(d, aOptions)
    d->SelectNext(FALSE)
    RETURN application->ExecuteDialog(d, 0)
END FUNCTION

' Shows a message box of 40 by 9 in the middle of the desktop and waits
' for the answer. aOptions gives the title (mfWarning, mfError,
' mfInformation, mfConfirmation) and the buttons (mfYesButton ...).
FUNCTION MessageBox (BYREF msg AS STRING, aOptions AS USHORT) AS USHORT
    DIM r AS TRect = TRect(0, 0, 40, 9)
    r.Move((deskTop->size.x - 40) \ 2, (deskTop->size.y - 9) \ 2)
    RETURN MessageBoxRect(r, msg, aOptions)
END FUNCTION
