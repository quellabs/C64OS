' Turbo Vision for SIXTYFOUR OS BASIC: the types (tvision.bi). Each
' class is declared here; the files after this one hold their procedures.

TYPE TGroupF AS TGroup
TYPE TProgramF AS TProgram
TYPE TMenuF AS TMenu

' A point, or a size: columns across, rows down.
TYPE TPoint
    x AS LONG
    y AS LONG
END TYPE

' A rectangle: a is its top-left corner, b the corner just past its
' bottom-right one, as in Turbo Vision.
TYPE TRect
    a AS TPoint
    b AS TPoint
    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (ax AS LONG, ay AS LONG, bx AS LONG, by AS LONG)
    DECLARE SUB Move (dx AS LONG, dy AS LONG)
    DECLARE SUB Grow (dx AS LONG, dy AS LONG)
    DECLARE SUB Intersect (BYREF r AS TRect)
    DECLARE FUNCTION Contains (BYREF p AS TPoint) AS BOOLEAN
    DECLARE FUNCTION IsEmpty () AS BOOLEAN
    DECLARE FUNCTION Equals (BYREF r AS TRect) AS BOOLEAN
END TYPE

' A cell's colours: its text and its background, &HRRGGBB.
TYPE TColorAttr
    fg AS ULONG
    bg AS ULONG
END TYPE

' A look (SetStyle): the characters and shapes views are drawn with; the
' theme's colours go with it. Window frames are Turbo Vision's in every
' style. Scroll bars are 5 characters: arrow back, arrow forward, page
' area, indicator, the area when there is nothing to scroll.
TYPE TStyle
    name           AS STRING
    desktop        AS UBYTE   ' the desktop's pattern
    vScroll        AS STRING  ' a vertical scroll bar's characters
    hScroll        AS STRING  ' a horizontal one's
    boxFrameEdge   AS BOOLEAN ' a menu box's frame on its edge, not a cell in
    roundedButtons AS BOOLEAN ' buttons with round ends and no shadow
    shadow         AS TPoint  ' a shadow's width right of a view, height below
    shadowAttr     AS UBYTE   ' its colours, as a VGA attribute
END TYPE

' A row of cells a view fills and then writes with TView.WriteLine.
' Writing past its end does nothing. A text with tildes marks a shortcut:
' "~F~ile" shows File with F in the highlight colour.
TYPE TDrawBuffer
    ch(0 TO maxViewWidth - 1) AS UBYTE
    fg(0 TO maxViewWidth - 1) AS ULONG
    bg(0 TO maxViewWidth - 1) AS ULONG
    DECLARE SUB MoveChar (indent AS LONG, c AS STRING, BYREF attr AS TColorAttr, count AS LONG)
    DECLARE FUNCTION MoveStr (indent AS LONG, BYREF s AS STRING, BYREF attr AS TColorAttr) AS LONG
    DECLARE FUNCTION MoveCStr (indent AS LONG, BYREF s AS STRING, BYREF normal AS TColorAttr, _
                               BYREF highlight AS TColorAttr) AS LONG
    DECLARE SUB PutChar (indent AS LONG, c AS STRING)
    DECLARE SUB PutAttribute (indent AS LONG, BYREF attr AS TColorAttr)
END TYPE

' Events. TEvent.what says which part counts: mouse for evMouse...,
' keyDown for evKeyDown, message for evCommand and evBroadcast.
TYPE TMouseEvent
    where       AS TPoint  ' on the screen
    buttons     AS UBYTE
    doubleClick AS BOOLEAN
END TYPE

TYPE TKeyDownEvent
    keyCode    AS USHORT ' a character, or a kb... code
    charCode   AS UBYTE  ' the character typed, or 0
    shiftState AS UBYTE  ' kbShift if a shift key was held
END TYPE

TYPE TMessageEvent
    command AS USHORT
    infoPtr AS ANY PTR
END TYPE

TYPE TEvent
    what    AS USHORT
    mouse   AS TMouseEvent
    keyDown AS TKeyDownEvent
    message AS TMessageEvent
END TYPE

' A set of commands, 0 to 255 (TView.GetCommands and the like).
TYPE TCommandSet
    bits(0 TO 31) AS UBYTE
    DECLARE FUNCTION Has (command AS LONG) AS BOOLEAN
    DECLARE SUB EnableCmd (command AS LONG)
    DECLARE SUB DisableCmd (command AS LONG)
    DECLARE FUNCTION Equals (BYREF s AS TCommandSet) AS BOOLEAN
END TYPE

