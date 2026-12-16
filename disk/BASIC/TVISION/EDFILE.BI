' Turbo Vision for SIXTYFOUR OS BASIC: TMemo, TFileEditor and TEditWindow
' (tvision.bi). Files are loaded with CR LF line ends turned into LF, and
' saved with LF, as BASIC writes them.

' An empty memo.
CONSTRUCTOR TMemo ()
    CONSTRUCTOR(TRect(0, 0, 0, 0), 0, 0, 0, 0)
END CONSTRUCTOR

' A memo for up to aBufSize bytes of text.
CONSTRUCTOR TMemo (BYREF bounds AS TRect, aHScrollBar AS TScrollBar PTR, _
                   aVScrollBar AS TScrollBar PTR, aIndicator AS TIndicator PTR, _
                   aBufSize AS LONG)
    BASE(bounds, aHScrollBar, aVScrollBar, aIndicator, aBufSize)
END CONSTRUCTOR

' cpMemo: in a dialog's colours.
FUNCTION TMemo.GetPalette () AS STRING
    RETURN CHR(26, 27)
END FUNCTION

' TAB goes on to the dialog's next view; the rest is the editor's.
SUB TMemo.HandleEvent (BYREF event AS TEvent)
    IF event.what = evKeyDown ANDALSO event.keyDown.keyCode = kbTab THEN EXIT SUB
    BASE.HandleEvent(event)
END SUB

' The data: the text's length, a USHORT, then room for bufSize bytes.
FUNCTION TMemo.DataSize () AS LONG
    RETURN SIZEOF(USHORT) + bufSize
END FUNCTION

' Copies the text out: its length, then its bytes.
SUB TMemo.GetData (rec AS ANY PTR)
    DIM n AS LONG = LEN(buffer)
    *CAST(USHORT PTR, rec) = n
    DIM p AS UBYTE PTR = CAST(UBYTE PTR, rec) + SIZEOF(USHORT)
    FOR i AS LONG = 0 TO n - 1
        p[i] = buffer[i]
    NEXT
END SUB

' Copies a text in: its length, then its bytes, up to bufSize.
SUB TMemo.SetData (rec AS ANY PTR)
    DIM n AS LONG = *CAST(USHORT PTR, rec)
    IF n > bufSize THEN n = bufSize
    DIM p AS UBYTE PTR = CAST(UBYTE PTR, rec) + SIZEOF(USHORT)
    DIM s AS STRING = SPACE(n)
    FOR i AS LONG = 0 TO n - 1
        s[i] = p[i]
    NEXT
    SetText(s)
END SUB

' A text with each CR LF made an LF.
FUNCTION tvStripCR (BYREF s AS STRING) AS STRING
    DIM result AS STRING = ""
    DIM start AS LONG = 1
    DIM i AS LONG = INSTR(s, CHR(13, 10))
    WHILE i > 0
        result &= MID(s, start, i - start)
        start = i + 1
        i     = INSTR(start, s, CHR(13, 10))
    WEND
    RETURN result & MID(s, start)
END FUNCTION

' An empty file editor.
CONSTRUCTOR TFileEditor ()
    CONSTRUCTOR(TRect(0, 0, 0, 0), 0, 0, 0, "")
END CONSTRUCTOR

' An editor of a file: it holds the file's text, or for a file that does
' not exist yet (or "") an empty text that saving makes the file. If the
' file cannot be read, Valid(cmValid) is false.
CONSTRUCTOR TFileEditor (BYREF bounds AS TRect, aHScrollBar AS TScrollBar PTR, _
                         aVScrollBar AS TScrollBar PTR, aIndicator AS TIndicator PTR, _
                         BYREF aFileName AS STRING)
    BASE(bounds, aHScrollBar, aVScrollBar, aIndicator, 0)
    fileName = aFileName
    IF fileName <> "" THEN isValid = LoadFile()
END CONSTRUCTOR

' Reads the file into the editor; false, after saying so, if it cannot.
FUNCTION TFileEditor.LoadFile () AS BOOLEAN
    IF NOT FILEEXISTS(fileName) THEN RETURN TRUE
    DIM f AS LONG = FREEFILE
    ON LOCAL ERROR GOTO failed
    OPEN fileName FOR BINARY AS #f
    DIM s AS STRING = SPACE(LOF(f))
    GET #f, , s
    CLOSE #f
    SetText(tvStripCR(s))
    RETURN TRUE
failed:
    CLOSE #f
    DIM z AS ZSTRING * 256 = fileName
    editorDialog(edReadError, @z)
    RETURN FALSE
