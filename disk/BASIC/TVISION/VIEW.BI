' Turbo Vision for SIXTYFOUR OS BASIC: TView's own behaviour, its state
' and cursor, events as a view sees them, and the commands that are
' enabled (tvision.bi).

' An empty view at the top-left corner.
CONSTRUCTOR TView ()
    CONSTRUCTOR(TRect(0, 0, 0, 0))
END CONSTRUCTOR

' Sets up a view: visible, at its bounds, taking clicks, keys and commands.
CONSTRUCTOR TView (BYREF bounds AS TRect)
    state     = sfVisible
    dragMode  = dmLimitLoY
    eventMask = evMouseDown OR evKeyDown OR evCommand
    SetBounds(bounds)
END CONSTRUCTOR

DESTRUCTOR TView ()
END DESTRUCTOR

' Fills the view with spaces in its first colour.
SUB TView.Draw ()
    DIM b AS TDrawBuffer
    b.MoveChar(0, " ", GetColor(1), size.x)
    WriteLine(0, 0, size.x, size.y, b)
END SUB

' A click on a selectable view selects it, and is used up by that unless
' the view takes the first click too.
SUB TView.HandleEvent (BYREF event AS TEvent)
    IF event.what <> evMouseDown THEN EXIT SUB
    IF (options AND ofSelectable) ANDALSO (state AND (sfSelected OR sfDisabled)) = 0 THEN
        SelectView()
        IF (options AND ofFirstClick) = 0 THEN ClearEvent(event)
    END IF
END SUB

' A plain view has no palette: its colour numbers are its owner's.
FUNCTION TView.GetPalette () AS STRING
    RETURN ""
END FUNCTION

' Sets or clears a state flag, and tells the owner and the screen what
' follows from it.
SUB TView.SetState (aState AS USHORT, enable AS BOOLEAN)
    ' The view is drawn again, shown or hidden, unless only its cursor
    ' changed; the cursor is put again in any case.
    IF (aState AND NOT (sfCursorVis OR sfCursorIns)) <> 0 THEN tvMarkView(@THIS)
    IF enable THEN state OR= aState ELSE state AND= NOT aState
    tvCursorMoved = TRUE
    IF owner = 0 THEN EXIT SUB

    ' A view shown or hidden changes what the owner's selection can be.
    IF aState = sfVisible THEN
        IF owner->state AND sfExposed THEN SetState(sfExposed, enable)
        IF options AND ofSelectable THEN owner->ResetCurrent()
    ELSEIF aState = sfFocused THEN
        Message(owner, evBroadcast, IIF(enable, cmReceivedFocus, cmReleasedFocus), @THIS)
    END IF
END SUB

' Takes the new place and size.
SUB TView.ChangeBounds (BYREF bounds AS TRect)
    SetBounds(bounds)
    DrawView()
END SUB

' A view may be from nothing up to its owner's size.
SUB TView.SizeLimits (BYREF min AS TPoint, BYREF max AS TPoint)
    min = tvPoint(0, 0)
    IF owner THEN max = owner->size ELSE max = tvPoint(&H7FFF, &H7FFF)
END SUB

' A plain view agrees to everything.
FUNCTION TView.Valid (command AS USHORT) AS BOOLEAN
    RETURN TRUE
END FUNCTION

' Ends the modal view the program runs.
SUB TView.EndModal (command AS USHORT)
    DIM top AS TView PTR = TopView()
    IF top <> 0 ANDALSO top <> @THIS THEN top->EndModal(command)
END SUB

' A plain view is not modal.
FUNCTION TView.Execute () AS USHORT
    RETURN cmCancel
END FUNCTION

' Gives back what the view holds before it goes: nothing, for a plain one.
SUB TView.ShutDown ()
END SUB

' The view's help context; a dragged view's is hcDragging.
FUNCTION TView.GetHelpCtx () AS USHORT
    IF state AND sfDragging THEN RETURN hcDragging
    RETURN helpCtx
END FUNCTION

' The size of the view's data, which GetData and SetData copy: a plain
' view has none. A control's is its value, as a record of a dialog's.
FUNCTION TView.DataSize () AS LONG
    RETURN 0
END FUNCTION

' Copies the view's data out to a record.
SUB TView.GetData (rec AS ANY PTR)
END SUB

' Sets the view's data from a record.
SUB TView.SetData (rec AS ANY PTR)
END SUB

' Takes a view out of its owner, lets it give back what it holds, and
' deletes it (TObject::destroy).
SUB Destroy (p AS TView PTR)
    IF p = 0 THEN EXIT SUB
    IF p->owner THEN p->owner->Remove(p)
    p->ShutDown()
    DELETE p
END SUB

' Whether the view has all of some state flags.
FUNCTION TView.GetState (aState AS USHORT) AS BOOLEAN
    RETURN (state AND aState) = aState
END FUNCTION

' Shows the view.
SUB TView.Show ()
    IF (state AND sfVisible) = 0 THEN SetState(sfVisible, TRUE)
END SUB

' Hides the view.
SUB TView.Hide ()
    IF state AND sfVisible THEN SetState(sfVisible, FALSE)
END SUB

