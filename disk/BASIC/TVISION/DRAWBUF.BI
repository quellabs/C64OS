' Turbo Vision for SIXTYFOUR OS BASIC: draw buffers (tvision.bi). A view
' fills a TDrawBuffer and writes it with TView.WriteLine. Writing past the
' buffer's ends does nothing. Texts with shortcuts mark them with tildes:
' "~F~ile" shows File with F in the highlight colour.

' Fills count cells with one character, from indent on.
SUB TDrawBuffer.MoveChar (indent AS LONG, c AS STRING, BYREF attr AS TColorAttr, count AS LONG)
    DIM code AS UBYTE = ASC(c)
    FOR i AS LONG = indent TO indent + count - 1
        IF i >= 0 ANDALSO i < maxViewWidth THEN
            ch(i) = code
            fg(i) = attr.fg
            bg(i) = attr.bg
        END IF
    NEXT
END SUB

' Writes a text from indent on; gives how many cells it took.
FUNCTION TDrawBuffer.MoveStr (indent AS LONG, BYREF s AS STRING, BYREF attr AS TColorAttr) AS LONG
    FOR n AS LONG = 0 TO LEN(s) - 1
        DIM i AS LONG = indent + n
        IF i >= 0 ANDALSO i < maxViewWidth THEN
            ch(i) = s[n]
            fg(i) = attr.fg
            bg(i) = attr.bg
        END IF
    NEXT
    RETURN LEN(s)
END FUNCTION

' Writes a text with tildes, which switch between the two colours and take
' no cell; gives how many cells it took.
FUNCTION TDrawBuffer.MoveCStr (indent AS LONG, BYREF s AS STRING, BYREF normal AS TColorAttr, _
                               BYREF highlight AS TColorAttr) AS LONG
    DIM highlit AS BOOLEAN = FALSE
    DIM n AS LONG = 0
    FOR k AS LONG = 0 TO LEN(s) - 1
        IF s[k] = ASC("~") THEN
            highlit = NOT highlit
        ELSE
            DIM i AS LONG = indent + n
            IF i >= 0 ANDALSO i < maxViewWidth THEN
                ch(i) = s[k]
                fg(i) = IIF(highlit, highlight.fg, normal.fg)
                bg(i) = IIF(highlit, highlight.bg, normal.bg)
            END IF
            n += 1
        END IF
    NEXT
    RETURN n
END FUNCTION

' Sets one cell's character, keeping its colours.
SUB TDrawBuffer.PutChar (indent AS LONG, c AS STRING)
    IF indent >= 0 ANDALSO indent < maxViewWidth THEN
        ch(indent) = ASC(c)
    END IF
END SUB

' Sets one cell's colours, keeping its character.
SUB TDrawBuffer.PutAttribute (indent AS LONG, BYREF attr AS TColorAttr)
    IF indent >= 0 ANDALSO indent < maxViewWidth THEN
        fg(indent) = attr.fg
        bg(indent) = attr.bg
    END IF
END SUB

' How many cells a text with tildes takes.
FUNCTION CStrLen (BYREF s AS STRING) AS LONG
    DIM n AS LONG = 0
    FOR k AS LONG = 0 TO LEN(s) - 1
        IF s[k] <> ASC("~") THEN n += 1
    NEXT
    RETURN n
END FUNCTION

' The shortcut of a text with tildes, in capitals: the first character
' between them; "" if it has none.
FUNCTION HotKey (BYREF s AS STRING) AS STRING
    DIM at AS LONG = INSTR(s, "~")
    IF at = 0 ORELSE at >= LEN(s) THEN RETURN ""
    RETURN UCASE(MID(s, at + 1, 1))
END FUNCTION
