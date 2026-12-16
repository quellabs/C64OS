' Turbo Vision for SIXTYFOUR OS BASIC: the screen, the keys and the mouse
' (tvision.bi).
'
' The views are drawn into a screen buffer (tvCh, tvFg, tvBg); tvScreenShow
' puts on the screen the cells that changed since it last did. On SIXTYFOUR
' OS the screen is text mode: the cells go into text memory with POKE ULONG
' (docs/memory-map.md), and the text and cursor the program found there
' are put back when it ends. Under FreeBASIC on a PC the program opens a
' window of 80 by 50 cells of the 8x8 font, and the cells are drawn into
' it, so the same program runs there too.

#if defined(__FB_WIN32__) or defined(__FB_UNIX__) or defined(__FB_DOS__)
    #define TV_FBC_WINDOW
#endif

CONST tvTextMemory = &H10000 ' SIXTYFOUR OS's text memory: 16 bytes a cell

' What the screen shows now, to put only the changes on it; and what the
' program found there, to put back.
DIM SHARED tvShownCh() AS UBYTE
DIM SHARED tvShownFg() AS ULONG
DIM SHARED tvShownBg() AS ULONG
DIM SHARED tvSavedCells() AS ULONG
DIM SHARED tvSavedCol AS LONG
DIM SHARED tvSavedRow AS LONG

' Sizes the screen buffer and the copy of what is shown, which starts as
' nothing that can be on it, so the first show puts every cell; all of
' the screen is to be drawn.
SUB tvScreenSize (cols AS LONG, rows AS LONG)
    tvScreenWidth  = cols
    tvScreenHeight = rows
    REDIM tvCh(0 TO cols * rows - 1)
    REDIM tvFg(0 TO cols * rows - 1)
    REDIM tvBg(0 TO cols * rows - 1)
    REDIM tvShownCh(0 TO cols * rows - 1)
    REDIM tvShownFg(0 TO cols * rows - 1)
    REDIM tvShownBg(0 TO cols * rows - 1)
    FOR i AS LONG = 0 TO cols * rows - 1
        tvShownFg(i) = &HFFFFFFFF
    NEXT
    tvDirty       = TRect(0, 0, cols, rows)
    tvPaintClip   = tvDirty
    tvScreenDirty = TRUE
END SUB

#ifdef TV_FBC_WINDOW

' Opens a window of 80 by 50 cells.
SUB tvScreenBegin ()
    SCREENRES 640, 400, 32
    WIDTH 80, 50
    tvScreenSize(80, 50)
END SUB

' Nothing to put back: the window closes when the program ends.
SUB tvScreenEnd ()
END SUB

' Draws the cells that changed in the part just drawn, a run of cells of
' the same colours at a time: their background, then their characters
' over it.
SUB tvScreenShow ()
    SCREENLOCK
    FOR y AS LONG = tvPaintClip.a.y TO tvPaintClip.b.y - 1
        DIM x AS LONG = tvPaintClip.a.x
        WHILE x < tvPaintClip.b.x
            DIM i AS LONG = y * tvScreenWidth + x
            IF tvCh(i) = tvShownCh(i) ANDALSO tvFg(i) = tvShownFg(i) ANDALSO tvBg(i) = tvShownBg(i) THEN
                x += 1
            ELSE
                ' The run: cells of the same colours from this changed one on.
                DIM text AS STRING
                DIM e AS LONG = x
                WHILE e < tvPaintClip.b.x ANDALSO tvFg(y * tvScreenWidth + e) = tvFg(i) _
                      ANDALSO tvBg(y * tvScreenWidth + e) = tvBg(i)
                    DIM j AS LONG = y * tvScreenWidth + e
                    text &= CHR(tvCh(j))
                    tvShownCh(j) = tvCh(j)
                    tvShownFg(j) = tvFg(j)
                    tvShownBg(j) = tvBg(j)
                    e += 1
                WEND
                LINE (x * 8, y * 8)-(e * 8 - 1, y * 8 + 7), tvBg(i) OR &HFF000000, BF
                DRAW STRING (x * 8, y * 8), text, tvFg(i) OR &HFF000000
                x = e
            END IF
        WEND
    NEXT
    SCREENUNLOCK
END SUB

' Where the mouse is, in cells, and its buttons; FALSE without a mouse.
FUNCTION tvReadMouse (BYREF where AS TPoint, BYREF buttons AS LONG) AS BOOLEAN
    DIM AS LONG x, y, wheel
    IF GETMOUSE(x, y, wheel, buttons) <> 0 ORELSE x < 0 THEN RETURN FALSE
    where = tvPoint(x \ 8, y \ 8)
    RETURN TRUE
