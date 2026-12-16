' Turbo Vision for SIXTYFOUR OS BASIC: the constants (tvision.bi).
' Their names and values are Turbo Vision 2.0's, as Borland's guides
' give them: sfVisible, ofSelectable, evKeyDown, cmQuit, kbAltX.

' View state flags (TView.state).
CONST sfVisible   = &H0001
CONST sfCursorVis = &H0002
CONST sfCursorIns = &H0004
CONST sfShadow    = &H0008
CONST sfActive    = &H0010
CONST sfSelected  = &H0020
CONST sfFocused   = &H0040
CONST sfDragging  = &H0080
CONST sfDisabled  = &H0100
CONST sfModal     = &H0200
CONST sfDefault   = &H0400
CONST sfExposed   = &H0800

' View option flags (TView.options).
CONST ofSelectable  = &H0001
CONST ofTopSelect   = &H0002
CONST ofFirstClick  = &H0004
CONST ofFramed      = &H0008
CONST ofPreProcess  = &H0010
CONST ofPostProcess = &H0020
CONST ofBuffered    = &H0040
CONST ofTileable    = &H0080
CONST ofCenterX     = &H0100
CONST ofCenterY     = &H0200
CONST ofCentered    = &H0300
CONST ofValidate    = &H0400

' How a view follows its owner's size (TView.growMode).
CONST gfGrowLoX = &H01
CONST gfGrowLoY = &H02
CONST gfGrowHiX = &H04
CONST gfGrowHiY = &H08
CONST gfGrowAll = &H0F
CONST gfGrowRel = &H10

' How a view may be dragged (TView.dragMode).
CONST dmDragMove = &H01
CONST dmDragGrow = &H02
CONST dmLimitLoX = &H10
CONST dmLimitLoY = &H20
CONST dmLimitHiX = &H40
CONST dmLimitHiY = &H80
CONST dmLimitAll = &HF0

' Event kinds (TEvent.what).
CONST evNothing   = &H0000
CONST evMouseDown = &H0001
CONST evMouseUp   = &H0002
CONST evMouseMove = &H0004
CONST evMouseAuto = &H0008
CONST evMouse     = &H000F
CONST evKeyDown   = &H0010
CONST evKeyboard  = &H0010
CONST evCommand   = &H0100
CONST evBroadcast = &H0200
CONST evMessage   = &HFF00

' Mouse buttons (TEvent.mouse.buttons).
CONST mbLeftButton  = &H01
CONST mbRightButton = &H02

' The shift keys held with a key (TEvent.keyDown.shiftState).
CONST kbShift = &H03

' Standard commands. Commands 0 to 255 can be disabled; a program's own
' start at 100 (those it may disable) or at 1000 (those always enabled).
CONST cmValid   = 0
CONST cmQuit    = 1
CONST cmError   = 2
CONST cmMenu    = 3
CONST cmClose   = 4
CONST cmZoom    = 5
CONST cmResize  = 6
CONST cmNext    = 7
CONST cmPrev    = 8
CONST cmHelp    = 9
CONST cmOK      = 10
CONST cmCancel  = 11
CONST cmYes     = 12
CONST cmNo      = 13
CONST cmDefault = 14
CONST cmCut     = 20
CONST cmCopy    = 21
CONST cmPaste   = 22
CONST cmUndo    = 23
CONST cmClear   = 24
CONST cmTile    = 25
CONST cmCascade = 26

' Broadcasts.
CONST cmReceivedFocus     = 50
CONST cmReleasedFocus     = 51
CONST cmCommandSetChanged = 52
CONST cmScrollBarChanged  = 53
CONST cmScrollBarClicked  = 54
CONST cmSelectWindowNum   = 55
CONST cmListItemSelected  = 56
CONST cmRecordHistory     = 60
CONST cmGrabDefault       = 61
CONST cmReleaseDefault    = 62

' Help contexts the library itself uses.
CONST hcNoContext = 0
CONST hcDragging  = 1

' Group phases (TGroup.phase) and the ways TGroup.SetCurrent selects.
CONST phFocused     = 0
CONST phPreProcess  = 1
CONST phPostProcess = 2

CONST normalSelect = 0
CONST enterSelect  = 1
CONST leaveSelect  = 2

' What a window lets the user do (TWindow.flags), its colours
' (TWindow.palette), and the number of a window without one.
CONST wfMove  = &H01
CONST wfGrow  = &H02
CONST wfClose = &H04
CONST wfZoom  = &H08

CONST wpBlueWindow = 0
CONST wpCyanWindow = 1
CONST wpGrayWindow = 2

CONST wnNoNumber = 0

' Buttons (TButton.flags): the default one, its title at the left, its
' command broadcast to its dialog instead of sent, the focus taken when
' clicked.
CONST bfNormal    = &H00
CONST bfDefault   = &H01
CONST bfLeftJust  = &H02
CONST bfBroadcast = &H04
CONST bfGrabFocus = &H08

' Scroll bars TWindow.StandardScrollBar makes: along the bottom or down
' the right side, and taking the keys the focused view leaves.
CONST sbHorizontal     = &H0000
CONST sbVertical       = &H0001
CONST sbHandleKeyboard = &H0002

' Message boxes (MessageBox): the title, and the buttons.
CONST mfWarning      = &H0000
CONST mfError        = &H0001
CONST mfInformation  = &H0002
CONST mfConfirmation = &H0003
CONST mfYesButton    = &H0100
CONST mfNoButton     = &H0200
CONST mfOKButton     = &H0400
CONST mfCancelButton = &H0800
CONST mfYesNoCancel  = mfYesButton OR mfNoButton OR mfCancelButton
CONST mfOKCancel     = mfOKButton OR mfCancelButton