' TView: a rectangle on the screen that draws itself and handles events.
TYPE TView EXTENDS OBJECT
    owner     AS TGroupF PTR
    link      AS TView PTR ' the next view behind, in the owner's ring
    origin    AS TPoint    ' in the owner
    size      AS TPoint
    cursor    AS TPoint    ' in the view
    growMode  AS UBYTE
    dragMode  AS UBYTE
    helpCtx   AS USHORT
    state     AS USHORT
    options   AS USHORT
    eventMask AS USHORT

    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect)
    DECLARE VIRTUAL DESTRUCTOR ()

    DECLARE VIRTUAL SUB Draw ()
    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent)
    DECLARE VIRTUAL FUNCTION GetPalette () AS STRING
    DECLARE VIRTUAL SUB SetState (aState AS USHORT, enable AS BOOLEAN)
    DECLARE VIRTUAL SUB ChangeBounds (BYREF bounds AS TRect)
    DECLARE VIRTUAL SUB SizeLimits (BYREF min AS TPoint, BYREF max AS TPoint)
    DECLARE VIRTUAL FUNCTION Valid (command AS USHORT) AS BOOLEAN
    DECLARE VIRTUAL SUB EndModal (command AS USHORT)
    DECLARE VIRTUAL FUNCTION Execute () AS USHORT
    DECLARE VIRTUAL SUB ShutDown ()
    DECLARE VIRTUAL FUNCTION GetHelpCtx () AS USHORT
    DECLARE VIRTUAL FUNCTION DataSize () AS LONG
    DECLARE VIRTUAL SUB GetData (rec AS ANY PTR)
    DECLARE VIRTUAL SUB SetData (rec AS ANY PTR)

    DECLARE FUNCTION GetBounds () AS TRect
    DECLARE FUNCTION GetExtent () AS TRect
    DECLARE SUB SetBounds (BYREF bounds AS TRect)
    DECLARE FUNCTION MakeGlobal (BYREF p AS TPoint) AS TPoint
    DECLARE FUNCTION MakeLocal (BYREF p AS TPoint) AS TPoint
    DECLARE FUNCTION MouseInView (BYREF where AS TPoint) AS BOOLEAN
    DECLARE FUNCTION ContainsMouse (BYREF event AS TEvent) AS BOOLEAN
    DECLARE SUB Locate (BYREF bounds AS TRect)
    DECLARE SUB GrowTo (x AS LONG, y AS LONG)
    DECLARE SUB MoveTo (x AS LONG, y AS LONG)
    DECLARE FUNCTION CalcBounds (BYREF delta AS TPoint) AS TRect
    DECLARE SUB DragView (BYREF event AS TEvent, mode AS UBYTE, BYREF limits AS TRect, _
                          BYREF min AS TPoint, BYREF max AS TPoint)

    DECLARE SUB DrawView ()
    DECLARE SUB Show ()
    DECLARE SUB Hide ()
    DECLARE FUNCTION GetState (aState AS USHORT) AS BOOLEAN
    DECLARE SUB SelectView ()
    DECLARE FUNCTION Focus () AS BOOLEAN
    DECLARE SUB MakeFirst ()
    DECLARE SUB PutInFrontOf (target AS TView PTR)
    DECLARE FUNCTION Prev () AS TView PTR
    DECLARE FUNCTION NextView () AS TView PTR
    DECLARE FUNCTION TopView () AS TView PTR

    DECLARE SUB SetCursor (x AS LONG, y AS LONG)
    DECLARE SUB ShowCursor ()
    DECLARE SUB HideCursor ()
    DECLARE SUB NormalCursor ()
    DECLARE SUB BlockCursor ()

    DECLARE SUB ClearEvent (BYREF event AS TEvent)
    DECLARE SUB GetEvent (BYREF event AS TEvent)
    DECLARE SUB PutEvent (BYREF event AS TEvent)
    DECLARE FUNCTION MouseEvent (BYREF event AS TEvent, mask AS USHORT) AS BOOLEAN
    DECLARE SUB KeyEvent (BYREF event AS TEvent)

    DECLARE FUNCTION GetColor (index AS LONG) AS TColorAttr
    DECLARE SUB WriteLine (x AS LONG, y AS LONG, w AS LONG, h AS LONG, BYREF b AS TDrawBuffer)
    DECLARE SUB WriteChar (x AS LONG, y AS LONG, c AS STRING, BYREF attr AS TColorAttr, _
                           count AS LONG)
    DECLARE SUB WriteStr (x AS LONG, y AS LONG, BYREF s AS STRING, BYREF attr AS TColorAttr)
    DECLARE FUNCTION Exposed () AS BOOLEAN

    DECLARE STATIC FUNCTION CommandEnabled (command AS LONG) AS BOOLEAN
    DECLARE STATIC SUB EnableCommand (command AS LONG)
    DECLARE STATIC SUB DisableCommand (command AS LONG)
    DECLARE STATIC SUB EnableCommands (BYREF commands AS TCommandSet)
    DECLARE STATIC SUB DisableCommands (BYREF commands AS TCommandSet)
    DECLARE STATIC SUB GetCommands (BYREF commands AS TCommandSet)
    DECLARE STATIC SUB SetCommands (BYREF commands AS TCommandSet)
END TYPE

' TGroup: a view made of views, kept in a ring: last->link is the first,
' the frontmost, and each view's link is the one behind it.
TYPE TGroup EXTENDS TView
    last     AS TView PTR
    current  AS TView PTR
    phase    AS LONG
    endState AS USHORT

    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect)

    DECLARE VIRTUAL SUB Draw () OVERRIDE
    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE VIRTUAL SUB SetState (aState AS USHORT, enable AS BOOLEAN) OVERRIDE
    DECLARE VIRTUAL SUB ChangeBounds (BYREF bounds AS TRect) OVERRIDE
    DECLARE VIRTUAL FUNCTION Valid (command AS USHORT) AS BOOLEAN OVERRIDE
    DECLARE VIRTUAL SUB EndModal (command AS USHORT) OVERRIDE
    DECLARE VIRTUAL FUNCTION Execute () AS USHORT OVERRIDE
    DECLARE VIRTUAL SUB ShutDown () OVERRIDE
    DECLARE VIRTUAL FUNCTION GetHelpCtx () AS USHORT OVERRIDE
    DECLARE VIRTUAL FUNCTION DataSize () AS LONG OVERRIDE
    DECLARE VIRTUAL SUB GetData (rec AS ANY PTR) OVERRIDE
    DECLARE VIRTUAL SUB SetData (rec AS ANY PTR) OVERRIDE

    DECLARE FUNCTION First () AS TView PTR
    DECLARE SUB Insert (p AS TView PTR)
    DECLARE SUB InsertBefore (p AS TView PTR, target AS TView PTR)
    DECLARE SUB Remove (p AS TView PTR)
    DECLARE SUB InsertView (p AS TView PTR, target AS TView PTR)
    DECLARE SUB RemoveView (p AS TView PTR)
    DECLARE FUNCTION FocusNext (forwards AS BOOLEAN) AS BOOLEAN
    DECLARE SUB SelectNext (forwards AS BOOLEAN)
    DECLARE SUB ResetCurrent ()
    DECLARE SUB SetCurrent (p AS TView PTR, mode AS LONG)
    DECLARE FUNCTION ExecView (p AS TView PTR) AS USHORT
    DECLARE FUNCTION FindNext (forwards AS BOOLEAN) AS TView PTR
    DECLARE SUB PassEvent (p AS TView PTR, BYREF event AS TEvent)
END TYPE

' TBackground: the desktop's pattern.
TYPE TBackground EXTENDS TView
    pattern AS UBYTE
    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, aPattern AS UBYTE)
    DECLARE VIRTUAL SUB Draw () OVERRIDE
    DECLARE VIRTUAL FUNCTION GetPalette () AS STRING OVERRIDE
END TYPE

' TDeskTop: where the windows are, between the menu bar and the status
' line.
TYPE TDeskTop EXTENDS TGroup
    background AS TView PTR
    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect)
    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
END TYPE

' TFrame: a window's border, title and icons.
TYPE TFrame EXTENDS TView
    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect)
    DECLARE VIRTUAL SUB Draw () OVERRIDE
    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE VIRTUAL FUNCTION GetPalette () AS STRING OVERRIDE
    DECLARE SUB PutTitle (BYREF b AS TDrawBuffer, BYREF attr AS TColorAttr)
    DECLARE SUB PutIcons (BYREF b AS TDrawBuffer, BYREF frame AS TColorAttr, _
                          BYREF icons AS TColorAttr)
    DECLARE FUNCTION TrackIcon (BYREF event AS TEvent, l AS LONG, r AS LONG) AS BOOLEAN
    DECLARE SUB DragWindow (BYREF event AS TEvent, mode AS UBYTE)
    DECLARE SUB SendCommand (command AS USHORT)
END TYPE

