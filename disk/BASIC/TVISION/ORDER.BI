' Turbo Vision for SIXTYFOUR OS BASIC: which view is in front and which is
' selected (tvision.bi): selecting, focusing, putting a view in front of
' another, and walking an owner's ring.

' The view behind this one in its owner, or 0 for the last.
FUNCTION TView.NextView () AS TView PTR
    IF owner = 0 ORELSE @THIS = owner->last THEN RETURN 0
    RETURN link
END FUNCTION

' The view in front of this one in its owner's ring; the first's is the
' last.
FUNCTION TView.Prev () AS TView PTR
    DIM p AS TView PTR = @THIS
    WHILE p->link <> @THIS
        p = p->link
    WEND
    RETURN p
END FUNCTION

' The modal view events go to.
FUNCTION TView.TopView () AS TView PTR
    IF tvTopView THEN RETURN tvTopView
    DIM v AS TView PTR = @THIS
    WHILE v <> 0 ANDALSO (v->state AND sfModal) = 0
        v = v->owner
    WEND
    RETURN v
END FUNCTION

' Selects the view in its owner (Turbo Vision's select): makes it the
' current one, and the frontmost if it asks for that.
SUB TView.SelectView ()
    IF (options AND ofSelectable) = 0 THEN EXIT SUB
    IF options AND ofTopSelect THEN
        MakeFirst()
    ELSEIF owner THEN
        owner->SetCurrent(@THIS, normalSelect)
    END IF
END SUB

' Focuses the view: selects it in its owner and its owner in its owner, if
' the view that has the focus lets it go; FALSE if it does not.
FUNCTION TView.Focus () AS BOOLEAN
    IF (state AND (sfSelected OR sfModal)) ORELSE owner = 0 THEN RETURN TRUE
    IF NOT owner->Focus() THEN RETURN FALSE

    ' The current view may refuse to let the focus go.
    DIM current AS TView PTR = owner->current
    IF current <> 0 ANDALSO (current->options AND ofValidate) <> 0 THEN
        IF NOT current->Valid(cmReleasedFocus) THEN RETURN FALSE
    END IF
    SelectView()
    RETURN TRUE
END FUNCTION

' Puts the view in front of all others in its owner.
SUB TView.MakeFirst ()
    IF owner THEN PutInFrontOf(owner->First())
END SUB

' Puts the view in front of another in the same owner, or behind all with
' 0. A selectable view moved so becomes the current one if it is the
' frontmost.
SUB TView.PutInFrontOf (target AS TView PTR)
    IF owner = 0 ORELSE target = @THIS ORELSE target = NextView() THEN EXIT SUB
    IF target <> 0 ANDALSO target->owner <> owner THEN EXIT SUB

    DIM o AS TGroup PTR = owner
    o->RemoveView(@THIS)
    o->InsertView(@THIS, target)
    tvScreenDirty = TRUE
    IF options AND ofSelectable THEN o->ResetCurrent()
END SUB
