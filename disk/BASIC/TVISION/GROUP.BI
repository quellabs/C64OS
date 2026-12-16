' Turbo Vision for SIXTYFOUR OS BASIC: TGroup (tvision.bi). Its views are
' kept in a ring: last->link is the first, the frontmost, and each view's
' link is the one behind it. Keys and commands go to the views in three
' phases (pre-process, the focused view, post-process), mouse events to the
' view under the mouse, broadcasts to all.

' An empty group at the top-left corner.
CONSTRUCTOR TGroup ()
    CONSTRUCTOR(TRect(0, 0, 0, 0))
END CONSTRUCTOR

' Sets up a group: empty, selectable, getting all kinds of events.
CONSTRUCTOR TGroup (BYREF bounds AS TRect)
    BASE(bounds)
    options   = ofSelectable
    eventMask = &HFFFF
END CONSTRUCTOR

' A group draws nothing of its own: tvPaint draws its views.
SUB TGroup.Draw ()
END SUB

' The frontmost view, or 0 if the group is empty.
FUNCTION TGroup.First () AS TView PTR
    IF last = 0 THEN RETURN 0
    RETURN last->link
END FUNCTION

' Links a view into the ring in front of another, or behind all with 0.
SUB TGroup.InsertView (p AS TView PTR, target AS TView PTR)
    p->owner = @THIS
    IF last = 0 THEN
        p->link = p
        last    = p
    ELSEIF target = 0 THEN
        p->link    = last->link
        last->link = p
        last       = p
    ELSE
        DIM before AS TView PTR = target->Prev()
        p->link      = target
        before->link = p
    END IF
END SUB

' Unlinks a view from the ring.
SUB TGroup.RemoveView (p AS TView PTR)
    IF last = 0 THEN EXIT SUB
    DIM before AS TView PTR = p->Prev()
    IF p->link = p THEN
        last = 0
    ELSE
        before->link = p->link
        IF last = p THEN last = before
    END IF
    p->link = 0
END SUB

' Puts a view into the group in front of another, centred if its options
' say so. It goes in hidden and is then shown, so the group's selection
' takes it in.
SUB TGroup.InsertBefore (p AS TView PTR, target AS TView PTR)
    IF p = 0 ORELSE p->owner <> 0 THEN EXIT SUB
    IF target <> 0 ANDALSO target->owner <> @THIS THEN EXIT SUB
    IF p->options AND ofCenterX THEN p->origin.x = (size.x - p->size.x) \ 2
    IF p->options AND ofCenterY THEN p->origin.y = (size.y - p->size.y) \ 2

    DIM saved AS USHORT = p->state
    p->state AND= NOT sfVisible
    InsertView(p, target)
    IF saved AND sfVisible THEN p->SetState(sfVisible, TRUE)
    IF state AND sfActive THEN p->SetState(sfActive, TRUE)
END SUB

' Puts a view into the group in front of all others.
SUB TGroup.Insert (p AS TView PTR)
    InsertBefore(p, First())
END SUB

' Takes a view out of the group; a visible view stays visible, to be shown
' when it is put in again.
SUB TGroup.Remove (p AS TView PTR)
    IF p = 0 ORELSE p->owner <> @THIS THEN EXIT SUB
    DIM visible AS BOOLEAN = (p->state AND sfVisible) <> 0
    p->Hide()
    RemoveView(p)
    p->owner = 0
    IF visible THEN p->state OR= sfVisible
    IF current = p THEN current = 0
    tvCursorMoved = TRUE
END SUB

' Gives a view the event, if the group's phase and the view's options and
' event mask say it gets it.
SUB TGroup.PassEvent (p AS TView PTR, BYREF event AS TEvent)
    IF p = 0 THEN EXIT SUB
    IF (p->state AND sfDisabled) ANDALSO (event.what AND (evMouse OR evKeyDown OR evCommand)) THEN EXIT SUB
    IF phase = phPreProcess ANDALSO (p->options AND ofPreProcess) = 0 THEN EXIT SUB
    IF phase = phPostProcess ANDALSO (p->options AND ofPostProcess) = 0 THEN EXIT SUB
    IF event.what AND p->eventMask THEN p->HandleEvent(event)
END SUB

