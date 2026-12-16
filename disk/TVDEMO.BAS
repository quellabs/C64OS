' TVDEMO.BAS: Turbo Vision in BASIC. A desktop with windows to move,
' size, zoom and close, a menu bar, a status line, an About dialog, a
' message box (File, Close all), editor windows (File, New and Open, with
' the file dialog; the Edit and Search menus) and a dialog of controls
' (Options, Controls); with the mouse or the keys:
'
'   F10            the menu; ALT and a menu's letter opens that menu
'   F6, F7         the next window, the one before
'   F8             move the window with the arrows, size it with SHIFT
'                  and the arrows; ENTER keeps it, ESC puts it back
'   F5             zoom the window
'   F3             close the window
'   ALT+1 .. 9     select window 1 to 9
'   F4             a new window
'   F2             save the file being edited
'   CTRL+Z X C V   in an editor: Undo, Cut, Copy, Paste; CTRL+A selects
'                  all, CTRL+F finds, CTRL+R replaces, CTRL+L finds again
'   ALT+S          the other style: Workbench 1.3 or Turbo Vision's own
'   ALT+X          quit
'
' LOAD "TVDEMO.BAS" and RUN. Under FreeBASIC: fbc TVDEMO.BAS -i BASIC.

#include "tvision.bi"

CONST cmNewWindow      = 2000
CONST cmToggleStyle    = 2001
CONST cmStyleWorkbench = 2002
CONST cmStyleClassic   = 2003
CONST cmAbout          = 2004
CONST cmCloseAll       = 2005
CONST cmControls       = 2006
CONST cmOpen           = 2007
CONST cmNewEditor      = 2008

' The data of the Controls dialog, in the order of its controls: the input
' line's text, the check boxes, the radio buttons and the list box.
TYPE TControlsData FIELD = 1
    name  AS ZSTRING * 31
    style AS USHORT
    align AS USHORT
    fruit AS TListBoxRec
END TYPE

' A window that shows some lines of text.
TYPE TTextWindow EXTENDS TWindow
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, BYREF aTitle AS STRING, aNumber AS LONG)
END TYPE

' The text inside a TTextWindow, following its size.
TYPE TTextView EXTENDS TView
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect)
    DECLARE SUB Draw () OVERRIDE
END TYPE

' The demo: its menu, its status line and its commands.
TYPE TDemoApp EXTENDS TApplication
    windows  AS LONG
    controls AS TControlsData
    DECLARE SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE SUB InitMenuBar () OVERRIDE
    DECLARE SUB InitStatusLine () OVERRIDE
    DECLARE SUB NewWindow ()
    DECLARE SUB ChangeStyle (style AS LONG)
    DECLARE SUB About ()
    DECLARE SUB CloseAll ()
    DECLARE SUB OpenFile ()
    DECLARE SUB OpenEditor (BYREF fileName AS STRING)
    DECLARE SUB RunControls ()
    DECLARE FUNCTION ControlsDialog () AS TDialog PTR
END TYPE

' The text view fills its window and grows with it.
CONSTRUCTOR TTextView (BYREF bounds AS TRect)
    BASE(bounds)
    growMode = gfGrowHiX OR gfGrowHiY
END CONSTRUCTOR

' Some lines about the window, in the window's text colour.
SUB TTextView.Draw ()
    DIM lines(0 TO 5) AS STRING = { _
        "Turbo Vision in BASIC.", _
        "", _
        "Drag the top line to move me,", _
        "the corner to size me.", _
        "F10 opens the menu.", _
        "ALT+X quits." }
    DIM b AS TDrawBuffer
    DIM colour AS TColorAttr = GetColor(6)
    FOR y AS LONG = 0 TO size.y - 1
        b.MoveChar(0, " ", colour, size.x)
        IF y <= 5 THEN b.MoveStr(1, lines(y), colour)
        WriteLine(0, y, size.x, 1, b)
    NEXT
