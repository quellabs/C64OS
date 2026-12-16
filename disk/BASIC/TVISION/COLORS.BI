' Turbo Vision for SIXTYFOUR OS BASIC: colours and styles (tvision.bi).
'
' A view's colour number goes through its palette to its owner's number,
' and so on up; the number that comes out at the top is an entry of the
' theme, which holds pairs of RGB colours. The classic theme is Turbo
' Vision's application colours (the palette layout in Borland's guide: 1
' the desktop, 2-7 menus and the status line, 8-15 blue windows, 16-23
' cyan windows, 24-31 grey windows, 32-63 dialogs and their controls), as
' VGA attributes turned into RGB. The Workbench theme gives the same
' entries in Amiga Workbench 1.3's blue, white, black and orange.
'
' The style (SetStyle) picks the theme and the characters views are drawn
' with: stWorkbench, the default, or stClassic, Turbo Vision's own look.

' The 16 colours of the EGA, which VGA attributes name.
DIM SHARED tvEgaColors(0 TO 15) AS ULONG = { _
    &H000000, &H0000AA, &H00AA00, &H00AAAA, &HAA0000, &HAA00AA, &HAA5500, &HAAAAAA, _
    &H555555, &H5555FF, &H55FF55, &H55FFFF, &HFF5555, &HFF55FF, &HFFFF55, &HFFFFFF }

' The classic colours, entries 1 to 63, as VGA attributes: background in
' the high nibble, text in the low one.
DIM SHARED tvClassicAttrs(1 TO 63) AS UBYTE = { _
    &H71, &H70, &H78, &H74, &H20, &H28, &H24, &H17, &H1F, &H1A, &H31, &H31, &H1E, &H71, &H1F, &H37, _
    &H3F, &H3A, &H13, &H13, &H3E, &H21, &H3F, &H70, &H7F, &H7A, &H13, &H13, &H70, &H7F, &H7E, &H70, _
    &H7F, &H7A, &H13, &H13, &H70, &H70, &H7F, &H7E, &H20, &H2B, &H2F, &H78, &H2E, &H70, &H30, &H3F, _
    &H3E, &H1F, &H2F, &H1A, &H20, &H72, &H31, &H31, &H30, &H2F, &H3E, &H31, &H13, &H38, &H00 }

CONST tvErrorAttr = &HCF ' bright white on red: a colour number out of range

' The Workbench theme's colours: Workbench 1.3's four pens, and a ghosted
' blue for what is disabled. What is chosen shows in the complement of its
' colours, as Intuition shows it: white on blue becomes black on orange.
CONST tvWbBlue   = &H0055AA
CONST tvWbWhite  = &HFFFFFF
CONST tvWbBlack  = &H000000
CONST tvWbOrange = &HFF8800
CONST tvWbGhost  = &H8CA8D0

' The Workbench colours, as text and background one after the other, in
' the classic theme's groups of entries. 1 the desktop; 2-7 menus: normal,
' disabled, shortcut, selected normal, disabled, shortcut.
DIM SHARED tvWorkbenchMenu(0 TO 13) AS ULONG = { _
    tvWbWhite, tvWbBlue, _
    tvWbBlue, tvWbWhite, tvWbGhost, tvWbWhite, tvWbBlack, tvWbWhite, _
    tvWbOrange, tvWbBlack, tvWbGhost, tvWbBlack, tvWbWhite, tvWbBlack }

' 8-15 (and 16-23, 24-31): passive frame, active frame, icons, scroll bar
' page, scroll bar arrows, text, selected text, reserved.
DIM SHARED tvWorkbenchWindow(0 TO 15) AS ULONG = { _
    tvWbWhite, tvWbBlue, tvWbWhite, tvWbBlue, tvWbOrange, tvWbBlue, tvWbWhite, tvWbBlue, _
    tvWbBlue, tvWbWhite, tvWbWhite, tvWbBlue, tvWbBlack, tvWbOrange, tvWbWhite, tvWbBlue }

' 32-36 frames, icons and scroll bars; 37 static text; 38-40 labels:
' normal, selected, shortcut; 41-46 buttons: normal, default, selected,
' disabled, shortcut, and what is around them; 47-49 clusters: normal,
' selected, shortcut; 50-52 input lines: text, selected text, arrows;
' 53-56 history: arrow, sides, scroll bar page and arrows; 57-60 lists:
' normal, focused, selected, divider; 61 the info pane; 62 a disabled
' cluster; 63 reserved.
DIM SHARED tvWorkbenchDialog(0 TO 63) AS ULONG = { _
    tvWbWhite, tvWbBlue, tvWbWhite, tvWbBlue, tvWbOrange, tvWbBlue, tvWbWhite, tvWbBlue, _
    tvWbBlue, tvWbWhite, _
    tvWbWhite, tvWbBlue, _
    tvWbWhite, tvWbBlue, tvWbWhite, tvWbBlue, tvWbOrange, tvWbBlue, _
    tvWbBlue, tvWbWhite, tvWbBlue, tvWbWhite, tvWbBlue, tvWbWhite, tvWbGhost, tvWbWhite, _
    tvWbBlack, tvWbWhite, tvWbOrange, tvWbBlue, _
    tvWbWhite, tvWbBlue, tvWbWhite, tvWbBlue, tvWbOrange, tvWbBlue, _
    tvWbWhite, tvWbBlack, tvWbBlack, tvWbOrange, tvWbOrange, tvWbBlack, _
    tvWbBlue, tvWbWhite, tvWbWhite, tvWbBlue, tvWbWhite, tvWbBlue, tvWbBlue, tvWbWhite, _
    tvWbWhite, tvWbBlue, tvWbBlack, tvWbOrange, tvWbBlue, tvWbWhite, tvWbWhite, tvWbBlue, _
    tvWbWhite, tvWbBlue, _
    tvWbGhost, tvWbBlue, _
    tvWbWhite, tvWbBlue }

' A VGA attribute's colours.
FUNCTION tvColorFromAttr (attr AS LONG) AS TColorAttr
    DIM c AS TColorAttr
    c.fg = tvEgaColors(attr AND &H0F)
    c.bg = tvEgaColors((attr SHR 4) AND &H07)
    RETURN c
END FUNCTION

' Makes the theme Turbo Vision's classic colours.
SUB tvThemeClassic ()
    FOR i AS LONG = 0 TO 255
        DIM attr AS LONG = tvErrorAttr
        IF i >= 1 ANDALSO i <= 63 THEN attr = tvClassicAttrs(i)
        tvTheme(i) = tvColorFromAttr(attr)
    NEXT
END SUB

' Puts a group of colours, text and background one after the other, into
' the theme from an entry on.
SUB tvPutColors (first AS LONG, colors() AS ULONG)
    FOR i AS LONG = 0 TO (UBOUND(colors) - LBOUND(colors) + 1) \ 2 - 1
        tvTheme(first + i).fg = colors(LBOUND(colors) + 2 * i)
        tvTheme(first + i).bg = colors(LBOUND(colors) + 2 * i + 1)
    NEXT
END SUB

' Makes the theme the Workbench colours: white on blue. The three kinds of
' window look the same.
SUB tvThemeWorkbench ()
    FOR i AS LONG = 0 TO 255
        tvTheme(i) = tvColorFromAttr(tvErrorAttr)
    NEXT
    tvPutColors(1, tvWorkbenchMenu())
    tvPutColors(8, tvWorkbenchWindow())
    tvPutColors(16, tvWorkbenchWindow())
    tvPutColors(24, tvWorkbenchWindow())
    tvPutColors(32, tvWorkbenchDialog())
END SUB

' Picks the look: stWorkbench (the default) or stClassic. Pick it before
' the program's Init: the desktop takes its pattern when it is made.
SUB SetStyle (style AS LONG)
    tvStyleSet = TRUE
    IF style = stClassic THEN
        tvStyle.name           = "classic"
        tvStyle.desktop        = &HB0 ' light shade
        tvStyle.vScroll        = CHR(&H1E, &H1F, &HB1, &HFE, &HB2)
        tvStyle.hScroll        = CHR(&H11, &H10, &HB1, &HFE, &HB2)
        tvStyle.boxFrameEdge   = FALSE
        tvStyle.roundedButtons = FALSE
        tvStyle.shadow         = tvPoint(2, 1)
        tvStyle.shadowAttr     = &H08 ' dark grey on black over what is there
        tvThemeClassic()
    ELSE
        tvStyle.name           = "Workbench"
        tvStyle.desktop        = ASC(" ")
        tvStyle.vScroll        = CHR(&H1E, &H1F, &HB0, &H20, &HB0)
        tvStyle.hScroll        = CHR(&H11, &H10, &HB0, &H20, &HB0)
        tvStyle.boxFrameEdge   = TRUE
        tvStyle.roundedButtons = TRUE
        tvStyle.shadow         = tvPoint(0, 0)
        tvStyle.shadowAttr     = &H00
        tvThemeWorkbench()
    END IF
END SUB

' A theme entry; the error colours for a number out of range.
FUNCTION tvThemeColor (index AS LONG) AS TColorAttr
    IF index < 1 ORELSE index > 255 THEN RETURN tvColorFromAttr(tvErrorAttr)
    RETURN tvTheme(index)
END FUNCTION

' A view's colour (TView::getColor): its colour number mapped through its
' palette and its owners', up to the theme. A view or owner without a
' palette passes the number on as it is.
FUNCTION TView.GetColor (index AS LONG) AS TColorAttr
    DIM colour AS LONG = index
    DIM p AS TView PTR = @THIS
    WHILE p <> 0
        DIM pal AS STRING = p->GetPalette()
        IF LEN(pal) > 0 THEN
            IF colour < 1 ORELSE colour > LEN(pal) THEN RETURN tvColorFromAttr(tvErrorAttr)
            colour = pal[colour - 1]
            IF colour = 0 THEN RETURN tvColorFromAttr(tvErrorAttr)
        END IF
        p = p->owner
    WEND
    RETURN tvThemeColor(colour)
END FUNCTION