' TWindow: a group with a frame, a title and a number, which can be moved,
' sized, zoomed and closed.
' TScrollBar: an arrow at each end and an indicator between them that
' shows a value from min to max. The arrows step by arStep, a click
' between an arrow and the indicator by pgStep, and the indicator can be
' dragged; each change is broadcast to the owner as cmScrollBarChanged,
' a click as cmScrollBarClicked. A bar one column wide is vertical.
TYPE TScrollBar EXTENDS TView
    value  AS LONG
    min    AS LONG
    max    AS LONG
    pgStep AS LONG
    arStep AS LONG
    chars  AS STRING ' the arrows, the page area, the indicator, an empty bar

    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect)
    DECLARE VIRTUAL SUB Draw () OVERRIDE
    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE VIRTUAL FUNCTION GetPalette () AS STRING OVERRIDE
    DECLARE VIRTUAL SUB ScrollDraw ()
    DECLARE VIRTUAL FUNCTION ScrollStep (part AS LONG) AS LONG

    DECLARE SUB SetParams (aValue AS LONG, aMin AS LONG, aMax AS LONG, aPgStep AS LONG, _
                           aArStep AS LONG)
    DECLARE SUB SetValue (aValue AS LONG)
    DECLARE SUB SetRange (aMin AS LONG, aMax AS LONG)
    DECLARE SUB SetStep (aPgStep AS LONG, aArStep AS LONG)
    DECLARE FUNCTION GetPos () AS LONG
    DECLARE FUNCTION GetSize () AS LONG
    DECLARE FUNCTION IsVertical () AS BOOLEAN
    DECLARE SUB DrawPos (pos AS LONG)
    DECLARE FUNCTION PartAt (mark AS LONG) AS LONG
    DECLARE FUNCTION MouseMark (BYREF event AS TEvent) AS LONG
    DECLARE SUB DragIndicator (BYREF event AS TEvent)
    DECLARE SUB Click (BYREF event AS TEvent)
    DECLARE FUNCTION KeyValue (BYREF event AS TEvent, BYREF target AS LONG) AS BOOLEAN
END TYPE

TYPE TWindow EXTENDS TGroup
    flags    AS UBYTE
    zoomRect AS TRect
    number   AS LONG
    palette  AS LONG
    title    AS STRING
    frame    AS TView PTR

    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, BYREF aTitle AS STRING, aNumber AS LONG)

    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE VIRTUAL FUNCTION GetPalette () AS STRING OVERRIDE
    DECLARE VIRTUAL SUB SetState (aState AS USHORT, enable AS BOOLEAN) OVERRIDE
    DECLARE VIRTUAL SUB SizeLimits (BYREF min AS TPoint, BYREF max AS TPoint) OVERRIDE
    DECLARE VIRTUAL SUB ShutDown () OVERRIDE

    DECLARE SUB Close ()
    DECLARE SUB Zoom ()
    DECLARE VIRTUAL FUNCTION GetTitle () AS STRING
    DECLARE SUB SetTitle (BYREF aTitle AS STRING)
    DECLARE FUNCTION Interior () AS TRect
    DECLARE FUNCTION StandardScrollBar (aOptions AS USHORT) AS TScrollBar PTR
    DECLARE FUNCTION IsZoomed () AS BOOLEAN
    DECLARE SUB WindowCommand (BYREF event AS TEvent)
END TYPE

' TDialog: a grey window that runs modally (ExecView, or the program's
' ExecuteDialog); ESC cancels it, RETURN presses its default button, and
' cmOK, cmCancel, cmYes and cmNo end it.
TYPE TDialog EXTENDS TWindow
    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, BYREF aTitle AS STRING)
    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE VIRTUAL FUNCTION GetPalette () AS STRING OVERRIDE
    DECLARE VIRTUAL FUNCTION Valid (command AS USHORT) AS BOOLEAN OVERRIDE
END TYPE

' TStaticText: a text in a view, wrapped at spaces to its width. CHR(10)
' starts a new line; a line starting with CHR(3) is centred.
TYPE TStaticText EXTENDS TView
    text AS STRING
    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, BYREF aText AS STRING)
    DECLARE VIRTUAL SUB Draw () OVERRIDE
    DECLARE VIRTUAL FUNCTION GetPalette () AS STRING OVERRIDE
    DECLARE VIRTUAL SUB GetText (BYREF s AS STRING)
END TYPE

' TButton: sends its command when pressed: clicked, its shortcut typed
' (ALT and the letter, or the letter where the focused view does not take
' it), SPACE while it is focused, or RETURN in its dialog while it is the
' default one. A button whose command is disabled does nothing.
TYPE TButton EXTENDS TView
    title     AS STRING
    command   AS USHORT
    flags     AS UBYTE
    amDefault AS BOOLEAN
    down      AS BOOLEAN ' shown pressed, while the mouse holds it

    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, BYREF aTitle AS STRING, aCommand AS USHORT, _
                         aFlags AS UBYTE)
    DECLARE VIRTUAL SUB Draw () OVERRIDE
    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE VIRTUAL FUNCTION GetPalette () AS STRING OVERRIDE
    DECLARE VIRTUAL SUB SetState (aState AS USHORT, enable AS BOOLEAN) OVERRIDE
    DECLARE VIRTUAL SUB Press ()

    DECLARE SUB DrawState (isDown AS BOOLEAN)
    DECLARE SUB DrawRounded (isDown AS BOOLEAN)
    DECLARE SUB MakeDefault (enable AS BOOLEAN)
    DECLARE SUB ButtonColors (BYREF text AS TColorAttr, BYREF shortcut AS TColorAttr)
    DECLARE FUNCTION PutTitle (BYREF b AS TDrawBuffer, at AS LONG, BYREF text AS TColorAttr, _
                               BYREF shortcut AS TColorAttr) AS LONG
    DECLARE SUB TrackMouse (BYREF event AS TEvent)
    DECLARE FUNCTION Presses (BYREF event AS TEvent) AS BOOLEAN
    DECLARE SUB Broadcast (BYREF event AS TEvent)
END TYPE

' TLabel: a text naming another view, such as an input line. A click on
' it, or ALT with its letter (the letter alone where the focused view
' does not take it), focuses that view; it shows brighter while the view
' has the focus.
TYPE TLabel EXTENDS TStaticText
    link  AS TView PTR
    light AS BOOLEAN
    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, BYREF aText AS STRING, aLink AS TView PTR)
    DECLARE VIRTUAL SUB Draw () OVERRIDE
    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE VIRTUAL FUNCTION GetPalette () AS STRING OVERRIDE
    DECLARE FUNCTION IsLabelKey (BYREF event AS TEvent) AS BOOLEAN
END TYPE

' A list of strings for a cluster's items (NewSItem).
TYPE TSItem
    value AS STRING
    next  AS TSItem PTR
END TYPE

