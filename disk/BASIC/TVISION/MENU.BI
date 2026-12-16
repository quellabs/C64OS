' Turbo Vision for SIXTYFOUR OS BASIC: menus (tvision.bi). A menu is
' data, built front to back as Turbo Vision's Pascal version builds it:
'
'     NewMenu( _
'         NewSubMenu("~F~ile", hcNoContext, NewMenu( _
'             NewItem("~O~pen...", "F3", kbF3, cmOpen, hcNoContext, _
'             NewLine( _
'             NewItem("E~x~it", "Alt+X", kbAltX, cmQuit, hcNoContext, 0)))), _
'         0))
'
' TMenuView is what the menu bar and the menu boxes share. While a menu is
' open it runs modally (Execute): the arrows move between its items,
' RETURN or a click chooses one, a letter chooses the item it marks, ESC
' goes back; an item with a submenu opens a menu box below or beside it,
' which runs in its turn. The command chosen comes back to the menu bar,
' which sends it.

CONST doNothing = 0
CONST doSelect  = 1
CONST doReturn  = 2

' The letters ALT goes with, by their keys' scan codes from &H10: the
' rows of the keyboard, as Turbo Vision's getAltChar numbers them.
CONST tvAltLetters = "QWERTYUIOP    ASDFGHJKL     ZXCVBNM"

' The letter ALT was held with for a key, in capitals; "" for any other.
FUNCTION GetAltChar (keyCode AS USHORT) AS STRING
    IF (keyCode AND &HFF) <> 0 THEN RETURN ""
    DIM at AS LONG = (keyCode SHR 8) - &H10
    IF at < 0 ORELSE at >= LEN(tvAltLetters) THEN RETURN ""
    RETURN TRIM(MID(tvAltLetters, at + 1, 1))
END FUNCTION

' The key ALT and a letter make (kbAltF for "f"); 0 for anything else.
FUNCTION GetAltCode (c AS STRING) AS USHORT
    DIM at AS LONG = INSTR(tvAltLetters, UCASE(LEFT(c, 1)))
    IF c = "" ORELSE c = " " ORELSE at = 0 THEN RETURN 0
    RETURN (at - 1 + &H10) * 256
END FUNCTION

' A menu of items; the first is current when it first opens.
FUNCTION NewMenu (items AS TMenuItem PTR) AS TMenu PTR
    DIM m AS TMenu PTR = NEW TMenu
    m->items   = items
    m->default = items
    RETURN m
END FUNCTION

' An item that sends a command; a key may send it from anywhere, its name
' shown at the right (param).
FUNCTION NewItem (BYREF aName AS STRING, BYREF aParam AS STRING, aKeyCode AS USHORT, _
                  aCommand AS USHORT, aHelpCtx AS USHORT, aNext AS TMenuItem PTR) _
                  AS TMenuItem PTR
    DIM p AS TMenuItem PTR = NEW TMenuItem
    p->name     = aName
    p->param    = aParam
    p->keyCode  = aKeyCode
    p->command  = aCommand
    p->helpCtx  = aHelpCtx
    p->next     = aNext
    p->disabled = NOT TView.CommandEnabled(aCommand)
    RETURN p
END FUNCTION

' An item that opens a submenu.
FUNCTION NewSubMenu (BYREF aName AS STRING, aHelpCtx AS USHORT, aSubMenu AS TMenu PTR, _
                     aNext AS TMenuItem PTR) AS TMenuItem PTR
    DIM p AS TMenuItem PTR = NEW TMenuItem
    p->name    = aName
    p->helpCtx = aHelpCtx
    p->subMenu = aSubMenu
    p->next    = aNext
    RETURN p
END FUNCTION

' A line between the items of a menu box.
FUNCTION NewLine (aNext AS TMenuItem PTR) AS TMenuItem PTR
    DIM p AS TMenuItem PTR = NEW TMenuItem
    p->next = aNext
    RETURN p
END FUNCTION