' Gives the event to each view, front to back. A view may take itself out
' of the group meanwhile: the next one is known before.
SUB tvPassToAll (g AS TGroup PTR, BYREF event AS TEvent)
    DIM term AS TView PTR = g->last
    IF term = 0 THEN EXIT SUB
    DIM p AS TView PTR = term->link
    DO
        DIM nxt AS TView PTR = p->link
        DIM done AS BOOLEAN = (p = term)
        g->PassEvent(p, event)
        IF done ORELSE g->last = 0 THEN EXIT SUB
        p = nxt
    LOOP
END SUB

' Keys and commands go to the views that pre-process, the current view,
' and the views that post-process; mouse events to the view under the
' mouse; broadcasts to all.
SUB TGroup.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    IF event.what AND (evKeyDown OR evCommand) THEN
        phase = phPreProcess
        tvPassToAll(@THIS, event)
        phase = phFocused
        PassEvent(current, event)
        phase = phPostProcess
        tvPassToAll(@THIS, event)
    ELSEIF event.what AND evMouse THEN
        phase = phFocused
        DIM p AS TView PTR = First()
        WHILE p <> 0 ANDALSO NOT p->ContainsMouse(event)
            p = p->NextView()
        WEND
        PassEvent(p, event)
    ELSE
        phase = phFocused
        tvPassToAll(@THIS, event)
    END IF
END SUB

' Handles events until the group ends modally with a command its views
' agree to.
FUNCTION TGroup.Execute () AS USHORT
    DO
        endState = 0
        DO
            DIM event AS TEvent
            GetEvent(event)
            HandleEvent(event)
        LOOP WHILE endState = 0
    LOOP UNTIL Valid(endState)
    RETURN endState
END FUNCTION

' Ends this group, if it is the modal one, with a command.
SUB TGroup.EndModal (command AS USHORT)
    IF state AND sfModal THEN
        endState = command
    ELSE
        BASE.EndModal(command)
    END IF
END SUB

' Runs a view modally in the group until it ends: it gets the events, and
' the commands enabled before come back after. Gives the command it ended
' with.
FUNCTION TGroup.ExecView (p AS TView PTR) AS USHORT
    IF p = 0 THEN RETURN cmCancel
    DIM saveOptions AS USHORT = p->options
    DIM saveOwner AS TGroup PTR = p->owner
    DIM saveTop AS TView PTR = tvTopView
    DIM saveCurrent AS TView PTR = current
    DIM saveCommands AS TCommandSet
    GetCommands(saveCommands)

    ' The view becomes the modal one, and the group's current.
    tvTopView = p
    p->options AND= NOT ofSelectable
    p->SetState(sfModal, TRUE)
    SetCurrent(p, enterSelect)
    IF saveOwner = 0 THEN Insert(p)

    DIM result AS USHORT = p->Execute()

    ' Everything back as it was.
    IF saveOwner = 0 THEN Remove(p)
    SetCurrent(saveCurrent, leaveSelect)
    p->SetState(sfModal, FALSE)
    p->options = saveOptions
    tvTopView  = saveTop
    SetCommands(saveCommands)
    RETURN result
END FUNCTION

' Letting the focus go asks the current view; any other command asks all
' views.
FUNCTION TGroup.Valid (command AS USHORT) AS BOOLEAN
    IF command = cmReleasedFocus THEN
        IF current = 0 ORELSE (current->options AND ofValidate) = 0 THEN RETURN TRUE
        RETURN current->Valid(command)
    END IF
    DIM p AS TView PTR = First()
    WHILE p <> 0
        IF NOT p->Valid(command) THEN RETURN FALSE
        p = p->NextView()
    WEND
    RETURN TRUE
END FUNCTION

' Destroys the group's views.
SUB TGroup.ShutDown ()
    current = 0
    WHILE last <> 0
        Destroy(last)
    WEND
END SUB

' The help context of the focused view, or the group's own.
' A group's data is its views' data, one after the other, in the order
' they were put in.
FUNCTION TGroup.DataSize () AS LONG
    DIM total AS LONG = 0
    DIM p AS TView PTR = last
    WHILE p <> 0
        total += p->DataSize()
        p = IIF(p = First(), 0, p->Prev())
    WEND
    RETURN total
END FUNCTION

' Copies the views' data out, in the order they were put in.
SUB TGroup.GetData (rec AS ANY PTR)
    DIM at AS UBYTE PTR = rec
    DIM p AS TView PTR = last
    WHILE p <> 0
        p->GetData(at)
        at += p->DataSize()
        p = IIF(p = First(), 0, p->Prev())
    WEND
END SUB