' TCluster: items one per row, in columns, each with a box. The arrows
' move between them, SPACE or a click presses one, ALT with an item's
' letter (the letter alone while the cluster has the focus, or where the
' focused view does not take it) moves to it and presses it. Its data is
' value, a USHORT.
TYPE TCluster EXTENDS TView
    value      AS USHORT
    sel        AS LONG
    strings(ANY) AS STRING
    count      AS LONG

    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, aStrings AS TSItem PTR)
    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE VIRTUAL FUNCTION GetPalette () AS STRING OVERRIDE
    DECLARE VIRTUAL FUNCTION DataSize () AS LONG OVERRIDE
    DECLARE VIRTUAL SUB GetData (rec AS ANY PTR) OVERRIDE
    DECLARE VIRTUAL SUB SetData (rec AS ANY PTR) OVERRIDE
    DECLARE VIRTUAL FUNCTION Mark (item AS LONG) AS BOOLEAN
    DECLARE VIRTUAL SUB Press (item AS LONG)
    DECLARE VIRTUAL SUB MovedTo (item AS LONG)

    DECLARE SUB DrawBox (BYREF icon AS STRING, BYREF marker AS STRING)
    DECLARE FUNCTION ColumnWidth () AS LONG
    DECLARE FUNCTION Column (item AS LONG) AS LONG
    DECLARE FUNCTION Row (item AS LONG) AS LONG
    DECLARE FUNCTION FindSel (BYREF p AS TPoint) AS LONG
    DECLARE SUB ClickItem (BYREF event AS TEvent)
    DECLARE FUNCTION ItemOfKey (BYREF event AS TEvent) AS LONG
    DECLARE FUNCTION ClusterKey (BYREF event AS TEvent) AS BOOLEAN
END TYPE

' TCheckBoxes: each item on or off, a bit of value.
TYPE TCheckBoxes EXTENDS TCluster
    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, aStrings AS TSItem PTR)
    DECLARE VIRTUAL SUB Draw () OVERRIDE
    DECLARE VIRTUAL FUNCTION Mark (item AS LONG) AS BOOLEAN OVERRIDE
    DECLARE VIRTUAL SUB Press (item AS LONG) OVERRIDE
END TYPE

' TRadioButtons: one item on, its number the value.
TYPE TRadioButtons EXTENDS TCluster
    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, aStrings AS TSItem PTR)
    DECLARE VIRTUAL SUB Draw () OVERRIDE
    DECLARE VIRTUAL FUNCTION Mark (item AS LONG) AS BOOLEAN OVERRIDE
    DECLARE VIRTUAL SUB Press (item AS LONG) OVERRIDE
    DECLARE VIRTUAL SUB MovedTo (item AS LONG) OVERRIDE
    DECLARE VIRTUAL SUB SetData (rec AS ANY PTR) OVERRIDE
END TYPE

' TInputLine: a line of text to type in, which scrolls sideways when the
' text is longer than the field. The arrows, HOME and END move the
' cursor, with SHIFT they select; BACKSPACE and DEL delete, INS switches
' to overwriting, CTRL+Y empties it, typing replaces the selection. A
' click puts the cursor, dragging selects, a double click selects all.
' Its data is the text: maxLen bytes and a 0, a ZSTRING * (maxLen + 1).
TYPE TInputLine EXTENDS TView
    data     AS STRING
    maxLen   AS LONG
    curPos   AS LONG
    firstPos AS LONG
    selStart AS LONG
    selEnd   AS LONG
    anchor   AS LONG ' where a selection with SHIFT started

    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, aMaxLen AS LONG)
    DECLARE VIRTUAL SUB Draw () OVERRIDE
    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE VIRTUAL FUNCTION GetPalette () AS STRING OVERRIDE
    DECLARE VIRTUAL SUB SetState (aState AS USHORT, enable AS BOOLEAN) OVERRIDE
    DECLARE VIRTUAL FUNCTION DataSize () AS LONG OVERRIDE
    DECLARE VIRTUAL SUB GetData (rec AS ANY PTR) OVERRIDE
    DECLARE VIRTUAL SUB SetData (rec AS ANY PTR) OVERRIDE

    DECLARE SUB SelectAll (enable AS BOOLEAN)
    DECLARE FUNCTION CanScroll (delta AS LONG) AS BOOLEAN
    DECLARE SUB SelectRange (a AS LONG, b AS LONG)
    DECLARE SUB DeleteSelect ()
    DECLARE SUB TypeChar (c AS STRING)
    DECLARE SUB DeleteChar (before AS BOOLEAN)
    DECLARE FUNCTION MoveKey (BYREF event AS TEvent) AS BOOLEAN
    DECLARE FUNCTION InputKey (BYREF event AS TEvent) AS BOOLEAN
    DECLARE SUB KeepCursorInView ()
    DECLARE FUNCTION MousePos (BYREF event AS TEvent) AS LONG
    DECLARE SUB ClickLine (BYREF event AS TEvent)
END TYPE

' TStringCollection: strings kept sorted (case matters), without
' duplicates unless duplicates is set. A list box shows one.
TYPE TStringCollection
    items(ANY) AS STRING
    count      AS LONG
    duplicates AS BOOLEAN
    DECLARE FUNCTION At (index AS LONG) AS STRING
    DECLARE SUB AtInsert (index AS LONG, BYREF item AS STRING)
    DECLARE SUB AtDelete (index AS LONG)
    DECLARE FUNCTION Search (BYREF key AS STRING, BYREF index AS LONG) AS BOOLEAN
    DECLARE SUB Insert (BYREF item AS STRING)
    DECLARE FUNCTION IndexOf (BYREF item AS STRING) AS LONG
    DECLARE SUB FreeAll ()
END TYPE

' TListViewer: items in one or more columns, a focused one, and scroll
' bars. The arrows, PGUP, PGDN, HOME and END move the focus, a click
' focuses an item (dragging past the ends scrolls), and a double click or
' SPACE selects it: the owner gets cmListItemSelected. A descendant gives
' the texts (GetText).
TYPE TListViewer EXTENDS TView
    hScrollBar AS TScrollBar PTR
    vScrollBar AS TScrollBar PTR
    numCols    AS LONG
    topItem    AS LONG
    focused    AS LONG
    range      AS LONG

    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, aNumCols AS LONG, aHScrollBar AS TScrollBar PTR, _
                         aVScrollBar AS TScrollBar PTR)
    DECLARE VIRTUAL SUB Draw () OVERRIDE
    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE VIRTUAL FUNCTION GetPalette () AS STRING OVERRIDE
    DECLARE VIRTUAL FUNCTION GetText (item AS LONG, maxLen AS LONG) AS STRING
    DECLARE VIRTUAL FUNCTION IsSelected (item AS LONG) AS BOOLEAN
    DECLARE VIRTUAL SUB SelectItem (item AS LONG)
    DECLARE VIRTUAL SUB FocusItem (item AS LONG)

    DECLARE SUB FocusItemNum (item AS LONG)
    DECLARE SUB SetRange (aRange AS LONG)
    DECLARE FUNCTION Shown () AS LONG
    DECLARE FUNCTION ColumnWidth () AS LONG
    DECLARE SUB DrawItem (BYREF b AS TDrawBuffer, item AS LONG, x AS LONG, y AS LONG)
    DECLARE FUNCTION ItemAtMouse (BYREF event AS TEvent) AS LONG
    DECLARE SUB ClickList (BYREF event AS TEvent)
    DECLARE FUNCTION KeyItem (BYREF event AS TEvent, BYREF target AS LONG) AS BOOLEAN
    DECLARE SUB ScrollBroadcast (BYREF event AS TEvent)