' Frees a menu, its items and their submenus.
SUB DisposeMenu (aMenu AS TMenu PTR)
    IF aMenu = 0 THEN EXIT SUB
    DIM p AS TMenuItem PTR = aMenu->items
    WHILE p
        DIM following AS TMenuItem PTR = p->next
        DisposeMenu(p->subMenu)
        DELETE p
        p = following
    WEND
    DELETE aMenu
END SUB

' The letter that chooses an item, in capitals: TMenuView's own HotKey
' finds an item by its key.
FUNCTION tvItemLetter (BYREF s AS STRING) AS STRING
    RETURN HotKey(s)
END FUNCTION

CONSTRUCTOR TMenuView ()
    BASE()
END CONSTRUCTOR

' A menu view sees keys before the focused view, and the broadcasts.
CONSTRUCTOR TMenuView (BYREF bounds AS TRect)
    BASE(bounds)
    options OR= ofPreProcess
    eventMask OR= evBroadcast
END CONSTRUCTOR

' The menu colours: normal, disabled, shortcut; selected normal, disabled,
' shortcut.
FUNCTION TMenuView.GetPalette () AS STRING
    RETURN CHR(2, 3, 4, 5, 6, 7)
END FUNCTION

' The current item's help context, else the menu's own.
FUNCTION TMenuView.GetHelpCtx () AS USHORT
    DIM c AS TMenuView PTR = @THIS
    WHILE c <> 0 ANDALSO (c->current = 0 ORELSE c->current->helpCtx = hcNoContext ORELSE _
                     c->current->name = "")
        c = c->parentMenu
    WEND
    IF c THEN RETURN c->current->helpCtx
    RETURN hcNoContext
END FUNCTION

' Whether this is the bar: one row high, its items side by side.
FUNCTION TMenuView.IsBar () AS BOOLEAN
    RETURN size.y = 1
END FUNCTION

' The menu bar a menu belongs to: the top of its parents.
FUNCTION TMenuView.TopMenu () AS TMenuView PTR
    DIM p AS TMenuView PTR = @THIS
    WHILE p->parentMenu
        p = p->parentMenu
    WEND
    RETURN p
END FUNCTION

' Where an item is in the menu: its cells in the bar, or its row inside a
' box's frame.
FUNCTION TMenuView.GetItemRect (item AS TMenuItem PTR) AS TRect
    DIM at AS LONG = 1
    DIM p AS TMenuItem PTR = menu->items
    WHILE p <> 0 ANDALSO p <> item
        IF IsBar() THEN
            IF p->name <> "" THEN at += CStrLen(p->name) + 2
        ELSE
            at += 1
        END IF
        p = p->next
    WEND
    IF IsBar() THEN RETURN TRect(at, 0, at + CStrLen(item->name) + 2, 1)
    RETURN TRect(2, at, size.x - 2, at + 1)
END FUNCTION

' The item a letter chooses: the first enabled one with it between tildes.
FUNCTION TMenuView.FindItem (ch AS STRING) AS TMenuItem PTR
    DIM upper AS STRING = UCASE(ch)
    DIM p AS TMenuItem PTR = menu->items
    WHILE p <> 0 ANDALSO upper <> ""
        IF p->name <> "" ANDALSO NOT p->disabled ANDALSO tvItemLetter(p->name) = upper THEN RETURN p
        p = p->next
    WEND
    RETURN 0
END FUNCTION

' The item, from p on and in the submenus, whose key a key is.
FUNCTION TMenuView.FindHotKey (p AS TMenuItem PTR, keyCode AS USHORT) AS TMenuItem PTR
    WHILE p
        IF p->subMenu THEN
            DIM found AS TMenuItem PTR = FindHotKey(p->subMenu->items, keyCode)
            IF found THEN RETURN found
        ELSEIF p->name <> "" ANDALSO NOT p->disabled ANDALSO p->keyCode <> 0 ANDALSO _
               p->keyCode = keyCode THEN
            RETURN p
        END IF
        p = p->next
    WEND
    RETURN 0
