' Turbo Vision for SIXTYFOUR OS BASIC: TEditor's keys, mouse, clipboard
' and searching (tvision.bi). The cursor keys move (up and down keep the
' column), with SHIFT they select; typing replaces the selection; RETURN
' indents like the line before; TAB puts spaces up to the next tab stop;
' INS switches overwriting. CTRL+Z, X, C, V, A, F, R and L are Undo, Cut,
' Copy, Paste, Select all, Find, Replace and Search again. A click puts
' the cursor, dragging selects, a double click selects a word.

' Switches overwriting on or off; the cursor is a block while it is on.
SUB TEditor.ToggleInsMode ()
    overwrite = NOT overwrite
    IF overwrite THEN
        BlockCursor()
    ELSE
        NormalCursor()
    END IF
END SUB

' Copies the selection to the clipboard.
SUB TEditor.ClipCopy ()
    IF HasSelection() THEN clipboard = MID(buffer, selStart + 1, selEnd - selStart)
END SUB

' Moves the selection to the clipboard.
SUB TEditor.ClipCut ()
    ClipCopy()
    DeleteSelect()
END SUB

' Puts the clipboard's text in place of the selection.
SUB TEditor.ClipPaste ()
    IF LEN(clipboard) > 0 THEN InsertText(clipboard, FALSE)
END SUB

' Carries out an editing command; false if it is not one of them.
FUNCTION TEditor.DoCommand (command AS USHORT) AS BOOLEAN
    SELECT CASE command
    CASE cmUndo: Undo()
    CASE cmCut: ClipCut()
    CASE cmCopy: ClipCopy()
    CASE cmPaste: ClipPaste()
    CASE cmClear: DeleteSelect()
    CASE cmSelectAll: SetSelect(0, LEN(buffer), FALSE)
    CASE cmFind: Find()
    CASE cmReplace: Replace()
    CASE cmSearchAgain: DoSearchReplace()
    CASE ELSE: RETURN FALSE
    END SELECT
    RETURN TRUE
END FUNCTION

' Where a cursor key moves the cursor to. PAGE UP and PAGE DOWN move the
' view with it.
FUNCTION TEditor.MovedTo (key AS LONG) AS LONG
    DIM page AS LONG = IIF(size.y > 1, size.y - 1, 1)
    DIM lines AS LONG = 0
    SELECT CASE key
    CASE kbUp: lines = -1
    CASE kbDown: lines = 1
    CASE kbPgUp: lines = -page
    CASE kbPgDn: lines = page
    CASE kbLeft: RETURN IIF(curPtr > 0, curPtr - 1, 0)
    CASE kbRight: RETURN IIF(curPtr < LEN(buffer), curPtr + 1, curPtr)
    CASE kbHome: RETURN LineStart(curPtr)
    CASE ELSE: RETURN LineEnd(curPtr)
    END SELECT
    IF key = kbPgUp ORELSE key = kbPgDn THEN drawPtr = LineMove(drawPtr, lines)
    RETURN CharPtr(LineMove(LineStart(curPtr), lines), goalCol)
END FUNCTION

' A cursor key: the cursor moves; with SHIFT the selection reaches from
' where selecting began to it, without SHIFT nothing is selected.
FUNCTION TEditor.MoveKey (BYREF event AS TEvent) AS BOOLEAN
    DIM key AS LONG = event.keyDown.keyCode
    SELECT CASE key
    CASE kbUp, kbDown, kbPgUp, kbPgDn, kbLeft, kbRight, kbHome, kbEnd
    CASE ELSE: RETURN FALSE
    END SELECT

    DIM anchor AS LONG = curPtr
    IF HasSelection() THEN anchor = IIF(curPtr = selStart, selEnd, selStart)
    DIM col AS LONG = goalCol
    DIM target AS LONG = MovedTo(key)
    IF event.keyDown.shiftState AND kbShift THEN
        SetSelect(IIF(anchor < target, anchor, target), IIF(anchor < target, target, anchor), _
                  target < anchor)
    ELSE
        SetSelect(target, target, TRUE)
    END IF
    IF key = kbUp ORELSE key = kbDown ORELSE key = kbPgUp ORELSE key = kbPgDn THEN goalCol = col
    RETURN TRUE
END FUNCTION

