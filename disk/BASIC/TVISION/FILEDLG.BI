' Turbo Vision for SIXTYFOUR OS BASIC: TFileDialog, with its TFileList,
' TFileInputLine and TFileInfoPane (tvision.bi).
'
' The dialog reads directories with FreeBASIC's DIR, its attribute mask
' and the attributes it gives, so it works the same under FreeBASIC. Its
' directory is a path with "/" at its end ("/GAMES/"; under FreeBASIC on
' Windows "C:/WORK/"), and the names typed in it are taken from there.

CONST tvVolumeAttr = &H08 ' a drive's entry in the list: FAT's volume bit

' The directory a path names, with "/" at its end and every "\" a "/".
FUNCTION tvSlashed (BYREF path AS STRING) AS STRING
    DIM s AS STRING = path
    FOR i AS LONG = 0 TO LEN(s) - 1
        IF s[i] = ASC("\") THEN s[i] = ASC("/")
    NEXT
    IF RIGHT(s, 1) <> "/" THEN s &= "/"
    RETURN s
END FUNCTION

' Whether a name has a wildcard in it.
FUNCTION tvIsWild (BYREF s AS STRING) AS BOOLEAN
    RETURN INSTR(s, ANY "*?") > 0
END FUNCTION

' The text of an entry, as the list and the name line show it:
' directories with "/" after them.
FUNCTION tvEntryText (BYREF e AS TSearchRec) AS STRING
    IF (e.attr AND fbDirectory) <> 0 THEN RETURN e.name & "/"
    RETURN e.name
END FUNCTION

' Whether a path (without "/" at its end) names a directory; "" (the top)
' and a drive under FreeBASIC ("C:") do.
FUNCTION tvIsDirectory (BYREF path AS STRING) AS BOOLEAN
    IF path = "" ORELSE RIGHT(path, 1) = ":" THEN RETURN TRUE
    DIM a AS LONG
    IF DIR(path, fbDirectory OR fbReadOnly OR fbHidden, a) = "" THEN RETURN FALSE
    RETURN (a AND fbDirectory) <> 0
END FUNCTION

' A directory's path (with "/" at its end) as the disk spells it: each
' name as DIR finds it, "/games/" being "/GAMES/".
FUNCTION tvDiskCase (BYREF path AS STRING) AS STRING
    DIM top AS LONG = INSTR(path, "/")
    DIM result AS STRING = LEFT(path, top)
    DIM rest AS STRING = MID(path, top + 1)
    WHILE rest <> ""
        DIM slash AS LONG = INSTR(rest, "/")
        DIM part AS STRING = LEFT(rest, slash - 1)
        rest = MID(rest, slash + 1)
        DIM found AS STRING = DIR(result & part, fbDirectory OR fbReadOnly OR fbHidden)
        result &= IIF(found <> "", found, part) & "/"
    WEND
    RETURN result
END FUNCTION

#ifndef TV_FBC_WINDOW
' Selects a drive: false if there is none of that number.
FUNCTION tvSelectDrive (device AS LONG) AS BOOLEAN
    ON LOCAL ERROR GOTO failed
    SixtyFour.Device(device)
    RETURN TRUE
failed:
    RETURN FALSE
END FUNCTION
#endif

' An empty file list.
CONSTRUCTOR TFileList ()
    CONSTRUCTOR(TRect(0, 0, 0, 0), 0)
END CONSTRUCTOR

' A file list in two columns, with a scroll bar (or 0) along it.
CONSTRUCTOR TFileList (BYREF bounds AS TRect, aScrollBar AS TScrollBar PTR)
    BASE(bounds, 2, aScrollBar)
END CONSTRUCTOR

' An entry's text.
FUNCTION TFileList.GetText (item AS LONG, maxLen AS LONG) AS STRING
    IF item < 0 ORELSE item >= count THEN RETURN ""
    RETURN LEFT(tvEntryText(entries(item)), maxLen)
END FUNCTION

' Focuses an entry and tells the dialog, whose name line and pane show it.
SUB TFileList.FocusItem (item AS LONG)
    BASE.FocusItem(item)
    IF item >= 0 ANDALSO item < count THEN
        Message(owner, evBroadcast, cmFileFocused, @entries(item))
    END IF
END SUB

' Choosing an entry opens it.
SUB TFileList.SelectItem (item AS LONG)
    Message(owner, evBroadcast, cmFileDoubleClicked, @entries(item))
END SUB

' A file list has no data: the dialog gives the file's name.
FUNCTION TFileList.DataSize () AS LONG
    RETURN 0
END FUNCTION

SUB TFileList.GetData (rec AS ANY PTR)
END SUB

SUB TFileList.SetData (rec AS ANY PTR)
END SUB

' Adds an entry at the end.
SUB TFileList.AddEntry (BYREF aName AS STRING, aAttr AS LONG, aSize AS LONGINT)
    REDIM PRESERVE entries(0 TO count)
    entries(count).name = aName
    entries(count).attr = aAttr
    entries(count).size = aSize
    count += 1
END SUB

' Whether an entry belongs before another: ".." first, then directories,
' files and drives, each by name with case ignored, as FAT compares them.
FUNCTION TFileList.ComesBefore (BYREF a AS TSearchRec, BYREF b AS TSearchRec) AS BOOLEAN
    DIM ka AS LONG = IIF(a.name = "..", 0, IIF(a.attr AND fbDirectory, 1, 2))
    DIM kb AS LONG = IIF(b.name = "..", 0, IIF(b.attr AND fbDirectory, 1, 2))
    IF ka <> kb THEN RETURN ka < kb
    RETURN UCASE(a.name) < UCASE(b.name)
END FUNCTION

' Sorts the entries (an insertion sort: directories are not that big).
SUB TFileList.SortEntries ()
    FOR i AS LONG = 1 TO count - 1
        DIM moving AS TSearchRec = entries(i)
        DIM j AS LONG = i
        WHILE j > 0 ANDALSO ComesBefore(moving, entries(j - 1))
            entries(j) = entries(j - 1)
            j -= 1
        WEND
        entries(j) = moving
    NEXT
END SUB

' Reads a directory: its directories (".." too, not "."), the files the
' wildcard matches, sorted, then the drives; the first is focused.
SUB TFileList.ReadDirectory (BYREF aDirectory AS STRING, BYREF aWildCard AS STRING)
    count = 0
    ERASE entries
    DIM a AS LONG
    DIM f AS STRING = DIR(aDirectory & "*", fbDirectory OR fbReadOnly, a)
    WHILE f <> ""
        IF (a AND fbDirectory) <> 0 ANDALSO f <> "." THEN AddEntry(f, a, 0)
        f = DIR(a)
    WEND
    f = DIR(aDirectory & aWildCard, fbNormal, a)
    WHILE f <> ""
        AddEntry(f, a, 0)
        f = DIR(a)
    WEND
    SortEntries()

    ' The files' sizes, once DIR's search is over.
    FOR i AS LONG = 0 TO count - 1
        IF (entries(i).attr AND fbDirectory) = 0 THEN
            entries(i).size = FILELEN(aDirectory & entries(i).name)
        END IF
    NEXT
    FOR i AS LONG = 0 TO UBOUND(drives)
        AddEntry("#" & drives(i), tvVolumeAttr, 0)
    NEXT
    topItem = 0
    focused = 0
    SetRange(count)
    FocusItem(0)
END SUB

' An empty name line.
CONSTRUCTOR TFileInputLine ()
    CONSTRUCTOR(TRect(0, 0, 0, 0), 0)
END CONSTRUCTOR

' A name line that hears the file list.
CONSTRUCTOR TFileInputLine (BYREF bounds AS TRect, aMaxLen AS LONG)
    BASE(bounds, aMaxLen)
    eventMask OR= evBroadcast
END CONSTRUCTOR

' The list focused an entry: its text goes in, unless the user is typing.
SUB TFileInputLine.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    IF event.what = evBroadcast ANDALSO event.message.command = cmFileFocused _
       ANDALSO (state AND sfSelected) = 0 THEN
        data = LEFT(tvEntryText(*CAST(TSearchRec PTR, event.message.infoPtr)), maxLen)
        SelectAll(TRUE)
    END IF
END SUB

' An empty pane.
CONSTRUCTOR TFileInfoPane ()
    CONSTRUCTOR(TRect(0, 0, 0, 0))
END CONSTRUCTOR

' A pane that hears the file list.
CONSTRUCTOR TFileInfoPane (BYREF bounds AS TRect)
    BASE(bounds)
    eventMask OR= evBroadcast
END CONSTRUCTOR

' cpInfoPane.
FUNCTION TFileInfoPane.GetPalette () AS STRING
    RETURN CHR(30)
END FUNCTION

' The list focused an entry: it is shown, and an error no longer.
SUB TFileInfoPane.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    IF event.what = evBroadcast ANDALSO event.message.command = cmFileFocused THEN
        fileBlock = *CAST(TSearchRec PTR, event.message.infoPtr)
        errorText = ""
        DrawView()
    END IF
END SUB

' The directory and wildcard (with the drive on SIXTYFOUR OS), then the
' entry focused and its size or kind, or what went wrong.
SUB TFileInfoPane.Draw ()
    DIM d AS TFileDialog PTR = CAST(TFileDialog PTR, owner)
    DIM colour AS TColorAttr = GetColor(1)
    DIM where AS STRING = " " & d->directory & d->wildCard
    IF d->drive <> 0 THEN where = " #" & d->drive & where

    DIM what AS STRING = errorText
    IF what = "" ANDALSO fileBlock.name <> "" THEN
        what = tvEntryText(fileBlock) & "  "
        IF fileBlock.name = ".." THEN
            what &= "Up"
        ELSEIF fileBlock.attr AND fbDirectory THEN
            what &= "Directory"
        ELSEIF fileBlock.attr AND tvVolumeAttr THEN
            what &= "Drive"
        ELSE
            what &= fileBlock.size & " bytes"
        END IF
    END IF

    DIM b AS TDrawBuffer
    b.MoveChar(0, " ", colour, size.x)
    b.MoveStr(0, LEFT(where, size.x), colour)
    WriteLine(0, 0, size.x, 1, b)
    b.MoveChar(0, " ", colour, size.x)
    b.MoveStr(1, LEFT(what, size.x - 1), colour)
    WriteLine(0, 1, size.x, size.y - 1, b)
END SUB

' An empty file dialog.
CONSTRUCTOR TFileDialog ()
    CONSTRUCTOR("*", "", "", fdOpenButton, 0)
END CONSTRUCTOR

' A file dialog, 49 by 19, centred: the name line, the files, the buttons
' the options ask for (fdOpenButton and the others) and Cancel, the pane.
' It shows the current directory, the files the wildcard ("*.BAS")
' matches, and starts with a name in the name line. histId is for the
' name line's history, which is not there yet.
CONSTRUCTOR TFileDialog (BYREF aWildCard AS STRING, BYREF aTitle AS STRING, _
                         BYREF inputName AS STRING, aOptions AS USHORT, histId AS UBYTE)
    BASE(TRect(0, 0, 49, 19), aTitle)
    options OR= ofCentered
    wildCard  = IIF(aWildCard = "", "*", aWildCard)
    directory = tvSlashed(CURDIR)

    fileName = NEW TFileInputLine(TRect(3, 3, 31, 4), 79)
    Insert(fileName)
    Insert(NEW TLabel(TRect(2, 2, 8, 3), "~N~ame", fileName))
    DIM bar AS TScrollBar PTR = NEW TScrollBar(TRect(3, 14, 34, 15))
    fileList = NEW TFileList(TRect(3, 6, 34, 14), bar)
    Insert(fileList)
    Insert(NEW TLabel(TRect(2, 5, 9, 6), "~F~iles", fileList))
    Insert(bar)
    AddButtons(aTitle, aOptions)
    infoPane = NEW TFileInfoPane(TRect(1, 16, 48, 18))
    Insert(infoPane)

    FindDrives()
    IF (aOptions AND fdNoLoadDir) = 0 THEN ReadDirectory()
    fileName->data = inputName
    fileName->SelectAll(TRUE)
    fileName->SelectView()
END CONSTRUCTOR

' The buttons down the right: the first the default, Cancel after them.
SUB TFileDialog.AddButtons (BYREF title AS STRING, aOptions AS USHORT)
    DIM y AS LONG = 3
    DIM flags AS USHORT = bfDefault
    IF aOptions AND fdOpenButton THEN
        Insert(NEW TButton(TRect(35, y, 46, y + 2), "~O~pen", cmFileOpen, flags))
        y += 3 : flags = bfNormal
    END IF
    IF aOptions AND fdOKButton THEN
        Insert(NEW TButton(TRect(35, y, 46, y + 2), "O~K~", cmFileOpen, flags))
        y += 3 : flags = bfNormal
    END IF
    IF aOptions AND fdReplaceButton THEN
        Insert(NEW TButton(TRect(35, y, 46, y + 2), "~R~eplace", cmFileReplace, flags))
        y += 3 : flags = bfNormal
    END IF
    IF aOptions AND fdClearButton THEN
        Insert(NEW TButton(TRect(35, y, 46, y + 2), "~C~lear", cmFileClear, flags))
        y += 3 : flags = bfNormal
    END IF
    Insert(NEW TButton(TRect(35, y, 46, y + 2), "Cancel", cmCancel, flags))
    y += 3
    IF aOptions AND fdHelpButton THEN
        Insert(NEW TButton(TRect(35, y, 46, y + 2), "Help", cmHelp, bfNormal))
    END IF
END SUB

' The drives there are, on SIXTYFOUR OS: device numbers 8 to 30, each
' tried; the one the program had stays selected.
SUB TFileDialog.FindDrives ()
#ifndef TV_FBC_WINDOW
    startDrive = SixtyFour.Device()
    drive      = startDrive
    DIM n AS LONG = 0
    FOR device AS LONG = 8 TO 30
        IF tvSelectDrive(device) THEN
            REDIM PRESERVE fileList->drives(0 TO n)
            fileList->drives(n) = device
            n += 1
        END IF
    NEXT
    tvSelectDrive(startDrive)
#endif
END SUB

' Reads the directory into the list, and redraws the pane.
SUB TFileDialog.ReadDirectory ()
    fileList->ReadDirectory(directory, wildCard)
    IF fileList->count = 0 THEN
        DIM nothing AS TSearchRec
        infoPane->fileBlock = nothing
    END IF
    infoPane->DrawView()
END SUB

' Shows what went wrong in the pane, the name line's text selected.
SUB TFileDialog.ShowError (BYREF text AS STRING)
    infoPane->errorText = text
    infoPane->DrawView()
    fileName->SelectAll(TRUE)
END SUB

' Goes to a directory (with "/" at its end), if it is one: true if it is.
FUNCTION TFileDialog.ChangeDir (BYREF aDirectory AS STRING) AS BOOLEAN
    IF NOT tvIsDirectory(LEFT(aDirectory, LEN(aDirectory) - 1)) THEN
        ShowError("No such directory")
        RETURN FALSE
    END IF
    directory = tvDiskCase(aDirectory)
    ReadDirectory()
    fileName->data = ""
    fileName->SelectAll(FALSE)
    RETURN TRUE
END FUNCTION

' Goes to a drive, in its current directory (SIXTYFOUR OS).
SUB TFileDialog.GoDrive (device AS LONG)
#ifndef TV_FBC_WINDOW
    IF NOT tvSelectDrive(device) THEN
        ShowError("No drive #" & device)
        EXIT SUB
    END IF
    drive = device
    ChangeDir(tvSlashed(CURDIR))
#endif
END SUB

' A path as the dialog takes it: from its directory unless it starts at
' the top ("/", or under FreeBASIC a drive, "C:"), with "." and ".."
' worked out. A directory keeps its "/" at the end.
FUNCTION TFileDialog.FExpand (BYREF path AS STRING) AS STRING
    DIM s AS STRING = tvSlashed(path)
    IF RIGHT(path, 1) <> "/" ANDALSO RIGHT(path, 1) <> "\" THEN s = LEFT(s, LEN(s) - 1)
    IF LEFT(s, 1) <> "/" ANDALSO MID(s, 2, 1) <> ":" THEN s = directory & s

    ' The top, then the names one by one: "." stays, ".." goes up.
    DIM top AS LONG = INSTR(s, "/")
    DIM result AS STRING = LEFT(s, top)
    DIM rest AS STRING = MID(s, top + 1)
    WHILE rest <> ""
        DIM slash AS LONG = INSTR(rest, "/")
        DIM part AS STRING = IIF(slash > 0, LEFT(rest, slash - 1), rest)
        rest = IIF(slash > 0, MID(rest, slash + 1), "")
        IF part = ".." THEN
            DIM cut AS LONG = INSTRREV(result, "/", LEN(result) - 1)
            IF cut >= top THEN result = LEFT(result, cut)
        ELSEIF part <> "." ANDALSO part <> "" THEN
            result &= part & IIF(slash > 0, "/", "")
        END IF
    WEND
    RETURN result
END FUNCTION

' A file's path with the wildcard's extension if it has none of its own:
' "NOTES" with "*.TXT" is "NOTES.TXT".
FUNCTION TFileDialog.WithExtension (BYREF path AS STRING) AS STRING
    DIM dot AS LONG = INSTRREV(wildCard, ".")
    DIM ext AS STRING = IIF(dot > 0, MID(wildCard, dot), "")
    IF ext = "" ORELSE tvIsWild(ext) THEN RETURN path
    IF INSTR(MID(path, INSTRREV(path, "/") + 1), ".") > 0 THEN RETURN path
    RETURN path & ext
END FUNCTION

' Opens a name: a drive ("#9"), a directory ("GAMES/", ".."), or a
' wildcard ("*.TXT") is gone to; anything else is the file chosen.
FUNCTION TFileDialog.OpenName (BYREF typed AS STRING) AS BOOLEAN
#ifndef TV_FBC_WINDOW
    IF LEFT(typed, 1) = "#" ANDALSO LEN(typed) > 1 ANDALSO VAL(MID(typed, 2)) > 0 THEN
        GoDrive(VAL(MID(typed, 2)))
        RETURN FALSE
    END IF
#endif

    ' A wildcard, after a directory or not, lists that directory's files.
    DIM path AS STRING = FExpand(typed)
    DIM cut AS LONG = INSTRREV(path, "/")
    IF tvIsWild(MID(path, cut + 1)) THEN
        IF ChangeDir(LEFT(path, cut)) THEN
            wildCard = MID(path, cut + 1)
            ReadDirectory()
        END IF
        RETURN FALSE
    END IF

    ' A directory is gone to; anything else is the file.
    IF RIGHT(path, 1) = "/" THEN
        ChangeDir(path)
        RETURN FALSE
    END IF
    IF tvIsDirectory(path) THEN
        ChangeDir(path & "/")
        RETURN FALSE
    END IF
    chosen = WithExtension(path)
    RETURN TRUE
END FUNCTION

' The file buttons end the dialog with their commands; a double click in
' the list opens the entry, as the first button does.
SUB TFileDialog.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    IF event.what = evCommand ANDALSO (state AND sfModal) <> 0 THEN
        SELECT CASE event.message.command
        CASE cmFileOpen, cmFileReplace, cmFileClear
            EndModal(event.message.command)
            ClearEvent(event)
        END SELECT
    ELSEIF event.what = evBroadcast ANDALSO event.message.command = cmFileDoubleClicked THEN
        DIM sent AS TEvent
        sent.what            = evCommand
        sent.message.command = cmFileOpen
        PutEvent(sent)
        ClearEvent(event)
    END IF
END SUB

' Opening takes the name typed, or the entry focused if none is: only a
' file ends the dialog. Anything else ends it as it is.
FUNCTION TFileDialog.Valid (command AS USHORT) AS BOOLEAN
    IF command <> cmFileOpen ANDALSO command <> cmFileReplace ANDALSO command <> cmOK THEN
        RETURN BASE.Valid(command)
    END IF
    DIM typed AS STRING = TRIM(fileName->data)
    IF typed = "" THEN
        IF fileList->count = 0 THEN RETURN FALSE
        typed = fileList->GetText(fileList->focused, 255)
    END IF
    RETURN OpenName(typed)
END FUNCTION

' The file chosen; before it is, the name in the name line, from the
' directory shown.
SUB TFileDialog.GetFileName (BYREF s AS STRING)
    IF chosen <> "" THEN
        s = chosen
    ELSE
        s = WithExtension(FExpand(TRIM(fileName->data)))
    END IF
END SUB

' The data: the file's whole path, as a ZSTRING of the name line's size.
FUNCTION TFileDialog.DataSize () AS LONG
    RETURN fileName->DataSize()
END FUNCTION

' Copies the file's path out.
SUB TFileDialog.GetData (rec AS ANY PTR)
    DIM s AS STRING
    GetFileName(s)
    s = LEFT(s, DataSize() - 1)
    DIM z AS UBYTE PTR = rec
    FOR i AS LONG = 0 TO LEN(s) - 1
        z[i] = s[i]
    NEXT
    z[LEN(s)] = 0
END SUB

' Takes a name for the name line; a wildcard in it is gone to.
SUB TFileDialog.SetData (rec AS ANY PTR)
    BASE.SetData(rec)
    IF tvIsWild(fileName->data) THEN
        OpenName(fileName->data)
        fileName->data = ""
        fileName->SelectAll(FALSE)
    END IF
END SUB

' Puts back the drive the program had, unless a file was chosen on another.
SUB TFileDialog.ShutDown ()
#ifndef TV_FBC_WINDOW
    IF chosen = "" ANDALSO drive <> startDrive THEN tvSelectDrive(startDrive)
#endif
    BASE.ShutDown()
END SUB