END TYPE

' A list box's data (TListBoxRec): the strings and the item focused.
TYPE TListBoxRec FIELD = 1
    list      AS TStringCollection PTR
    selection AS USHORT
END TYPE

' TListBox: a list viewer over a TStringCollection, which it frees when
' it gets another (NewList); the last one is the program's to free, as a
' dialog's data record holds it. Its data is a TListBoxRec.
TYPE TListBox EXTENDS TListViewer
    list AS TStringCollection PTR

    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, aNumCols AS LONG, aScrollBar AS TScrollBar PTR)
    DECLARE VIRTUAL FUNCTION GetText (item AS LONG, maxLen AS LONG) AS STRING OVERRIDE
    DECLARE VIRTUAL FUNCTION DataSize () AS LONG OVERRIDE
    DECLARE VIRTUAL SUB GetData (rec AS ANY PTR) OVERRIDE
    DECLARE VIRTUAL SUB SetData (rec AS ANY PTR) OVERRIDE
    DECLARE VIRTUAL SUB NewList (aList AS TStringCollection PTR)
END TYPE

' An entry of a directory, as a file dialog lists it (TSearchRec): its
' attributes (fbDirectory and the others of dir.bi; a drive, "#8", has
' the volume bit &H08), its size and its name.
TYPE TSearchRec
    attr AS LONG
    size AS LONGINT
    name AS STRING
END TYPE

' TFileList: a file dialog's list of the entries of a directory, in two
' columns: ".." first, then the directories, the files the wildcard
' matches, and the drives. Focusing one tells the dialog (cmFileFocused),
' choosing one (a double click, SPACE) opens it (cmFileDoubleClicked).
TYPE TFileList EXTENDS TListBox
    entries(ANY) AS TSearchRec
    count        AS LONG
    drives(ANY)  AS LONG ' the drives' device numbers, listed after the files

    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, aScrollBar AS TScrollBar PTR)
    DECLARE VIRTUAL FUNCTION GetText (item AS LONG, maxLen AS LONG) AS STRING OVERRIDE
    DECLARE VIRTUAL SUB FocusItem (item AS LONG) OVERRIDE
    DECLARE VIRTUAL SUB SelectItem (item AS LONG) OVERRIDE
    DECLARE VIRTUAL FUNCTION DataSize () AS LONG OVERRIDE
    DECLARE VIRTUAL SUB GetData (rec AS ANY PTR) OVERRIDE
    DECLARE VIRTUAL SUB SetData (rec AS ANY PTR) OVERRIDE

    DECLARE SUB ReadDirectory (BYREF aDirectory AS STRING, BYREF aWildCard AS STRING)
    DECLARE SUB AddEntry (BYREF aName AS STRING, aAttr AS LONG, aSize AS LONGINT)
    DECLARE SUB SortEntries ()
    DECLARE FUNCTION ComesBefore (BYREF a AS TSearchRec, BYREF b AS TSearchRec) AS BOOLEAN
END TYPE

' TFileInputLine: a file dialog's name line, which shows the entry the
' list focuses while the user is not typing in it.
TYPE TFileInputLine EXTENDS TInputLine
    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, aMaxLen AS LONG)
    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
END TYPE

' TFileInfoPane: a file dialog's pane, with the directory and wildcard,
' then the entry the list focuses (or what went wrong).
TYPE TFileInfoPane EXTENDS TView
    fileBlock AS TSearchRec
    errorText AS STRING ' shown instead of the entry until the focus moves

    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect)
    DECLARE VIRTUAL SUB Draw () OVERRIDE
    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE VIRTUAL FUNCTION GetPalette () AS STRING OVERRIDE
END TYPE

' TFileDialog: choosing a file to open or to save as. It keeps its own
' directory, with "/" at its end; on SIXTYFOUR OS, opening a drive ("#9")
' selects it, and the drive the program had is selected again unless a
' file is chosen. Its data is the file's whole path, as a ZSTRING.
TYPE TFileDialog EXTENDS TDialog
    fileName   AS TFileInputLine PTR
    fileList   AS TFileList PTR
    infoPane   AS TFileInfoPane PTR
    wildCard   AS STRING
    directory  AS STRING
    drive      AS LONG   ' the drive shown (SIXTYFOUR OS), 0 under FreeBASIC
    startDrive AS LONG   ' the one the program had
    chosen     AS STRING ' the file chosen, once Valid has taken it

    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF aWildCard AS STRING, BYREF aTitle AS STRING, _
                         BYREF inputName AS STRING, aOptions AS USHORT, histId AS UBYTE)
    DECLARE VIRTUAL SUB ShutDown () OVERRIDE
    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE VIRTUAL FUNCTION Valid (command AS USHORT) AS BOOLEAN OVERRIDE
    DECLARE VIRTUAL FUNCTION DataSize () AS LONG OVERRIDE
    DECLARE VIRTUAL SUB GetData (rec AS ANY PTR) OVERRIDE
    DECLARE VIRTUAL SUB SetData (rec AS ANY PTR) OVERRIDE

    DECLARE SUB GetFileName (BYREF s AS STRING)
    DECLARE SUB AddButtons (BYREF title AS STRING, aOptions AS USHORT)
    DECLARE SUB FindDrives ()
    DECLARE SUB ReadDirectory ()
    DECLARE FUNCTION ChangeDir (BYREF aDirectory AS STRING) AS BOOLEAN
    DECLARE SUB GoDrive (device AS LONG)
    DECLARE SUB ShowError (BYREF text AS STRING)
    DECLARE FUNCTION OpenName (BYREF typed AS STRING) AS BOOLEAN
    DECLARE FUNCTION FExpand (BYREF path AS STRING) AS STRING
    DECLARE FUNCTION WithExtension (BYREF path AS STRING) AS STRING
END TYPE

