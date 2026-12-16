' Turbo Vision for SIXTYFOUR OS BASIC: TMenuBar, the menu across the top
' row, and TMenuBox, a menu in a framed box with a shadow that opens below
' the bar or beside another box (tvision.bi). Both draw their items in the
' menu colours: the current one in the selection colour, disabled ones
' greyed, the letters that choose them in the shortcut colour; a box shows
' each item's key at the right and a triangle for a submenu.

CONST tvSubMenuMark = 16 ' a triangle pointing right

CONSTRUCTOR TMenuBar ()
    BASE()
END CONSTRUCTOR

' A menu bar: one row, as wide as its owner grows. It frees its menu.
CONSTRUCTOR TMenuBar (BYREF bounds AS TRect, aMenu AS TMenu PTR)
    BASE(bounds)
    growMode = gfGrowHiX
    menu     = aMenu
END CONSTRUCTOR

' The items side by side, each with a space either side.
SUB TMenuBar.Draw ()
    DIM b AS TDrawBuffer
    DIM text AS TColorAttr
    DIM shortcut AS TColorAttr
    b.MoveChar(0, " ", GetColor(1), size.x)

    DIM x AS LONG = 1
    DIM p AS TMenuItem PTR = 0
    IF menu THEN p = menu->items
    WHILE p
        IF p->name <> "" THEN
            DIM length AS LONG = CStrLen(p->name)
            IF x + length < size.x THEN
                ItemColors(p, text, shortcut)
                b.MoveChar(x, " ", text, length + 2)
                b.MoveCStr(x + 1, p->name, text, shortcut)
            END IF
            x += length + 2
        END IF
        p = p->next
    WEND
    WriteLine(0, 0, size.x, 1, b)
END SUB

' Frees the menu.
SUB TMenuBar.ShutDown ()
    DisposeMenu(menu)
    menu = 0
    BASE.ShutDown()
END SUB

' The rectangle a box takes for a menu: as wide as its widest item with
' its key and the frame, a row per item and the frame; at the top left of
' an area, or moved up and left so that it fits in it.
FUNCTION tvMenuBoxRect (BYREF bounds AS TRect, aMenu AS TMenu PTR) AS TRect
    DIM w AS LONG = 10
    DIM h AS LONG = 2
    DIM p AS TMenuItem PTR = aMenu->items
    WHILE p
        IF p->name <> "" THEN
            DIM need AS LONG = CStrLen(p->name) + 6
            IF p->subMenu THEN
                need += 3
            ELSEIF p->param <> "" THEN
                need += CStrLen(p->param) + 2
            END IF
            IF need > w THEN w = need
        END IF
        h += 1
        p = p->next
    WEND

    DIM r AS TRect = bounds
    IF r.a.x + w < r.b.x THEN r.b.x = r.a.x + w ELSE r.a.x = r.b.x - w
    IF r.a.y + h < r.b.y THEN r.b.y = r.a.y + h ELSE r.a.y = r.b.y - h
    RETURN r
END FUNCTION

CONSTRUCTOR TMenuBox ()
    BASE()
END CONSTRUCTOR

' A menu box at the top left of an area, from where it opens to its
' owner's far corner. The menu stays the menu bar's.
CONSTRUCTOR TMenuBox (BYREF bounds AS TRect, aMenu AS TMenu PTR, aParentMenu AS TMenuView PTR)
    BASE(tvMenuBoxRect(bounds, aMenu))
    state OR= sfShadow
    menu       = aMenu
    parentMenu = aParentMenu
END CONSTRUCTOR

' Fills a buffer with one line of the box: its frame characters (left,
' middle, right) with a space outside them either side, or on the box's
' edge in a style that puts them there.
SUB TMenuBox.FrameLine (BYREF b AS TDrawBuffer, BYREF chars AS STRING, _
                        BYREF frame AS TColorAttr, BYREF fill AS TColorAttr)
    IF tvStyle.boxFrameEdge THEN
        b.MoveChar(0, MID(chars, 1, 1), frame, 1)
        b.MoveChar(1, MID(chars, 2, 1), fill, size.x - 2)
        b.MoveChar(size.x - 1, MID(chars, 3, 1), frame, 1)
        EXIT SUB
    END IF
    b.MoveChar(0, " ", frame, size.x)
    b.PutChar(1, MID(chars, 1, 1))
    b.MoveChar(2, MID(chars, 2, 1), fill, size.x - 4)
    b.PutChar(size.x - 2, MID(chars, 3, 1))
END SUB

' One item's row: its name, and its key or a submenu's triangle at the
' right; a line for a line.
SUB TMenuBox.DrawItem (BYREF b AS TDrawBuffer, item AS TMenuItem PTR)
    DIM normal AS TColorAttr = GetColor(1)
    IF item->name = "" THEN
        FrameLine(b, CHR(195, 196, 180), normal, normal)
        EXIT SUB
    END IF

    DIM text AS TColorAttr
    DIM shortcut AS TColorAttr
    ItemColors(item, text, shortcut)
    FrameLine(b, CHR(179, 32, 179), normal, text)
    b.MoveCStr(3, item->name, text, shortcut)
    IF item->subMenu THEN
        b.PutChar(size.x - 4, CHR(tvSubMenuMark))
    ELSEIF item->param <> "" THEN
        b.MoveStr(size.x - 3 - CStrLen(item->param), item->param, text)
    END IF
END SUB

' The frame, and the items one per row.
SUB TMenuBox.Draw ()
    DIM normal AS TColorAttr = GetColor(1)
    DIM b AS TDrawBuffer
    DIM y AS LONG = 0

    FrameLine(b, CHR(218, 196, 191), normal, normal)
    WriteLine(0, y, size.x, 1, b)
    y += 1
    DIM p AS TMenuItem PTR = menu->items
    WHILE p
        DrawItem(b, p)
        WriteLine(0, y, size.x, 1, b)
        y += 1
        p = p->next
    WEND
    FrameLine(b, CHR(192, 196, 217), normal, normal)
    WriteLine(0, y, size.x, 1, b)
END SUB