END SUB

' A window with a text view inside its frame.
CONSTRUCTOR TTextWindow (BYREF bounds AS TRect, BYREF aTitle AS STRING, aNumber AS LONG)
    BASE(bounds, aTitle, aNumber)
    Insert(NEW TTextView(Interior()))
END CONSTRUCTOR

' The menu: File, Window and Options, which has a submenu.
SUB TDemoApp.InitMenuBar ()
    DIM r AS TRect = GetExtent()
    r.b.y   = r.a.y + 1
    menuBar = NEW TMenuBar(r, NewMenu( _
        NewSubMenu("~F~ile", hcNoContext, NewMenu( _
            NewItem("~N~ew", "", 0, cmNewEditor, hcNoContext, _
            NewItem("~O~pen...", "", 0, cmOpen, hcNoContext, _
            NewItem("~S~ave", "F2", kbF2, cmSave, hcNoContext, _
            NewItem("Save ~a~s...", "", 0, cmSaveAs, hcNoContext, _
            NewLine( _
            NewItem("New ~w~indow", "F4", kbF4, cmNewWindow, hcNoContext, _
            NewItem("A~b~out...", "", 0, cmAbout, hcNoContext, _
            NewItem("~C~lose all...", "", 0, cmCloseAll, hcNoContext, _
            NewLine( _
            NewItem("E~x~it", "Alt+X", kbAltX, cmQuit, hcNoContext, 0))))))))))), _
        NewSubMenu("~E~dit", hcNoContext, NewMenu( _
            NewItem("~U~ndo", "Ctrl+Z", 0, cmUndo, hcNoContext, _
            NewLine( _
            NewItem("Cu~t~", "Ctrl+X", 0, cmCut, hcNoContext, _
            NewItem("~C~opy", "Ctrl+C", 0, cmCopy, hcNoContext, _
            NewItem("~P~aste", "Ctrl+V", 0, cmPaste, hcNoContext, _
            NewItem("C~l~ear", "", 0, cmClear, hcNoContext, _
            NewItem("Select ~a~ll", "Ctrl+A", 0, cmSelectAll, hcNoContext, 0)))))))), _
        NewSubMenu("Sea~r~ch", hcNoContext, NewMenu( _
            NewItem("~F~ind...", "Ctrl+F", 0, cmFind, hcNoContext, _
            NewItem("~R~eplace...", "Ctrl+R", 0, cmReplace, hcNoContext, _
            NewItem("~S~earch again", "Ctrl+L", 0, cmSearchAgain, hcNoContext, 0)))), _
        NewSubMenu("~W~indow", hcNoContext, NewMenu( _
            NewItem("~S~ize/Move", "F8", kbF8, cmResize, hcNoContext, _
            NewItem("~Z~oom", "F5", kbF5, cmZoom, hcNoContext, _
            NewItem("~N~ext", "F6", kbF6, cmNext, hcNoContext, _
            NewItem("~P~revious", "F7", kbF7, cmPrev, hcNoContext, _
            NewItem("~C~lose", "F3", kbF3, cmClose, hcNoContext, 0)))))), _
        NewSubMenu("~O~ptions", hcNoContext, NewMenu( _
            NewSubMenu("~S~tyle", hcNoContext, NewMenu( _
                NewItem("~W~orkbench 1.3", "", 0, cmStyleWorkbench, hcNoContext, _
                NewItem("~T~urbo Vision", "", 0, cmStyleClassic, hcNoContext, 0))), _
            NewItem("~T~oggle style", "Alt+S", kbAltS, cmToggleStyle, hcNoContext, _
            NewLine( _
            NewItem("~C~ontrols...", "", 0, cmControls, hcNoContext, 0))))), 0)))))))
END SUB