' The Find and Replace dialogs' data (TEditor.editorDialog's edFind and
' edReplace).
TYPE TFindDialogRec
    find    AS ZSTRING * maxFindStrLen
    options AS USHORT
END TYPE

TYPE TReplaceDialogRec
    find    AS ZSTRING * maxFindStrLen
    replace AS ZSTRING * maxReplaceStrLen
    options AS USHORT
END TYPE

' What TEditor asks the user through: a dialog's number (edFind and the
' others) and its data; it gives the command that ended it.
TYPE TEditorDialog AS FUNCTION (aDialog AS LONG, info AS ANY PTR) AS USHORT

' TIndicator: where an editor's cursor is, "line:column", on its
' window's bottom line, with a mark when the text has changed.
TYPE TIndicator EXTENDS TView
    location AS TPoint
    modified AS BOOLEAN

    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect)
    DECLARE VIRTUAL SUB Draw () OVERRIDE
    DECLARE VIRTUAL FUNCTION GetPalette () AS STRING OVERRIDE
    DECLARE VIRTUAL SUB SetState (aState AS USHORT, enable AS BOOLEAN) OVERRIDE

    DECLARE SUB SetValue (BYREF aLocation AS TPoint, aModified AS BOOLEAN)
END TYPE

' TEditor: a view that edits text. buffer holds the text, lines ending
' in LF; curPtr is the cursor's place in it, selStart to selEnd the
' selection. delta is the first column and line shown, limit the text's
' width and lines, curPos the cursor's column and line. Undo takes back
' the last group of changes: insCount bytes inserted at undoPtr after
' delText was deleted there. The clipboard, the search and the dialogs
' are the same for all editors.
TYPE TEditor EXTENDS TView
    hScrollBar AS TScrollBar PTR
    vScrollBar AS TScrollBar PTR
    indicator  AS TIndicator PTR
    buffer     AS STRING
    bufSize    AS LONG    ' the most bytes the text may have
    curPtr     AS LONG
    selStart   AS LONG
    selEnd     AS LONG
    drawPtr    AS LONG    ' where line delta.y starts
    delta      AS TPoint
    limit      AS TPoint
    curPos     AS TPoint
    goalCol    AS LONG    ' the column up and down keep
    tabSize    AS LONG
    overwrite  AS BOOLEAN
    autoIndent AS BOOLEAN
    modified   AS BOOLEAN
    isValid    AS BOOLEAN
    canUndo    AS BOOLEAN
    undoPtr    AS LONG
    insCount   AS LONG
    delText    AS STRING

    STATIC clipboard    AS STRING
    STATIC editorFlags  AS USHORT
    STATIC findStr      AS STRING
    STATIC replaceStr   AS STRING
    STATIC editorDialog AS TEditorDialog

    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, aHScrollBar AS TScrollBar PTR, _
                         aVScrollBar AS TScrollBar PTR, aIndicator AS TIndicator PTR, _
                         aBufSize AS LONG)
    DECLARE VIRTUAL SUB Draw () OVERRIDE
    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE VIRTUAL FUNCTION GetPalette () AS STRING OVERRIDE
    DECLARE VIRTUAL SUB SetState (aState AS USHORT, enable AS BOOLEAN) OVERRIDE
    DECLARE VIRTUAL SUB ChangeBounds (BYREF bounds AS TRect) OVERRIDE
    DECLARE VIRTUAL SUB ShutDown () OVERRIDE
    DECLARE VIRTUAL FUNCTION Valid (command AS USHORT) AS BOOLEAN OVERRIDE
    DECLARE VIRTUAL SUB UpdateCommands ()

    DECLARE FUNCTION BufChar (p AS LONG) AS LONG
    DECLARE FUNCTION LineStart (p AS LONG) AS LONG
    DECLARE FUNCTION LineEnd (p AS LONG) AS LONG
    DECLARE FUNCTION NextLine (p AS LONG) AS LONG
    DECLARE FUNCTION PrevLine (p AS LONG) AS LONG
    DECLARE FUNCTION LineMove (p AS LONG, count AS LONG) AS LONG
    DECLARE FUNCTION NextColumn (col AS LONG, c AS LONG) AS LONG
    DECLARE FUNCTION CharPos (p AS LONG, target AS LONG) AS LONG
    DECLARE FUNCTION CharPtr (p AS LONG, target AS LONG) AS LONG
    DECLARE FUNCTION CountLines (from AS LONG, upTo AS LONG) AS LONG
    DECLARE FUNCTION IsWordChar (c AS LONG) AS BOOLEAN

    DECLARE SUB DrawLine (y AS LONG, p AS LONG)
    DECLARE SUB TextSize ()
    DECLARE SUB TrackCursor ()
    DECLARE SUB ScrollTo (x AS LONG, y AS LONG)
    DECLARE SUB Update ()
    DECLARE SUB SetCmdState (command AS LONG, enable AS BOOLEAN)
    DECLARE FUNCTION Active () AS BOOLEAN

    DECLARE SUB SetSelect (newStart AS LONG, newEnd AS LONG, curStart AS BOOLEAN)
    DECLARE FUNCTION HasSelection () AS BOOLEAN
    DECLARE FUNCTION InsertAt (p AS LONG, BYREF s AS STRING) AS BOOLEAN
    DECLARE SUB DeleteRange (p AS LONG, n AS LONG)
    DECLARE SUB DeleteSelect ()
    DECLARE FUNCTION InsertText (BYREF s AS STRING, selectText AS BOOLEAN) AS BOOLEAN
    DECLARE SUB SetText (BYREF s AS STRING)
    DECLARE SUB Undo ()
    DECLARE SUB ToggleInsMode ()
    DECLARE SUB ClipCopy ()
    DECLARE SUB ClipCut ()
    DECLARE SUB ClipPaste ()
    DECLARE FUNCTION DoCommand (command AS USHORT) AS BOOLEAN

    DECLARE FUNCTION MovedTo (key AS LONG) AS LONG
    DECLARE FUNCTION MoveKey (BYREF event AS TEvent) AS BOOLEAN
    DECLARE SUB NewLine ()
    DECLARE SUB TabKey ()
    DECLARE SUB DeleteKey (before AS BOOLEAN)
    DECLARE FUNCTION CtrlCommand (key AS LONG) AS USHORT
    DECLARE FUNCTION KeyEditor (BYREF event AS TEvent) AS BOOLEAN
    DECLARE FUNCTION PositionAt (BYREF where AS TPoint) AS LONG
    DECLARE SUB SelectWord (p AS LONG)
    DECLARE SUB ClickEditor (BYREF event AS TEvent)

    DECLARE FUNCTION Search (BYREF findText AS STRING, opts AS USHORT) AS BOOLEAN
    DECLARE SUB DoSearchReplace ()
    DECLARE SUB Find ()
    DECLARE SUB Replace ()
END TYPE

' TMemo: an editor in a dialog; its data is the text's length, a USHORT,
' then the text, up to bufSize bytes.
TYPE TMemo EXTENDS TEditor
    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, aHScrollBar AS TScrollBar PTR, _
                         aVScrollBar AS TScrollBar PTR, aIndicator AS TIndicator PTR, _
                         aBufSize AS LONG)
    DECLARE VIRTUAL FUNCTION GetPalette () AS STRING OVERRIDE
    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE VIRTUAL FUNCTION DataSize () AS LONG OVERRIDE
    DECLARE VIRTUAL SUB GetData (rec AS ANY PTR) OVERRIDE
    DECLARE VIRTUAL SUB SetData (rec AS ANY PTR) OVERRIDE
END TYPE

' TFileEditor: an editor of a file, fileName ("" for a new text). Save
' and Save as write it; it asks about unsaved changes before it closes.
TYPE TFileEditor EXTENDS TEditor
    fileName AS STRING

    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, aHScrollBar AS TScrollBar PTR, _
                         aVScrollBar AS TScrollBar PTR, aIndicator AS TIndicator PTR, _
                         BYREF aFileName AS STRING)
    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE VIRTUAL FUNCTION Valid (command AS USHORT) AS BOOLEAN OVERRIDE
    DECLARE VIRTUAL SUB UpdateCommands () OVERRIDE

    DECLARE FUNCTION LoadFile () AS BOOLEAN
    DECLARE FUNCTION Save () AS BOOLEAN
    DECLARE FUNCTION SaveAs () AS BOOLEAN
    DECLARE FUNCTION SaveFile () AS BOOLEAN