' RETURN: a new line; with auto indent it starts with the spaces and tabs
' its line had left of the cursor.
SUB TEditor.NewLine ()
    DIM indent AS STRING = ""
    IF autoIndent THEN
        DIM p AS LONG = LineStart(curPtr)
        DIM n AS LONG = 0
        WHILE p + n < curPtr ANDALSO (BufChar(p + n) = 32 ORELSE BufChar(p + n) = 9)
            n += 1
        WEND
        indent = MID(buffer, p + 1, n)
    END IF
    InsertText(CHR(10) & indent, FALSE)
END SUB

' TAB: spaces up to the next tab stop.
SUB TEditor.TabKey ()
    InsertText(SPACE(tabSize - CharPos(LineStart(curPtr), curPtr) MOD tabSize), FALSE)
END SUB

' BACKSPACE and DEL: the selection, or the character before or at the
' cursor.
SUB TEditor.DeleteKey (before AS BOOLEAN)
    IF HasSelection() THEN
        DeleteSelect()
        EXIT SUB
    END IF
    IF before ANDALSO curPtr > 0 THEN
        DeleteRange(curPtr - 1, 1)
    ELSEIF NOT before THEN
        DeleteRange(curPtr, 1)
    END IF
    SetSelect(curPtr, curPtr, TRUE)
END SUB

' The command CTRL with a letter gives, or 0.
FUNCTION TEditor.CtrlCommand (key AS LONG) AS USHORT
    SELECT CASE key
    CASE kbCtrlZ: RETURN cmUndo
    CASE kbCtrlX: RETURN cmCut
    CASE kbCtrlC: RETURN cmCopy
    CASE kbCtrlV: RETURN cmPaste
    CASE kbCtrlA: RETURN cmSelectAll
    CASE kbCtrlF: RETURN cmFind
    CASE kbCtrlR: RETURN cmReplace
    CASE kbCtrlL: RETURN cmSearchAgain
    END SELECT
    RETURN 0
END FUNCTION

' A key; false for one the editor does not take.
FUNCTION TEditor.KeyEditor (BYREF event AS TEvent) AS BOOLEAN
    DIM key AS LONG = event.keyDown.keyCode
    DIM command AS USHORT = CtrlCommand(key)
    IF command <> 0 THEN RETURN CommandEnabled(command) ANDALSO DoCommand(command)
    IF MoveKey(event) THEN RETURN TRUE

    IF key = kbEnter THEN
        NewLine()
    ELSEIF key = kbTab THEN
        TabKey()
    ELSEIF key = kbBack ORELSE key = kbDel THEN
        DeleteKey(key = kbBack)
    ELSEIF key = kbIns THEN
        ToggleInsMode()
    ELSEIF event.keyDown.charCode >= 32 THEN
        ' Overwriting replaces the character at the cursor, not a line end.
        IF overwrite ANDALSO NOT HasSelection() ANDALSO curPtr < LineEnd(curPtr) THEN
            DeleteRange(curPtr, 1)
        END IF
        InsertText(CHR(event.keyDown.charCode), FALSE)
    ELSE
        RETURN FALSE
    END IF
    RETURN TRUE
END FUNCTION

' The place in the text at a cell of the view, or beyond its edges.
FUNCTION TEditor.PositionAt (BYREF where AS TPoint) AS LONG
    DIM col AS LONG = delta.x + where.x
    RETURN CharPtr(LineMove(drawPtr, where.y), IIF(col < 0, 0, col))
END FUNCTION

' Selects the word at a place.
SUB TEditor.SelectWord (p AS LONG)
    DIM s AS LONG = p
    DIM e AS LONG = p
    WHILE s > 0 ANDALSO IsWordChar(BufChar(s - 1))
        s -= 1
    WEND
    WHILE e < LEN(buffer) ANDALSO IsWordChar(BufChar(e))
        e += 1
    WEND
    SetSelect(s, e, FALSE)
END SUB

' A click: the cursor goes there and dragging selects from there; past
' the edges the view follows. A double click selects a word.
SUB TEditor.ClickEditor (BYREF event AS TEvent)
    DIM anchor AS LONG = PositionAt(MakeLocal(event.mouse.where))
    IF event.mouse.doubleClick THEN
        SelectWord(anchor)
        Update()
        EXIT SUB
    END IF
    DO
        DIM p AS LONG = PositionAt(MakeLocal(event.mouse.where))
        SetSelect(IIF(anchor < p, anchor, p), IIF(anchor < p, p, anchor), p < anchor)
        Update()
    LOOP WHILE MouseEvent(event, evMouseMove OR evMouseAuto)
