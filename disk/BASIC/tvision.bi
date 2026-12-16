' Turbo Vision for SIXTYFOUR OS BASIC.
'
' Borland's Turbo Vision 2.0, the text-mode windows, menus and dialogs,
' written in BASIC with its names: TView, TGroup, TWindow, TApplication;
' evKeyDown, cmQuit, kbAltX. It runs on SIXTYFOUR OS in text mode, and
' under FreeBASIC on a PC in a window of 80 by 50 cells. Its look is
' Amiga Workbench 1.3's unless the program picks Turbo Vision's own with
' SetStyle(stClassic) before Init. docs/tvision-basic.md tells how to use it.
'
'     #include "tvision.bi"
'
'     TYPE TMyApp EXTENDS TApplication
'     END TYPE
'
'     DIM app AS TMyApp
'     app.Init()
'     deskTop->Insert(NEW TWindow(TRect(5, 3, 45, 15), "Hello", 1))
'     app.Run()
'     app.Done()

#ifndef __TVISION_BI__
#define __TVISION_BI__

#include once "dir.bi"
#include once "file.bi"

#include "TVISION/CONST.BI"
#include "TVISION/TYPES.BI"
#include "TVISION/GEOM.BI"
#include "TVISION/DRAWBUF.BI"
#include "TVISION/COLORS.BI"
#include "TVISION/SCREEN.BI"
#include "TVISION/VIEW.BI"
#include "TVISION/PLACE.BI"
#include "TVISION/ORDER.BI"
#include "TVISION/WRITE.BI"
#include "TVISION/GROUP.BI"
#include "TVISION/DESKTOP.BI"
#include "TVISION/FRAME.BI"
#include "TVISION/WINDOW.BI"
#include "TVISION/DIALOG.BI"
#include "TVISION/SCROLLBR.BI"
#include "TVISION/CLUSTER.BI"
#include "TVISION/INPUTLN.BI"
#include "TVISION/LISTVIEW.BI"
#include "TVISION/FILEDLG.BI"
#include "TVISION/EDITOR.BI"
#include "TVISION/EDKEYS.BI"
#include "TVISION/EDFILE.BI"
#include "TVISION/MENU.BI"
#include "TVISION/MENUBAR.BI"
#include "TVISION/STATUS.BI"
#include "TVISION/PROGRAM.BI"

#endif