END TYPE

' TEditWindow: a window with a file editor filling it, its scroll bars
' and its indicator; its title is the file's name, or Untitled.
TYPE TEditWindow EXTENDS TWindow
    editor AS TFileEditor PTR

    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, BYREF aFileName AS STRING, aNumber AS LONG)
    DECLARE VIRTUAL FUNCTION GetTitle () AS STRING OVERRIDE
    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE VIRTUAL SUB SizeLimits (BYREF min AS TPoint, BYREF max AS TPoint) OVERRIDE
END TYPE

' A menu's item (TMenuItem): a command, a submenu, or (name "") a line
' between items. NewItem, NewSubMenu and NewLine make them.
TYPE TMenuItem
    next     AS TMenuItem PTR
    name     AS STRING      ' with ~ around the letter that chooses it
    command  AS USHORT
    disabled AS BOOLEAN     ' its command is disabled
    keyCode  AS USHORT      ' a key that sends the command from anywhere, or 0
    helpCtx  AS USHORT
    param    AS STRING      ' that key's name, shown at the right
    subMenu  AS TMenuF PTR  ' a submenu's items
END TYPE

' A menu (TMenu): its items, and the one current when it opens.
TYPE TMenu
    items   AS TMenuItem PTR
    default AS TMenuItem PTR
END TYPE

' A menu running (TMenuView.Execute): the event it handles, what it is to
' do next, and the command chosen.
TYPE TMenuRun
    event       AS TEvent
    action      AS LONG    ' doNothing, doSelect or doReturn
    autoSelect  AS BOOLEAN ' open the current item's submenu at once
    mouseActive AS BOOLEAN ' the mouse has been on an item
    result      AS USHORT
END TYPE

' TMenuView: what the menu bar and the menu boxes share. While a menu is
' open it runs modally (Execute).
TYPE TMenuView EXTENDS TView
    parentMenu AS TMenuView PTR
    menu       AS TMenu PTR
    current    AS TMenuItem PTR

    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect)

    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE VIRTUAL FUNCTION GetPalette () AS STRING OVERRIDE
    DECLARE VIRTUAL FUNCTION Execute () AS USHORT OVERRIDE
    DECLARE VIRTUAL FUNCTION GetHelpCtx () AS USHORT OVERRIDE
    DECLARE VIRTUAL FUNCTION GetItemRect (item AS TMenuItem PTR) AS TRect
    DECLARE VIRTUAL FUNCTION NewSubView (BYREF bounds AS TRect, aMenu AS TMenu PTR, _
                                         aParentMenu AS TMenuView PTR) AS TMenuView PTR

    DECLARE FUNCTION FindItem (ch AS STRING) AS TMenuItem PTR
    DECLARE FUNCTION HotKey (keyCode AS USHORT) AS TMenuItem PTR
    DECLARE FUNCTION FindHotKey (p AS TMenuItem PTR, keyCode AS USHORT) AS TMenuItem PTR
    DECLARE FUNCTION UpdateMenu (aMenu AS TMenu PTR) AS BOOLEAN
    DECLARE FUNCTION TopMenu () AS TMenuView PTR
    DECLARE FUNCTION IsBar () AS BOOLEAN
    DECLARE SUB TrackMouse (BYREF r AS TMenuRun)
    DECLARE SUB TrackKey (forwards AS BOOLEAN)
    DECLARE FUNCTION MouseInOwner (BYREF event AS TEvent) AS BOOLEAN
    DECLARE FUNCTION MouseInMenus (BYREF event AS TEvent) AS BOOLEAN
    DECLARE SUB RunMouse (BYREF r AS TMenuRun)
    DECLARE SUB RunLetter (BYREF r AS TMenuRun)
    DECLARE SUB RunKey (BYREF r AS TMenuRun)
    DECLARE SUB RunEvent (BYREF r AS TMenuRun)
    DECLARE SUB OpenSubMenu (BYREF r AS TMenuRun)
    DECLARE SUB SelectFrom (BYREF event AS TEvent)
    DECLARE SUB ItemColors (item AS TMenuItem PTR, BYREF text AS TColorAttr, _
                            BYREF shortcut AS TColorAttr)
END TYPE

' TMenuBar: the menu across the top row.
TYPE TMenuBar EXTENDS TMenuView
    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, aMenu AS TMenu PTR)
    DECLARE VIRTUAL SUB Draw () OVERRIDE
    DECLARE VIRTUAL SUB ShutDown () OVERRIDE
END TYPE

' TMenuBox: a menu in a framed box with a shadow, below the bar or beside
' another box.
TYPE TMenuBox EXTENDS TMenuView
    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, aMenu AS TMenu PTR, aParentMenu AS TMenuView PTR)
    DECLARE VIRTUAL SUB Draw () OVERRIDE
    DECLARE SUB FrameLine (BYREF b AS TDrawBuffer, BYREF chars AS STRING, _
                           BYREF frame AS TColorAttr, BYREF fill AS TColorAttr)
    DECLARE SUB DrawItem (BYREF b AS TDrawBuffer, item AS TMenuItem PTR)
END TYPE

' A key on the status line (TStatusItem); text "" for a key that works but
' does not show. NewStatusKey makes them.
TYPE TStatusItem
    next    AS TStatusItem PTR
    text    AS STRING ' with ~ around the key's name
    keyCode AS USHORT
    command AS USHORT
END TYPE

' The keys shown while the focused view's help context is from min to max
' (TStatusDef). NewStatusDef makes them.
TYPE TStatusDef
    next  AS TStatusDef PTR
    min   AS USHORT
    max   AS USHORT
    items AS TStatusItem PTR
END TYPE

' TStatusLine: the bottom row, with the keys that work now and a hint
' (Hint, which a program's own status line may give). A hint that changes
' (where a cursor is) is drawn again when the program is idle.
TYPE TStatusLine EXTENDS TView
    defs      AS TStatusDef PTR
    items     AS TStatusItem PTR ' the definition's for the help context now
    pressed   AS TStatusItem PTR ' shown pressed while the mouse holds it
    shownHint AS STRING          ' the hint last drawn

    DECLARE CONSTRUCTOR ()
    DECLARE CONSTRUCTOR (BYREF bounds AS TRect, aDefs AS TStatusDef PTR)

    DECLARE VIRTUAL SUB Draw () OVERRIDE
    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE VIRTUAL FUNCTION GetPalette () AS STRING OVERRIDE
    DECLARE VIRTUAL SUB ShutDown () OVERRIDE
    DECLARE VIRTUAL FUNCTION Hint (aHelpCtx AS USHORT) AS STRING

    DECLARE SUB Update ()
    DECLARE SUB DrawSelect (selected AS TStatusItem PTR)
    DECLARE FUNCTION ItemMouseIsIn (BYREF mouse AS TPoint) AS TStatusItem PTR
    DECLARE SUB TrackItem (BYREF event AS TEvent)