END SUB

' Clicks, keys, the editing commands, and the scroll bars.
SUB TEditor.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    IF event.what = evBroadcast THEN
        IF event.message.command <> cmScrollBarChanged THEN EXIT SUB
        DIM bar AS ANY PTR = event.message.infoPtr
        IF bar <> 0 ANDALSO bar = vScrollBar THEN ScrollTo(delta.x, vScrollBar->value)
        IF bar <> 0 ANDALSO bar = hScrollBar THEN ScrollTo(hScrollBar->value, delta.y)
        EXIT SUB
    END IF

    IF event.what = evMouseDown THEN
        ClickEditor(event)
    ELSEIF event.what = evKeyDown ANDALSO KeyEditor(event) THEN
        Update()
    ELSEIF event.what = evCommand ANDALSO DoCommand(event.message.command) THEN
        Update()
    ELSE
        EXIT SUB
    END IF
    ClearEvent(event)
END SUB

' Finds a text from the cursor on and selects it; opts are efCaseSensitive
' and efWholeWordsOnly. False if it is not there.
FUNCTION TEditor.Search (BYREF findText AS STRING, opts AS USHORT) AS BOOLEAN
    IF findText = "" THEN RETURN FALSE
    DIM text AS STRING = buffer
    DIM key AS STRING = findText
    IF (opts AND efCaseSensitive) = 0 THEN
        text = UCASE(text)
        key  = UCASE(key)
    END IF

    DIM i AS LONG = INSTR(curPtr + 1, text, key)
    WHILE i > 0
        DIM p AS LONG = i - 1
        DIM e AS LONG = p + LEN(key)
        IF (opts AND efWholeWordsOnly) = 0 ORELSE _
           (NOT IsWordChar(BufChar(p - 1)) ANDALSO NOT IsWordChar(BufChar(e))) THEN
            SetSelect(p, e, FALSE)
            Update()
            RETURN TRUE
        END IF
        i = INSTR(i + 1, text, key)
    WEND
    RETURN FALSE
END FUNCTION

' Searches, and replaces when replacing: once, or to the end with Replace
' all; asking at each place with Prompt on replace.
SUB TEditor.DoSearchReplace ()
    DIM all AS BOOLEAN = (editorFlags AND (efReplaceAll OR efDoReplace)) = _
                         (efReplaceAll OR efDoReplace)
    DIM found AS BOOLEAN = FALSE
    DIM answer AS USHORT
    DO
        answer = cmCancel
        IF NOT Search(findStr, editorFlags) THEN
            IF NOT all ORELSE NOT found THEN editorDialog(edSearchFailed, 0)
        ELSEIF editorFlags AND efDoReplace THEN
            found  = TRUE
            answer = cmYes
            IF editorFlags AND efPromptOnReplace THEN
                DIM where AS TPoint = MakeGlobal(cursor)
                answer = editorDialog(edReplacePrompt, @where)
            END IF
            IF answer = cmYes THEN
                InsertText(replaceStr, FALSE)
                Update()
            END IF
        END IF
    LOOP WHILE answer <> cmCancel ANDALSO all
END SUB

' Find: asks for the text and the options, then searches.
SUB TEditor.Find ()
    DIM rec AS TFindDialogRec
    rec.find    = findStr
    rec.options = editorFlags AND (efCaseSensitive OR efWholeWordsOnly)
    IF editorDialog(edFind, @rec) = cmCancel THEN EXIT SUB
    findStr     = rec.find
    editorFlags = (editorFlags AND efPromptOnReplace) OR (rec.options AND NOT efDoReplace)
    DoSearchReplace()
END SUB

' Replace: asks for the texts and the options, then replaces.
SUB TEditor.Replace ()
    DIM rec AS TReplaceDialogRec
    rec.find    = findStr
    rec.replace = replaceStr
    rec.options = editorFlags AND NOT efDoReplace
    IF editorDialog(edReplace, @rec) = cmCancel THEN EXIT SUB
    findStr     = rec.find
    replaceStr  = rec.replace
    editorFlags = rec.options OR efDoReplace
    DoSearchReplace()
END SUB

' Puts an input line with its label above it into a dialog.
SUB tvAddInput (d AS TDialog PTR, y AS LONG, BYREF text AS STRING)
    DIM inputLine AS TInputLine PTR = NEW TInputLine(TRect(3, y + 1, d->size.x - 3, y + 2), _
                                                     maxFindStrLen - 1)
    d->Insert(inputLine)
    d->Insert(NEW TLabel(TRect(2, y, 3 + CStrLen(text), y + 1), text, inputLine))