END FUNCTION

' The item of the menu, or of its submenus, whose key a key is.
FUNCTION TMenuView.HotKey (keyCode AS USHORT) AS TMenuItem PTR
    RETURN FindHotKey(menu->items, keyCode)
END FUNCTION

' Marks the items whose commands are disabled; TRUE if one changed.
FUNCTION TMenuView.UpdateMenu (aMenu AS TMenu PTR) AS BOOLEAN
    DIM changed AS BOOLEAN = FALSE
    IF aMenu = 0 THEN RETURN FALSE
    DIM p AS TMenuItem PTR = aMenu->items
    WHILE p
        IF p->subMenu THEN
            IF UpdateMenu(p->subMenu) THEN changed = TRUE
        ELSEIF p->name <> "" ANDALSO p->disabled = CommandEnabled(p->command) THEN
            p->disabled = NOT p->disabled
            changed     = TRUE
        END IF
        p = p->next
    WEND
    RETURN changed
END FUNCTION

' The colours of an item, by whether it is current and whether it is
' disabled: its text's and its shortcut's.
SUB TMenuView.ItemColors (item AS TMenuItem PTR, BYREF text AS TColorAttr, _
                          BYREF shortcut AS TColorAttr)
    DIM selected AS BOOLEAN = item = current
    DIM t AS LONG = IIF(selected, 4, 1)
    DIM k AS LONG = IIF(selected, 6, 3)
    IF item->disabled THEN
        t = IIF(selected, 5, 2)
        k = t
    END IF
    text     = GetColor(t)
    shortcut = GetColor(k)
END SUB

' Makes the item under the mouse the current one, or none.
SUB TMenuView.TrackMouse (BYREF r AS TMenuRun)
    DIM mouse AS TPoint = MakeLocal(r.event.mouse.where)
    current = menu->items
    WHILE current
        DIM rect AS TRect = GetItemRect(current)
        IF rect.Contains(mouse) THEN
            r.mouseActive = TRUE
            EXIT SUB
        END IF
        current = current->next
    WEND
END SUB

' Moves to the next or previous item that is no line, round the ends.
SUB TMenuView.TrackKey (forwards AS BOOLEAN)
    IF current = 0 THEN EXIT SUB
    DO
        IF forwards THEN
            current = IIF(current->next <> 0, current->next, menu->items)
        ELSE
            DIM p AS TMenuItem PTR = menu->items
            IF p = current THEN
                WHILE p->next
                    p = p->next
                WEND
            ELSE
                WHILE p->next <> current
                    p = p->next
                WEND
            END IF
            current = p
        END IF
    LOOP WHILE current->name = ""
END SUB

' Whether the mouse is on the bar's item this box opened from.
FUNCTION TMenuView.MouseInOwner (BYREF event AS TEvent) AS BOOLEAN
    IF parentMenu = 0 ORELSE parentMenu->current = 0 THEN RETURN FALSE
    IF NOT parentMenu->IsBar() THEN RETURN FALSE
    DIM rect AS TRect = parentMenu->GetItemRect(parentMenu->current)
    DIM mouse AS TPoint = parentMenu->MakeLocal(event.mouse.where)
    RETURN rect.Contains(mouse)
END FUNCTION

' Whether the mouse is in a menu this one opened from.
FUNCTION TMenuView.MouseInMenus (BYREF event AS TEvent) AS BOOLEAN
    DIM p AS TMenuView PTR = parentMenu
    WHILE p <> 0 ANDALSO NOT p->MouseInView(event.mouse.where)
        p = p->parentMenu
    WEND
    RETURN p <> 0
END FUNCTION