' Asks for the view to be drawn again before the next wait for an event.
SUB TView.DrawView ()
    tvMarkView(@THIS)
END SUB

' Moves the view's cursor.
SUB TView.SetCursor (x AS LONG, y AS LONG)
    cursor        = tvPoint(x, y)
    tvCursorMoved = TRUE
END SUB

' Shows the view's cursor while it is focused.
SUB TView.ShowCursor ()
    SetState(sfCursorVis, TRUE)
END SUB

' Hides the view's cursor.
SUB TView.HideCursor ()
    SetState(sfCursorVis, FALSE)
END SUB

' Makes the cursor a line: typing inserts.
SUB TView.NormalCursor ()
    SetState(sfCursorIns, FALSE)
END SUB

' Makes the cursor a block: typing overwrites.
SUB TView.BlockCursor ()
    SetState(sfCursorIns, TRUE)
END SUB

' Marks an event as dealt with, by this view.
SUB TView.ClearEvent (BYREF event AS TEvent)
    event.what            = evNothing
    event.message.infoPtr = @THIS
END SUB

' The next event, from the program.
SUB TView.GetEvent (BYREF event AS TEvent)
    application->GetEvent(event)
END SUB

' Puts an event back, to be the next one.
SUB TView.PutEvent (BYREF event AS TEvent)
    application->PutEvent(event)
END SUB

' Waits for a mouse event of some kinds, or the button going up; FALSE
' when it went up.
FUNCTION TView.MouseEvent (BYREF event AS TEvent, mask AS USHORT) AS BOOLEAN
    DO
        GetEvent(event)
    LOOP UNTIL event.what AND (mask OR evMouseUp)
    RETURN event.what <> evMouseUp
END FUNCTION

' Waits for a key.
SUB TView.KeyEvent (BYREF event AS TEvent)
    DO
        GetEvent(event)
    LOOP UNTIL event.what = evKeyDown
END SUB

' Sends a view a command or broadcast; gives what dealt with it (the
' infoPtr ClearEvent left), or 0 if nothing did.
FUNCTION Message (receiver AS TView PTR, aWhat AS USHORT, aCommand AS USHORT, _
                  aInfoPtr AS ANY PTR) AS ANY PTR
    IF receiver = 0 THEN RETURN 0
    DIM event AS TEvent
    event.what            = aWhat
    event.message.command = aCommand
    event.message.infoPtr = aInfoPtr
    receiver->HandleEvent(event)
    IF event.what = evNothing THEN RETURN event.message.infoPtr
    RETURN 0
END FUNCTION

' Whether a command is in the set: commands above 255 always are.
FUNCTION TCommandSet.Has (command AS LONG) AS BOOLEAN
    IF command < 0 ORELSE command > 255 THEN RETURN TRUE
    RETURN (bits(command \ 8) AND (1 SHL (command MOD 8))) <> 0
END FUNCTION

' Puts a command into the set.
SUB TCommandSet.EnableCmd (command AS LONG)
    IF command >= 0 ANDALSO command <= 255 THEN bits(command \ 8) OR= 1 SHL (command MOD 8)
END SUB

' Takes a command out of the set.
SUB TCommandSet.DisableCmd (command AS LONG)
    IF command >= 0 ANDALSO command <= 255 THEN bits(command \ 8) AND= NOT (1 SHL (command MOD 8))
END SUB

' Whether two sets hold the same commands.
FUNCTION TCommandSet.Equals (BYREF s AS TCommandSet) AS BOOLEAN
    FOR i AS LONG = 0 TO 31
        IF bits(i) <> s.bits(i) THEN RETURN FALSE
    NEXT
    RETURN TRUE
END FUNCTION

' Whether a command is enabled.
FUNCTION TView.CommandEnabled (command AS LONG) AS BOOLEAN
    RETURN tvCommands.Has(command)
END FUNCTION

' Enables a command; the program tells its views of the change.
SUB TView.EnableCommand (command AS LONG)
    IF NOT tvCommands.Has(command) THEN
        tvCommands.EnableCmd(command)
        tvCommandsChanged = TRUE
    END IF
END SUB

' Disables a command.
SUB TView.DisableCommand (command AS LONG)
    IF command <= 255 ANDALSO tvCommands.Has(command) THEN
        tvCommands.DisableCmd(command)
        tvCommandsChanged = TRUE
    END IF
END SUB

' Enables the commands of a set.
SUB TView.EnableCommands (BYREF commands AS TCommandSet)
    FOR c AS LONG = 0 TO 255
        IF commands.Has(c) THEN EnableCommand(c)
    NEXT
END SUB

' Disables the commands of a set.
SUB TView.DisableCommands (BYREF commands AS TCommandSet)
    FOR c AS LONG = 0 TO 255
        IF commands.Has(c) THEN DisableCommand(c)
    NEXT
END SUB

' The commands enabled now, to put back later.
SUB TView.GetCommands (BYREF commands AS TCommandSet)
    commands = tvCommands
END SUB

' Enables exactly the commands of a set.
SUB TView.SetCommands (BYREF commands AS TCommandSet)
    IF NOT tvCommands.Equals(commands) THEN
        tvCommands        = commands
        tvCommandsChanged = TRUE
    END IF
END SUB