END SUB

' The Find dialog: the text to find, Case sensitive and Whole words only.
' Its data is a TFindDialogRec.
FUNCTION CreateFindDialog () AS TDialog PTR
    DIM d AS TDialog PTR = NEW TDialog(TRect(0, 0, 38, 12), "Find")
    d->options OR= ofCentered
    tvAddInput(d, 2, "~T~ext to find")
    d->Insert(NEW TCheckBoxes(TRect(3, 5, 35, 7), _
        NewSItem("~C~ase sensitive", NewSItem("~W~hole words only", 0))))
    d->Insert(NEW TButton(TRect(14, 9, 24, 11), "O~K~", cmOK, bfDefault))
    d->Insert(NEW TButton(TRect(26, 9, 36, 11), "Cancel", cmCancel, bfNormal))
    d->SelectNext(FALSE)
    RETURN d
END FUNCTION

' The Replace dialog: the text to find, the new text and the four
' options. Its data is a TReplaceDialogRec.
FUNCTION CreateReplaceDialog () AS TDialog PTR
    DIM d AS TDialog PTR = NEW TDialog(TRect(0, 0, 40, 16), "Replace")
    d->options OR= ofCentered
    tvAddInput(d, 2, "~T~ext to find")
    tvAddInput(d, 5, "~N~ew text")
    d->Insert(NEW TCheckBoxes(TRect(3, 8, 37, 12), _
        NewSItem("~C~ase sensitive", NewSItem("~W~hole words only", _
        NewSItem("~P~rompt on replace", NewSItem("~R~eplace all", 0))))))
    d->Insert(NEW TButton(TRect(16, 13, 26, 15), "O~K~", cmOK, bfDefault))
    d->Insert(NEW TButton(TRect(28, 13, 38, 15), "Cancel", cmCancel, bfNormal))
    d->SelectNext(FALSE)
    RETURN d
END FUNCTION

' The text of a file name an editor passed, as a ZSTRING.
FUNCTION tvInfoText (info AS ANY PTR) AS STRING
    IF info = 0 THEN RETURN ""
    RETURN *CAST(ZSTRING PTR, info)
END FUNCTION

' TEditor's dialogs: messages, the Find and Replace dialogs, the file
' dialog for Save as (info: a ZSTRING * 80 with the name). An editor asks
' through TEditor.editorDialog, which is this one unless the program sets
' its own; defEditorDialog answers cmCancel to everything.
FUNCTION StdEditorDialog (aDialog AS LONG, info AS ANY PTR) AS USHORT
    DIM fileText AS STRING = tvInfoText(info)
    SELECT CASE aDialog
    CASE edOutOfMemory
        RETURN MessageBox("Not enough memory for this operation.", mfError OR mfOKButton)
    CASE edReadError
        RETURN MessageBox("Error reading file " & fileText & ".", mfError OR mfOKButton)
    CASE edWriteError
        RETURN MessageBox("Error writing file " & fileText & ".", mfError OR mfOKButton)
    CASE edCreateError
        RETURN MessageBox("Error creating file " & fileText & ".", mfError OR mfOKButton)
    CASE edSaveModify
        RETURN MessageBox(fileText & " has been modified. Save?", mfInformation OR mfYesNoCancel)
    CASE edSaveUntitled
        RETURN MessageBox("Save untitled file?", mfInformation OR mfYesNoCancel)
    CASE edSaveAs
        RETURN application->ExecuteDialog(NEW TFileDialog("*.*", "Save file as", "~N~ame", _
                                                          fdOKButton, 101), info)
    CASE edFind
        RETURN application->ExecuteDialog(CreateFindDialog(), info)
    CASE edSearchFailed
        RETURN MessageBox("Search string not found.", mfError OR mfOKButton)
    CASE edReplace
        RETURN application->ExecuteDialog(CreateReplaceDialog(), info)
    CASE edReplacePrompt
        RETURN MessageBox("Replace this occurrence?", mfYesNoCancel OR mfInformation)
    END SELECT
    RETURN cmCancel
END FUNCTION

' The editor dialog that asks nothing: every question is cancelled.
FUNCTION defEditorDialog (aDialog AS LONG, info AS ANY PTR) AS USHORT
    RETURN cmCancel
END FUNCTION