END FUNCTION

' Writes the text to the file, replacing what was in it; false, after
' saying so, if it cannot.
FUNCTION TFileEditor.SaveFile () AS BOOLEAN
    DIM f AS LONG = FREEFILE
    ON LOCAL ERROR GOTO failed
    OPEN fileName FOR OUTPUT AS #f
    PRINT #f, buffer;
    CLOSE #f
    modified = FALSE
    Update()
    RETURN TRUE
failed:
    CLOSE #f
    DIM z AS ZSTRING * 256 = fileName
    editorDialog(edCreateError, @z)
    RETURN FALSE
END FUNCTION

' Asks for a name, then saves under it; the window's title follows.
FUNCTION TFileEditor.SaveAs () AS BOOLEAN
    DIM z AS ZSTRING * 80 = fileName
    IF editorDialog(edSaveAs, @z) = cmCancel THEN RETURN FALSE
    fileName = z
    Message(owner, evBroadcast, cmUpdateTitle, 0)
    RETURN SaveFile()
END FUNCTION

' Saves to the file, or asks for a name for a new text.
FUNCTION TFileEditor.Save () AS BOOLEAN
    IF fileName = "" THEN RETURN SaveAs()
    RETURN SaveFile()
END FUNCTION

' Before the editor closes (or the program quits) with unsaved changes:
' asks whether to save them. Cancel keeps it open.
FUNCTION TFileEditor.Valid (command AS USHORT) AS BOOLEAN
    IF command = cmValid THEN RETURN isValid
    IF NOT modified THEN RETURN TRUE
    DIM z AS ZSTRING * 256 = fileName
    SELECT CASE editorDialog(IIF(fileName = "", edSaveUntitled, edSaveModify), @z)
    CASE cmYes
        RETURN Save()
    CASE cmNo
        modified = FALSE
        RETURN TRUE
    END SELECT
    RETURN FALSE
END FUNCTION

' cmSave and cmSaveAs, and the editor's own events.
SUB TFileEditor.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    IF event.what <> evCommand THEN EXIT SUB
    SELECT CASE event.message.command
    CASE cmSave: Save()
    CASE cmSaveAs: SaveAs()
    CASE ELSE: EXIT SUB
    END SELECT
    ClearEvent(event)
END SUB

' The editor's commands, and Save and Save as.
SUB TFileEditor.UpdateCommands ()
    BASE.UpdateCommands()
    SetCmdState(cmSave, TRUE)
    SetCmdState(cmSaveAs, TRUE)
END SUB

' An empty edit window.
CONSTRUCTOR TEditWindow ()
    CONSTRUCTOR(TRect(0, 0, 0, 0), "", 0)
END CONSTRUCTOR

' A window editing a file ("" for a new one): the editor fills it, its
' scroll bars and indicator are on the frame, shown while the window is
' active.
CONSTRUCTOR TEditWindow (BYREF bounds AS TRect, BYREF aFileName AS STRING, aNumber AS LONG)
    BASE(bounds, "", aNumber)
    options OR= ofTileable

    DIM h AS TScrollBar PTR = NEW TScrollBar(TRect(18, size.y - 1, size.x - 2, size.y))
    DIM v AS TScrollBar PTR = NEW TScrollBar(TRect(size.x - 1, 1, size.x, size.y - 1))
    DIM i AS TIndicator PTR = NEW TIndicator(TRect(2, size.y - 1, 16, size.y))
    h->Hide()
    v->Hide()
    i->Hide()
    Insert(h)
    Insert(v)
    Insert(i)

    DIM r AS TRect = GetExtent()
    r.Grow(-1, -1)
    editor = NEW TFileEditor(r, h, v, i, aFileName)
    Insert(editor)
END CONSTRUCTOR

' The file's name, or Untitled.
FUNCTION TEditWindow.GetTitle () AS STRING
    IF editor = 0 ORELSE editor->fileName = "" THEN RETURN "Untitled"
    RETURN editor->fileName
END FUNCTION

' When the file's name changes, the title does.
SUB TEditWindow.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    IF event.what = evBroadcast ANDALSO event.message.command = cmUpdateTitle THEN
        IF frame <> 0 THEN frame->DrawView()
        ClearEvent(event)
    END IF
END SUB

' Wide enough for the indicator and a scroll bar.
SUB TEditWindow.SizeLimits (BYREF min AS TPoint, BYREF max AS TPoint)
    BASE.SizeLimits(min, max)
    min.x = 23
END SUB