' The status line: the keys most used.
SUB TDemoApp.InitStatusLine ()
    DIM r AS TRect = GetExtent()
    r.a.y      = r.b.y - 1
    statusLine = NEW TStatusLine(r, _
        NewStatusDef(0, &HFFFF, _
            NewStatusKey("~Alt+X~ Exit", kbAltX, cmQuit, _
            NewStatusKey("~F4~ New", kbF4, cmNewWindow, _
            NewStatusKey("~F5~ Zoom", kbF5, cmZoom, _
            NewStatusKey("~F6~ Next", kbF6, cmNext, _
            NewStatusKey("~F10~ Menu", kbF10, cmMenu, 0))))), 0))
END SUB

' Opens one more window, a little lower and right of the one before.
SUB TDemoApp.NewWindow ()
    windows += 1
    DIM at AS LONG = (windows - 1) MOD 10
    DIM r AS TRect = TRect(2 + 4 * at, 1 + 2 * at, 40 + 4 * at, 12 + 2 * at)
    deskTop->Insert(NEW TTextWindow(r, "Window " & windows, IIF(windows < 10, windows, 0)))
END SUB

' The demo's own commands.
SUB TDemoApp.HandleEvent (BYREF event AS TEvent)
    BASE.HandleEvent(event)
    IF event.what <> evCommand THEN EXIT SUB
    SELECT CASE event.message.command
    CASE cmNewWindow
        NewWindow()
    CASE cmToggleStyle
        ChangeStyle(IIF(tvStyle.name = "classic", stWorkbench, stClassic))
    CASE cmStyleWorkbench
        ChangeStyle(stWorkbench)
    CASE cmStyleClassic
        ChangeStyle(stClassic)
    CASE cmAbout
        About()
    CASE cmCloseAll
        CloseAll()
    CASE cmOpen
        OpenFile()
    CASE cmNewEditor
        OpenEditor("")
    CASE cmControls
        RunControls()
    CASE ELSE
        EXIT SUB
    END SELECT
    ClearEvent(event)
END SUB

' Switches to a style; the desktop takes its pattern.
SUB TDemoApp.ChangeStyle (style AS LONG)
    SetStyle(style)
    CAST(TBackground PTR, deskTop->background)->pattern = tvStyle.desktop
    DrawView()
END SUB

' A dialog about the demo, with an OK button.
SUB TDemoApp.About ()
    DIM d AS TDialog PTR = NEW TDialog(TRect(0, 0, 40, 11), "About")
    d->options OR= ofCentered
    d->Insert(NEW TStaticText(TRect(2, 2, 38, 6), _
        CHR(3) & "Turbo Vision in BASIC" & CHR(10) & CHR(10) & _
        CHR(3) & "A desktop, windows, menus" & CHR(10) & _
        CHR(3) & "and dialogs, in BASIC."))
    d->Insert(NEW TButton(TRect(15, 7, 25, 9), "O~K~", cmOK, bfDefault))
    d->SelectNext(FALSE)
    ExecuteDialog(d, 0)
END SUB

' Asks, and closes all windows.
SUB TDemoApp.CloseAll ()
    IF MessageBox("Close all windows?", mfConfirmation OR mfYesButton OR mfNoButton) <> cmYes THEN
        EXIT SUB
    END IF
    WHILE deskTop->current <> 0
        Message(deskTop->current, evCommand, cmClose, 0)
    WEND
END SUB

' Lets the user choose a program, and says which.
SUB TDemoApp.OpenFile ()
    DIM d AS TFileDialog PTR = NEW TFileDialog("*.BAS", "Open a File", "", fdOpenButton, 1)
    DIM chosen AS ZSTRING * 80
    IF ExecuteDialog(d, @chosen) = cmCancel THEN EXIT SUB
    OpenEditor(chosen)
END SUB