' A file dialog's buttons (TFileDialog's options), and its commands: the
' button chosen ends the dialog with its command; cmFileFocused and
' cmFileDoubleClicked are its file list's broadcasts.
CONST fdOKButton      = &H0001
CONST fdOpenButton    = &H0002
CONST fdReplaceButton = &H0004
CONST fdClearButton   = &H0008
CONST fdHelpButton    = &H0010
CONST fdNoLoadDir     = &H0100

CONST cmFileOpen          = 1001
CONST cmFileReplace       = 1002
CONST cmFileClear         = 1003
CONST cmFileInit          = 1004
CONST cmFileFocused       = 102
CONST cmFileDoubleClicked = 103

' The editor's commands: saving, searching (Turbo Vision's numbers),
' Select all (SIXTYFOUR's, as the C library's), and the broadcast that a
' file editor's name changed.
CONST cmSave        = 80
CONST cmSaveAs      = 81
CONST cmFind        = 82
CONST cmReplace     = 83
CONST cmSearchAgain = 84
CONST cmSelectAll   = 85
CONST cmUpdateTitle = 523

' What the editor asks its editorDialog (TEditor.editorDialog), and the
' search options (TEditor.editorFlags).
CONST edOutOfMemory   = 0
CONST edReadError     = 1
CONST edWriteError    = 2
CONST edCreateError   = 3
CONST edSaveModify    = 4
CONST edSaveUntitled  = 5
CONST edSaveAs        = 6
CONST edFind          = 7
CONST edSearchFailed  = 8
CONST edReplace       = 9
CONST edReplacePrompt = 10

CONST efCaseSensitive   = &H0001
CONST efWholeWordsOnly  = &H0002
CONST efPromptOnReplace = &H0004
CONST efReplaceAll      = &H0008
CONST efDoReplace       = &H0010

CONST maxFindStrLen    = 80
CONST maxReplaceStrLen = 80

' The widest view a draw buffer holds.
CONST maxViewWidth = 512

' Keys (TEvent.keyDown.keyCode). A character is its code (kbEnter is 13);
' any other key is its scan code times 256, as FreeBASIC's INKEY gives it
' after CHR(255) and as Turbo Vision numbers it: kbAltX is &H2D00.
CONST kbBack     = &H08
CONST kbTab      = &H09
CONST kbEnter    = &H0D
CONST kbEsc      = &H1B
CONST kbShiftTab = &H0F00
CONST kbCtrlA    = &H01
CONST kbCtrlB    = &H02
CONST kbCtrlC    = &H03
CONST kbCtrlD    = &H04
CONST kbCtrlE    = &H05
CONST kbCtrlF    = &H06
CONST kbCtrlG    = &H07
CONST kbCtrlH    = &H08
CONST kbCtrlI    = &H09
CONST kbCtrlJ    = &H0A
CONST kbCtrlK    = &H0B
CONST kbCtrlL    = &H0C
CONST kbCtrlM    = &H0D
CONST kbCtrlN    = &H0E
CONST kbCtrlO    = &H0F
CONST kbCtrlP    = &H10
CONST kbCtrlQ    = &H11
CONST kbCtrlR    = &H12
CONST kbCtrlS    = &H13
CONST kbCtrlT    = &H14
CONST kbCtrlU    = &H15
CONST kbCtrlV    = &H16
CONST kbCtrlW    = &H17
CONST kbCtrlX    = &H18
CONST kbCtrlY    = &H19
CONST kbCtrlZ    = &H1A
CONST kbHome     = &H4700
CONST kbUp       = &H4800
CONST kbPgUp     = &H4900
CONST kbLeft     = &H4B00
CONST kbRight    = &H4D00
CONST kbEnd      = &H4F00
CONST kbDown     = &H5000
CONST kbPgDn     = &H5100
CONST kbIns      = &H5200
CONST kbDel      = &H5300
CONST kbF1       = &H3B00
CONST kbF2       = &H3C00
CONST kbF3       = &H3D00
CONST kbF4       = &H3E00
CONST kbF5       = &H3F00
CONST kbF6       = &H4000
CONST kbF7       = &H4100
CONST kbF8       = &H4200
CONST kbF9       = &H4300
CONST kbF10      = &H4400
CONST kbShiftF6  = &H5900
CONST kbCtrlF5   = &H6200
CONST kbAltF3    = &H6A00

CONST kbAltQ = &H1000
CONST kbAltW = &H1100
CONST kbAltE = &H1200
CONST kbAltR = &H1300
CONST kbAltT = &H1400
CONST kbAltY = &H1500
CONST kbAltU = &H1600
CONST kbAltI = &H1700
CONST kbAltO = &H1800
CONST kbAltP = &H1900
CONST kbAltA = &H1E00
CONST kbAltS = &H1F00
CONST kbAltD = &H2000
CONST kbAltF = &H2100
CONST kbAltG = &H2200
CONST kbAltH = &H2300
CONST kbAltJ = &H2400
CONST kbAltK = &H2500
CONST kbAltL = &H2600
CONST kbAltZ = &H2C00
CONST kbAltX = &H2D00
CONST kbAltC = &H2E00
CONST kbAltV = &H2F00
CONST kbAltB = &H3000
CONST kbAltN = &H3100
CONST kbAltM = &H3200
CONST kbAlt1 = &H7800
CONST kbAlt2 = &H7900
CONST kbAlt3 = &H7A00
CONST kbAlt4 = &H7B00
CONST kbAlt5 = &H7C00
CONST kbAlt6 = &H7D00
CONST kbAlt7 = &H7E00
CONST kbAlt8 = &H7F00
CONST kbAlt9 = &H8000
CONST kbAlt0 = &H8100
