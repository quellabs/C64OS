' Turbo Vision for SIXTYFOUR OS BASIC: the types (tvision.bi). Each
' class is declared here; the files after this one hold their procedures.

TYPE TGroupF AS TGroup
TYPE TProgramF AS TProgram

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
    DECLARE FUNCTION GetTitle () AS STRING
    DECLARE SUB SetTitle (BYREF aTitle AS STRING)
    DECLARE FUNCTION Interior () AS TRect
    DECLARE FUNCTION IsZoomed () AS BOOLEAN
    DECLARE SUB WindowCommand (BYREF event AS TEvent)
END TYPE

' TProgram: the root of the views. It takes the screen, holds the desktop
' (and later the menu bar and the status line), makes events of the keys
' and the mouse, and draws the screen when a view asked for it, before it
' waits for the next event. TApplication is the one a program extends.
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

    DECLARE SUB Init ()
    DECLARE SUB Run ()
    DECLARE SUB Done ()
    DECLARE SUB Redraw ()
END TYPE

TYPE TApplication EXTENDS TProgram
    DECLARE CONSTRUCTOR ()
END TYPE

' The program, its desktop, and the modal view events go to.
DIM SHARED application AS TProgram PTR
DIM SHARED deskTop     AS TDeskTop PTR
DIM SHARED tvTopView   AS TView PTR

' The screen the views are drawn into: a cell's character and colours,
' at y * tvScreenWidth + x; and the cursor.
DIM SHARED tvScreenWidth  AS LONG
DIM SHARED tvScreenHeight AS LONG
DIM SHARED tvScreenDirty  AS BOOLEAN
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
DECLARE SUB tvPlaceCursor (top AS TView PTR)
DECLARE FUNCTION tvClipOf (v AS TView PTR) AS TRect