' Opens an editor window on a file, "" for a new text; one whose file
' cannot be read is not opened.
SUB TDemoApp.OpenEditor (BYREF fileName AS STRING)
    windows += 1
    DIM r AS TRect = deskTop->GetExtent()
    DIM w AS TEditWindow PTR = NEW TEditWindow(r, fileName, IIF(windows < 10, windows, 0))
    IF w->Valid(cmValid) THEN
        deskTop->Insert(w)
    ELSE
        Destroy(w)
    END IF
END SUB

' The Controls dialog: an input line, check boxes, radio buttons and a
' list with a scroll bar, each with a label, and OK and Cancel.
FUNCTION TDemoApp.ControlsDialog () AS TDialog PTR
    DIM d AS TDialog PTR = NEW TDialog(TRect(0, 0, 52, 17), "Controls")
    d->options OR= ofCentered

    DIM nameLine AS TInputLine PTR = NEW TInputLine(TRect(3, 3, 34, 4), 30)
    d->Insert(nameLine)
    d->Insert(NEW TLabel(TRect(2, 2, 9, 3), "~N~ame", nameLine))

    DIM style AS TCheckBoxes PTR = NEW TCheckBoxes(TRect(3, 6, 19, 9), _
        NewSItem("~B~old", NewSItem("~I~talic", NewSItem("~U~nderline", 0))))
    d->Insert(style)
    d->Insert(NEW TLabel(TRect(2, 5, 10, 6), "~S~tyle", style))

    DIM align AS TRadioButtons PTR = NEW TRadioButtons(TRect(21, 6, 34, 9), _
        NewSItem("~L~eft", NewSItem("~C~enter", NewSItem("~R~ight", 0))))
    d->Insert(align)
    d->Insert(NEW TLabel(TRect(20, 5, 28, 6), "~A~lign", align))

    DIM bar AS TScrollBar PTR = NEW TScrollBar(TRect(48, 3, 49, 12))
    d->Insert(bar)
    DIM fruit AS TListBox PTR = NEW TListBox(TRect(37, 3, 48, 12), 1, bar)
    d->Insert(fruit)
    d->Insert(NEW TLabel(TRect(36, 2, 44, 3), "~F~ruit", fruit))

    d->Insert(NEW TButton(TRect(14, 13, 24, 15), "O~K~", cmOK, bfDefault))
    d->Insert(NEW TButton(TRect(27, 13, 37, 15), "Cancel", cmCancel, bfNormal))
    d->SelectNext(FALSE)
    RETURN d
END FUNCTION

' Runs the Controls dialog on the demo's data; after OK, shows it.
SUB TDemoApp.RunControls ()
    IF controls.fruit.list = 0 THEN
        controls.name       = "SIXTYFOUR"
        controls.fruit.list = NEW TStringCollection
        DIM names AS STRING = "Apple Banana Cherry Date Elderberry Fig Grape Kiwi Lemon " & _
                              "Mango Orange Pear"
        DIM p AS LONG = 1
        WHILE p <= LEN(names)
            DIM q AS LONG = INSTR(p, names & " ", " ")
            controls.fruit.list->Insert(MID(names, p, q - p))
            p = q + 1
        WEND
    END IF
    IF ExecuteDialog(ControlsDialog(), @controls) <> cmOK THEN EXIT SUB

    MessageBox(CHR(3) & controls.name & CHR(10) & CHR(3) & "Style " & controls.style & _
               ", align " & controls.align & CHR(10) & CHR(3) & _
               controls.fruit.list->At(controls.fruit.selection), mfInformation OR mfOKButton)
END SUB

DIM app AS TDemoApp
app.Init()

' Without an editor, its commands are off; an editor turns them on.
DIM editing AS TCommandSet
FOR c AS LONG = cmCut TO cmClear
    editing.EnableCmd(c)
NEXT
FOR c AS LONG = cmSave TO cmSelectAll
    editing.EnableCmd(c)
NEXT
TView.DisableCommands(editing)
FOR i AS LONG = 1 TO 3
    app.NewWindow()
NEXT
app.Run()
app.Done()
DELETE app.controls.fruit.list