END TYPE

' TProgram: the root of the views. It takes the screen, holds the desktop,
' the status line and the menu bar, makes events of the keys and the
' mouse, and draws the screen when a view asked for it, before it waits
' for the next event. TApplication is the one a program extends; its
' InitMenuBar and InitStatusLine give its own menu and keys.
TYPE TProgram EXTENDS TGroup
    started AS BOOLEAN
    pending AS TEvent

    DECLARE CONSTRUCTOR ()
    DECLARE DESTRUCTOR ()

    DECLARE VIRTUAL SUB HandleEvent (BYREF event AS TEvent) OVERRIDE
    DECLARE VIRTUAL SUB GetEvent (BYREF event AS TEvent)
    DECLARE VIRTUAL SUB PutEvent (BYREF event AS TEvent)
    DECLARE VIRTUAL SUB Idle ()
    DECLARE VIRTUAL SUB InitDeskTop ()
    DECLARE VIRTUAL SUB InitMenuBar ()
    DECLARE VIRTUAL SUB InitStatusLine ()
    DECLARE VIRTUAL FUNCTION ExecuteDialog (d AS TDialog PTR, rec AS ANY PTR) AS USHORT

    DECLARE SUB Init ()
    DECLARE SUB Run ()
    DECLARE SUB Done ()
    DECLARE SUB Redraw ()
END TYPE

TYPE TApplication EXTENDS TProgram
    DECLARE CONSTRUCTOR ()
END TYPE

' The program, its desktop, menu bar and status line, and the modal view
' events go to.
DIM SHARED application AS TProgram PTR
DIM SHARED deskTop     AS TDeskTop PTR
DIM SHARED menuBar     AS TMenuView PTR
DIM SHARED statusLine  AS TStatusLine PTR
DIM SHARED tvTopView   AS TView PTR

' The screen the views are drawn into: a cell's character and colours,
' at y * tvScreenWidth + x; and the cursor. Only what changed is drawn
' again: tvDirty holds the tvDirtyCount parts of the screen views asked
' for, apart where that is cheaper than together (tvMarkDirty);
' tvPaintClip is the part being drawn, which views' writes are cut to;
' tvCursorMoved asks only for the cursor to be put again.
CONST tvDirtyParts = 4 ' how many separate parts can wait to be drawn
DIM SHARED tvScreenWidth  AS LONG
DIM SHARED tvScreenHeight AS LONG
DIM SHARED tvDirty(0 TO tvDirtyParts - 1) AS TRect
DIM SHARED tvDirtyCount   AS LONG
DIM SHARED tvPaintClip    AS TRect
DIM SHARED tvCursorMoved  AS BOOLEAN
DIM SHARED tvCh()         AS UBYTE
DIM SHARED tvFg()         AS ULONG
DIM SHARED tvBg()         AS ULONG
DIM SHARED tvCursor       AS TPoint
DIM SHARED tvCursorOn     AS BOOLEAN

' The style and the theme: the colours a palette's numbers end at.
CONST stClassic   = 0
CONST stWorkbench = 1
DIM SHARED tvStyle      AS TStyle
DIM SHARED tvStyleSet   AS BOOLEAN
DIM SHARED tvTheme(0 TO 255) AS TColorAttr

' The commands enabled.
DIM SHARED tvCommands        AS TCommandSet
DIM SHARED tvCommandsChanged AS BOOLEAN

DECLARE FUNCTION Message (receiver AS TView PTR, aWhat AS USHORT, aCommand AS USHORT, _
                          aInfoPtr AS ANY PTR) AS ANY PTR
DECLARE SUB Destroy (p AS TView PTR)
DECLARE SUB SetStyle (style AS LONG)
DECLARE FUNCTION CStrLen (BYREF s AS STRING) AS LONG
DECLARE FUNCTION HotKey (BYREF s AS STRING) AS STRING
DECLARE FUNCTION GetAltChar (keyCode AS USHORT) AS STRING
DECLARE FUNCTION GetAltCode (c AS STRING) AS USHORT

DECLARE FUNCTION NewSItem (BYREF aStr AS STRING, aNext AS TSItem PTR) AS TSItem PTR
DECLARE FUNCTION MessageBox (BYREF msg AS STRING, aOptions AS USHORT) AS USHORT
DECLARE FUNCTION MessageBoxRect (BYREF r AS TRect, BYREF msg AS STRING, aOptions AS USHORT) _
                                 AS USHORT

DECLARE FUNCTION NewMenu (items AS TMenuItem PTR) AS TMenu PTR
DECLARE FUNCTION NewItem (BYREF aName AS STRING, BYREF aParam AS STRING, aKeyCode AS USHORT, _
                          aCommand AS USHORT, aHelpCtx AS USHORT, aNext AS TMenuItem PTR) _
                          AS TMenuItem PTR
DECLARE FUNCTION NewSubMenu (BYREF aName AS STRING, aHelpCtx AS USHORT, aSubMenu AS TMenu PTR, _
                             aNext AS TMenuItem PTR) AS TMenuItem PTR
DECLARE FUNCTION NewLine (aNext AS TMenuItem PTR) AS TMenuItem PTR
DECLARE SUB DisposeMenu (aMenu AS TMenu PTR)
DECLARE FUNCTION NewStatusDef (aMin AS USHORT, aMax AS USHORT, aItems AS TStatusItem PTR, _
                               aNext AS TStatusDef PTR) AS TStatusDef PTR
DECLARE FUNCTION NewStatusKey (BYREF aText AS STRING, aKeyCode AS USHORT, aCommand AS USHORT, _
                               aNext AS TStatusItem PTR) AS TStatusItem PTR

DECLARE FUNCTION tvPoint (x AS LONG, y AS LONG) AS TPoint
DECLARE FUNCTION tvColorFromAttr (attr AS LONG) AS TColorAttr
DECLARE FUNCTION tvThemeColor (index AS LONG) AS TColorAttr
DECLARE SUB tvScreenBegin ()
DECLARE SUB tvScreenEnd ()
DECLARE SUB tvScreenShow ()
DECLARE FUNCTION tvReadKey (BYREF event AS TEvent) AS BOOLEAN
DECLARE FUNCTION tvReadMouse (BYREF where AS TPoint, BYREF buttons AS LONG) AS BOOLEAN
DECLARE SUB tvWait ()
DECLARE SUB tvPaint (v AS TView PTR)
DECLARE SUB tvPaintGroup (g AS TGroup PTR, BYREF area AS TRect)
DECLARE SUB tvPlaceCursor (top AS TView PTR)
DECLARE FUNCTION tvClipOf (v AS TView PTR) AS TRect
DECLARE SUB tvMarkDirty (BYREF r AS TRect)
DECLARE SUB tvMarkView (v AS TView PTR)
