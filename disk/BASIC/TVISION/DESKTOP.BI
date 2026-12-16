' Turbo Vision for SIXTYFOUR OS BASIC: the desktop and its background
' (tvision.bi).

' An empty background.
CONSTRUCTOR TBackground ()
    CONSTRUCTOR(TRect(0, 0, 0, 0), 32)
END CONSTRUCTOR

' A background filled with a pattern, following its owner's size.
CONSTRUCTOR TBackground (BYREF bounds AS TRect, aPattern AS UBYTE)
    BASE(bounds)
    growMode = gfGrowHiX OR gfGrowHiY
    pattern  = aPattern
END CONSTRUCTOR

' Fills the background with its pattern.
SUB TBackground.Draw ()
    DIM b AS TDrawBuffer
    b.MoveChar(0, CHR(pattern), GetColor(1), size.x)
    WriteLine(0, 0, size.x, size.y, b)
END SUB

' The background's colour is the application's first.
FUNCTION TBackground.GetPalette () AS STRING
    RETURN CHR(1)
END FUNCTION

' An empty desktop.
CONSTRUCTOR TDeskTop ()
    CONSTRUCTOR(TRect(0, 0, 0, 0))
END CONSTRUCTOR

' A desktop with the style's background, following its owner's size.
CONSTRUCTOR TDeskTop (BYREF bounds AS TRect)
    BASE(bounds)
    growMode   = gfGrowHiX OR gfGrowHiY
    background = NEW TBackground(GetExtent(), tvStyle.desktop)
    Insert(background)
END CONSTRUCTOR

' cmNext brings the window at the back to the front; cmPrev sends the one
' in front to the back, just before the background.
SUB TDeskTop.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    IF event.what <> evCommand THEN EXIT SUB

    IF event.message.command = cmNext THEN
        IF Valid(cmReleasedFocus) THEN SelectNext(FALSE)
    ELSEIF event.message.command = cmPrev THEN
        IF current <> 0 ANDALSO Valid(cmReleasedFocus) THEN current->PutInFrontOf(background)
    ELSE
        EXIT SUB
    END IF
    ClearEvent(event)
END SUB