END FUNCTION

#else

' Takes the screen in text mode, its size from WIDTH, and puts its text and
' cursor aside.
SUB tvScreenBegin ()
    SCREEN 0
    DIM w AS LONG = WIDTH()
    tvScreenSize(LOWORD(w), HIWORD(w))
    tvSavedCol = POS() - 1
    tvSavedRow = CSRLIN() - 1
    REDIM tvSavedCells(0 TO tvScreenWidth * tvScreenHeight * 3 - 1)
    FOR i AS LONG = 0 TO tvScreenWidth * tvScreenHeight - 1
        tvSavedCells(3 * i)     = PEEK(ULONG, tvTextMemory + 16 * i)
        tvSavedCells(3 * i + 1) = PEEK(ULONG, tvTextMemory + 16 * i + 4)
        tvSavedCells(3 * i + 2) = PEEK(ULONG, tvTextMemory + 16 * i + 8)
    NEXT
END SUB

' Puts back the text and cursor the program found.
SUB tvScreenEnd ()
    FOR i AS LONG = 0 TO tvScreenWidth * tvScreenHeight - 1
        POKE ULONG, tvTextMemory + 16 * i, tvSavedCells(3 * i)
        POKE ULONG, tvTextMemory + 16 * i + 4, tvSavedCells(3 * i + 1)
        POKE ULONG, tvTextMemory + 16 * i + 8, tvSavedCells(3 * i + 2)
    NEXT
    LOCATE tvSavedRow + 1, tvSavedCol + 1, 1
END SUB

' Puts the cells that changed in the part just drawn into text memory,
' and the cursor where the focused view has it.
SUB tvScreenShow ()
    FOR y AS LONG = tvPaintClip.a.y TO tvPaintClip.b.y - 1
        FOR i AS LONG = y * tvScreenWidth + tvPaintClip.a.x TO y * tvScreenWidth + tvPaintClip.b.x - 1
            IF tvCh(i) <> tvShownCh(i) ORELSE tvFg(i) <> tvShownFg(i) ORELSE tvBg(i) <> tvShownBg(i) THEN
                POKE ULONG, tvTextMemory + 16 * i, tvCh(i)
                POKE ULONG, tvTextMemory + 16 * i + 4, tvFg(i)
                POKE ULONG, tvTextMemory + 16 * i + 8, tvBg(i)
                tvShownCh(i) = tvCh(i)
                tvShownFg(i) = tvFg(i)
                tvShownBg(i) = tvBg(i)
            END IF
        NEXT
    NEXT
    IF tvCursorOn THEN
        LOCATE tvCursor.y + 1, tvCursor.x + 1, 1
    ELSE
        LOCATE , , 0
    END IF
END SUB

' Where the mouse is, in cells (text mode gives them), and its buttons;
' FALSE without a mouse.
FUNCTION tvReadMouse (BYREF where AS TPoint, BYREF buttons AS LONG) AS BOOLEAN
    DIM AS LONG x, y, wheel
    IF GETMOUSE(x, y, wheel, buttons) <> 0 ORELSE x < 0 THEN RETURN FALSE
    where = tvPoint(x, y)
    RETURN TRUE
END FUNCTION

#endif

' Makes a key event of the next key, if one was pressed: a character is its
' code, any other key its scan code times 256 (INKEY gives it after
' CHR(255)). SHIFT held with it shows in the shift state.
FUNCTION tvReadKey (BYREF event AS TEvent) AS BOOLEAN
    DIM k AS STRING = INKEY
    IF LEN(k) = 0 THEN RETURN FALSE

    event.what = evKeyDown
    IF LEN(k) = 2 ANDALSO k[0] = 255 THEN
        event.keyDown.keyCode  = k[1] * 256
        event.keyDown.charCode = 0
    ELSE
        event.keyDown.keyCode  = k[0]
        event.keyDown.charCode = k[0]
    END IF
    event.keyDown.shiftState = IIF(MULTIKEY(&H2A) ORELSE MULTIKEY(&H36), kbShift, 0)
    RETURN TRUE
END FUNCTION

' Waits for the next frame, when nothing happened: SCREENSYNC in the
' FreeBASIC window; in text mode, where SCREENSYNC does not wait, a sleep
' as long as a frame of the 60 Hz timer that keys do not cut short.
SUB tvWait ()
#ifdef TV_FBC_WINDOW
    SCREENSYNC
#else
    SLEEP 17, 1
#endif
END SUB