' Sets the views' data, in the order they were put in.
SUB TGroup.SetData (rec AS ANY PTR)
    DIM at AS UBYTE PTR = rec
    DIM p AS TView PTR = last
    WHILE p <> 0
        p->SetData(at)
        at += p->DataSize()
        p = IIF(p = First(), 0, p->Prev())
    WEND
END SUB

FUNCTION TGroup.GetHelpCtx () AS USHORT
    IF current THEN
        DIM h AS USHORT = current->GetHelpCtx()
        IF h <> hcNoContext THEN RETURN h
    END IF
    RETURN BASE.GetHelpCtx()
END FUNCTION

' Whether a view can be selected: visible, enabled and selectable.
FUNCTION tvCanSelect (p AS TView PTR) AS BOOLEAN
    RETURN (p->state AND (sfVisible OR sfDisabled)) = sfVisible ANDALSO (p->options AND ofSelectable) <> 0
END FUNCTION

' Makes a view the group's current one: the old one loses its selection
' and focus, the new one gets them. enterSelect leaves the old one
' selected (a modal view starts), leaveSelect the new one unselected.
SUB TGroup.SetCurrent (p AS TView PTR, mode AS LONG)
    DIM old AS TView PTR = current
    IF old = p THEN EXIT SUB
    IF old <> 0 ANDALSO (state AND sfFocused) THEN old->SetState(sfFocused, FALSE)
    IF old <> 0 ANDALSO mode <> enterSelect THEN old->SetState(sfSelected, FALSE)
    IF p <> 0 ANDALSO mode <> leaveSelect THEN p->SetState(sfSelected, TRUE)
    current = p
    IF p <> 0 ANDALSO (state AND sfFocused) THEN p->SetState(sfFocused, TRUE)
END SUB

' Makes the frontmost view that can be selected the current one.
SUB TGroup.ResetCurrent ()
    DIM p AS TView PTR = First()
    WHILE p <> 0 ANDALSO NOT ((p->state AND sfVisible) <> 0 ANDALSO (p->options AND ofSelectable) <> 0)
        p = p->NextView()
    WEND
    SetCurrent(p, normalSelect)
END SUB

' The view after (or before) the current one that can be selected, or 0.
FUNCTION TGroup.FindNext (forwards AS BOOLEAN) AS TView PTR
    IF current = 0 THEN RETURN 0
    DIM p AS TView PTR = current
    DO
        IF forwards THEN p = p->link ELSE p = p->Prev()
    LOOP UNTIL tvCanSelect(p) ORELSE p = current
    IF p = current THEN RETURN 0
    RETURN p
END FUNCTION

' Selects the next view that can be selected, as TAB and SHIFT+TAB do in a
' dialog.
SUB TGroup.SelectNext (forwards AS BOOLEAN)
    DIM p AS TView PTR = FindNext(forwards)
    IF p THEN p->SelectView()
END SUB

' Focuses the next view that can be selected, if the current one lets the
' focus go.
FUNCTION TGroup.FocusNext (forwards AS BOOLEAN) AS BOOLEAN
    DIM p AS TView PTR = FindNext(forwards)
    IF p = 0 THEN RETURN TRUE
    RETURN p->Focus()
END FUNCTION

' Active and dragging go to all views, exposed to the visible ones,
' focused to the current one.
SUB TGroup.SetState (aState AS USHORT, enable AS BOOLEAN)
    BASE.SetState(aState, enable)
    IF aState AND (sfActive OR sfDragging OR sfExposed) THEN
        DIM p AS TView PTR = First()
        WHILE p <> 0
            IF aState <> sfExposed ORELSE (p->state AND sfVisible) THEN p->SetState(aState, enable)
            p = p->NextView()
        WEND
    END IF
    IF (aState AND sfFocused) ANDALSO current <> 0 THEN current->SetState(sfFocused, enable)
END SUB

' When the size changes, the group's views follow by their grow modes.
SUB TGroup.ChangeBounds (BYREF bounds AS TRect)
    DIM d AS TPoint = tvPoint(bounds.b.x - bounds.a.x - size.x, bounds.b.y - bounds.a.y - size.y)
    SetBounds(bounds)
    IF d.x <> 0 ORELSE d.y <> 0 THEN
        DIM p AS TView PTR = First()
        WHILE p <> 0
            p->ChangeBounds(p->CalcBounds(d))
            p = p->NextView()
        WEND
    END IF
    DrawView()
END SUB