' The mouse in a running menu: pressing, letting go and dragging over the
' items choose them; outside the menus it goes back.
SUB TMenuView.RunMouse (BYREF r AS TMenuRun)
    DIM inside AS BOOLEAN = MouseInView(r.event.mouse.where) ORELSE MouseInOwner(r.event)
    IF r.event.what = evMouseDown THEN
        IF NOT inside THEN
            r.action = doReturn
            EXIT SUB
        END IF
        TrackMouse(r)
        IF IsBar() THEN r.autoSelect = TRUE
    ELSEIF r.event.what = evMouseUp THEN
        TrackMouse(r)
        IF MouseInOwner(r.event) THEN
            current = menu->default
        ELSEIF current <> 0 ANDALSO current->name <> "" THEN
            r.action = doSelect
        ELSEIF r.mouseActive THEN
            r.action = doReturn
        ELSE
            current = IIF(menu->default <> 0, menu->default, menu->items)
        END IF
    ELSEIF r.event.what = evMouseMove ANDALSO r.event.mouse.buttons <> 0 THEN
        TrackMouse(r)
        IF NOT inside ANDALSO MouseInMenus(r.event) THEN r.action = doReturn
    END IF
END SUB

' A letter, or ALT with one, in a running menu: the item it marks here is
' chosen; one of the bar's goes back to the bar; a hot key sends its
' command.
SUB TMenuView.RunLetter (BYREF r AS TMenuRun)
    DIM target AS TMenuView PTR = @THIS
    DIM key AS USHORT = r.event.keyDown.keyCode
    DIM ch AS STRING = IIF(r.event.keyDown.charCode <> 0, CHR(r.event.keyDown.charCode), "")
    IF GetAltChar(key) <> "" THEN
        ch     = GetAltChar(key)
        target = TopMenu()
    END IF

    DIM p AS TMenuItem PTR = target->FindItem(ch)
    IF p = 0 THEN
        p = TopMenu()->HotKey(key)
        IF p <> 0 ANDALSO CommandEnabled(p->command) THEN
            r.result = p->command
            r.action = doReturn
        END IF
    ELSEIF target = @THIS THEN
        IF IsBar() THEN r.autoSelect = TRUE
        r.action = doSelect
        current  = p
    ELSEIF parentMenu <> target ORELSE parentMenu->current <> p THEN
        r.action = doReturn
    END IF
END SUB

' A key in a running menu: the arrows move (LEFT and RIGHT in a box go
' back to the bar, which moves on), HOME and END go to the ends, RETURN
' chooses, ESC goes back; anything else is a letter.
SUB TMenuView.RunKey (BYREF r AS TMenuRun)
    SELECT CASE r.event.keyDown.keyCode
    CASE kbUp, kbDown
        IF NOT IsBar() THEN
            TrackKey(r.event.keyDown.keyCode = kbDown)
        ELSEIF r.event.keyDown.keyCode = kbDown THEN
            r.autoSelect = TRUE
        END IF
    CASE kbLeft, kbRight
        IF parentMenu = 0 THEN
            TrackKey(r.event.keyDown.keyCode = kbRight)
        ELSE
            r.action = doReturn
        END IF
    CASE kbHome, kbEnd
        IF NOT IsBar() THEN
            current = menu->items
            IF r.event.keyDown.keyCode = kbEnd THEN TrackKey(FALSE)
        END IF
    CASE kbEnter
        IF IsBar() THEN r.autoSelect = TRUE
        r.action = doSelect
    CASE kbEsc
        r.action = doReturn
        IF parentMenu = 0 ORELSE NOT parentMenu->IsBar() THEN ClearEvent(r.event)
    CASE ELSE
        RunLetter(r)
    END SELECT
END SUB

' Opens the current item's submenu in a box below it (from the bar) or
' beside it, and runs it.
SUB TMenuView.OpenSubMenu (BYREF r AS TMenuRun)
    IF r.event.what AND (evMouseDown OR evMouseMove) THEN PutEvent(r.event)
    DIM rect AS TRect = GetItemRect(current)
    DIM box AS TRect = TRect(rect.a.x + origin.x - IIF(IsBar(), 1, 0), rect.b.y + origin.y, _
                             owner->size.x, owner->size.y)
    DIM subView AS TMenuView PTR = NewSubView(box, current->subMenu, @THIS)
    r.result = owner->ExecView(subView)
    Destroy(subView)
END SUB

' A menu box for a submenu (TMenuView.newSubView).
FUNCTION TMenuView.NewSubView (BYREF bounds AS TRect, aMenu AS TMenu PTR, _
                               aParentMenu AS TMenuView PTR) AS TMenuView PTR
    RETURN NEW TMenuBox(bounds, aMenu, aParentMenu)
END FUNCTION

' Handles one event of a running menu.
SUB TMenuView.RunEvent (BYREF r AS TMenuRun)
    IF r.event.what AND evMouse THEN
        RunMouse(r)
    ELSEIF r.event.what = evKeyDown THEN
        RunKey(r)
    ELSEIF r.event.what = evCommand THEN
        IF r.event.message.command = cmMenu THEN
            r.autoSelect = FALSE
            IF parentMenu THEN r.action = doReturn
        ELSE
            r.action = doReturn
        END IF
    END IF
END SUB

' Runs the menu until an item is chosen or it is left; the command chosen,
' or 0.
FUNCTION TMenuView.Execute () AS USHORT
    DIM r AS TMenuRun
    current = menu->default
    DO
        r.action = doNothing
        GetEvent(r.event)
        RunEvent(r)
        DrawView()

        ' A submenu opens; a command is chosen.
        DIM choose AS BOOLEAN = r.action = doSelect ORELSE (r.action = doNothing ANDALSO r.autoSelect)
        IF choose ANDALSO current <> 0 THEN
            IF current->name <> "" ANDALSO current->subMenu <> 0 THEN
                OpenSubMenu(r)
            ELSEIF current->name <> "" ANDALSO r.action = doSelect THEN
                r.result = current->command
            END IF
        END IF
        IF r.result <> 0 ANDALSO CommandEnabled(r.result) THEN
            r.action = doReturn
            ClearEvent(r.event)
        ELSE
            r.result = 0
        END IF
    LOOP UNTIL r.action = doReturn

    ' What made a box go back may be for the menu it came from.
    IF r.event.what <> evNothing ANDALSO (parentMenu <> 0 ORELSE r.event.what = evCommand) THEN
        PutEvent(r.event)
    END IF
    IF current THEN
        menu->default = current
        current       = 0
    END IF
    RETURN r.result
END FUNCTION

' Runs the menu with the event that opened it, and sends the command
' chosen.
SUB TMenuView.SelectFrom (BYREF event AS TEvent)
    PutEvent(event)
    DIM command AS USHORT = owner->ExecView(@THIS)
    ClearEvent(event)
    IF command <> 0 ANDALSO CommandEnabled(command) THEN
        DIM c AS TEvent
        c.what            = evCommand
        c.message.command = command
        PutEvent(c)
    END IF
END SUB

' A click or ALT with an item's letter opens the menu, cmMenu (F10) too;
' an item's key sends its command; the items follow their commands being
' enabled.
SUB TMenuView.HandleEvent (BYREF event AS TEvent)
    IF menu = 0 THEN EXIT SUB
    IF event.what = evMouseDown ORELSE _
       (event.what = evCommand ANDALSO event.message.command = cmMenu) THEN
        SelectFrom(event)
    ELSEIF event.what = evKeyDown THEN
        DIM letter AS STRING = GetAltChar(event.keyDown.keyCode)
        IF letter <> "" ANDALSO FindItem(letter) <> 0 THEN
            SelectFrom(event)
            EXIT SUB
        END IF
        DIM p AS TMenuItem PTR = HotKey(event.keyDown.keyCode)
        IF p <> 0 ANDALSO CommandEnabled(p->command) THEN
            DIM c AS TEvent
            c.what            = evCommand
            c.message.command = p->command
            PutEvent(c)
            ClearEvent(event)
        END IF
    ELSEIF event.what = evBroadcast ANDALSO event.message.command = cmCommandSetChanged THEN
        IF UpdateMenu(menu) THEN DrawView()
    END IF
END SUB
