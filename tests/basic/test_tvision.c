/*
 * Tests of Turbo Vision in BASIC (disk/BASIC/tvision.bi): TVDEMO.BAS and
 * the small TVHELLO.BAS run with keys and the mouse, their screens checked
 * in snapshots of text memory (machine.h's pseudo-keys), and the library's
 * parts called by a program of their own.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test.h"
#include "machine.h"
#include "shared/keys.h"

#define COLS     80
#define ROWS     25
#define SNAPSHOT (ROWS * (COLS + 1) + 1) /* one snapshot's text, its empty line included */

/* The Workbench theme's colours, and the classic theme's (VGA). */
#define WB_BLUE      0x0055AA
#define WB_WHITE     0xFFFFFF
#define WB_ORANGE    0xFF8800
#define WB_GHOST     0x8CA8D0
#define VGA_BLUE     0x0000AA
#define VGA_GREY     0xAAAAAA
#define VGA_DARKGREY 0x555555

/* A key list's end, and a mouse event's pseudo-keys: the mouse put at a
 * cell with the button up, pressed there, moved, let go. */
#define END            0
#define PRESS(x, y)    MACHINE_KEY_MOUSE(x, y, 0), MACHINE_KEY_MOUSE(x, y, 1)
#define RELEASE(x, y)  MACHINE_KEY_MOUSE(x, y, 1), MACHINE_KEY_MOUSE(x, y, 0)
#define CLICK(x, y)    PRESS(x, y), MACHINE_KEY_MOUSE(x, y, 0)
#define SNAP           MACHINE_KEY_SNAPSHOT

/**
 * Reads a file of the disk.
 *
 * @param folder  the host folder the disk is made from
 * @param name    the file
 * @return        its text, to free; NULL if it cannot be read
 */
static char *read_disk_file(const char *folder, const char *name) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", folder, name);
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("  cannot open %s\n", path);
        return NULL;
    }

    fseek(f, 0, SEEK_END);
    long  size = ftell(f);
    char *text = malloc((size_t)size + 1);
    fseek(f, 0, SEEK_SET);
    size_t got = fread(text, 1, (size_t)size, f);
    text[got]  = 0;
    fclose(f);
    return text;
}

/**
 * Runs a program of the disk with keys typed, ending with ALT+X.
 *
 * @param folder   the disk's folder
 * @param program  the program's file
 * @param keys     the keys and pseudo-keys, ending with END
 * @return         true if it ran without an error
 */
static bool run_program(const char *folder, const char *program, const int *keys) {
    char *text = read_disk_file(folder, program);
    if (!text) {
        return false;
    }

    interpreter_reset();
    for (const int *k = keys; *k != END; k++) {
        machine_add_key(*k);
    }
    machine_add_key(KEY_ALT('X'));
    bool ok = interpreter_runs(program, text);
    free(text);
    return ok;
}

/**
 * Runs TVDEMO.BAS with keys typed, ending with ALT+X.
 *
 * @param folder  the disk's folder
 * @param keys    the keys and pseudo-keys, ending with END
 * @return        true if it ran without an error
 */
static bool run_demo(const char *folder, const int *keys) {
    return run_program(folder, "TVDEMO.BAS", keys);
}

/**
 * A row of a snapshot of text memory, as text (other characters as #).
 *
 * @param n    which snapshot, from 0
 * @param row  the row
 * @return     the row's 80 characters, in a buffer of its own
 */
static const char *snap_row(int n, int row) {
    static char line[COLS + 1];
    const char *all = machine_snapshots();
    if (strlen(all) < (size_t)(n + 1) * SNAPSHOT - 1) {
        return "";
    }
    memcpy(line, all + n * SNAPSHOT + row * (COLS + 1), COLS);
    line[COLS] = 0;
    return line;
}

/**
 * Whether a snapshot shows a text anywhere.
 *
 * @param n     which snapshot, from 0
 * @param text  the text
 * @return      true if it does
 */
static bool snap_shows(int n, const char *text) {
    for (int row = 0; row < ROWS; row++) {
        if (strstr(snap_row(n, row), text)) {
            return true;
        }
    }
    return false;
}

/**
 * Whether a row of a snapshot has a text at a column.
 *
 * @param n     which snapshot, from 0
 * @param col   the column
 * @param row   the row
 * @param text  the text
 * @return      true if it has
 */
static bool snap_at(int n, int col, int row, const char *text) {
    const char *line = snap_row(n, row);
    bool        ok   = strlen(line) == COLS && strncmp(line + col, text, strlen(text)) == 0;
    if (!ok) {
        printf("  snapshot %d row %d: wanted [%s] at %d in [%s]\n", n, row, text, col, line);
    }
    return ok;
}

/**
 * The demo starts with three windows, the third selected with its icons,
 * and puts the screen back when ALT+X ends it.
 *
 * @param folder  the disk's folder
 */
static void test_start(const char *folder) {
    static const int keys[] = { SNAP, END };
    CHECK(run_demo(folder, keys));
    CHECK(snap_at(0, 2, 2, "############## Window 1 #######1######"));
    CHECK(snap_at(0, 6, 4, "############## Window 2 #######2######"));
    CHECK(snap_at(0, 10, 6, "##[#]######### Window 3 #######3#[#]##"));
    CHECK(snap_at(0, 10, 7, "# Turbo Vision in BASIC.             #"));
    CHECK(snap_at(0, 10, 16, "######################################"));

    /* The text memory the program found is back: all spaces. */
    const char *text = machine_text();
    CHECK(strspn(text, " \n") == strlen(text));
}

/**
 * The window keys: F6 the next window, F7 the one before, F3 closes, F5
 * zooms, F4 opens one more, ALT with a number selects that window.
 *
 * @param folder  the disk's folder
 */
static void test_window_keys(const char *folder) {
    static const int keys[] = { KEY_F(6),      SNAP,    KEY_F(7), SNAP,     KEY_F(3),
                                SNAP,          KEY_F(5), SNAP,    KEY_F(5), KEY_F(4),
                                SNAP,          KEY_ALT('1'), SNAP, END };
    CHECK(run_demo(folder, keys));
    CHECK(snap_at(0, 2, 2, "##[#]######### Window 1 #######1#[#]##"));
    CHECK(snap_at(1, 10, 6, "##[#]######### Window 3 #######3#[#]##"));

    /* Closed, zoomed to the desktop's size, and back with one more. */
    CHECK(!snap_shows(2, "Window 3"));
    CHECK(snap_at(2, 6, 4, "##[#]######### Window 2 #######2#[#]##"));
    CHECK(snap_at(3, 0, 1, "##[#]####"));
    CHECK(snap_at(3, 74, 1, "#[#]##"));
    CHECK(snap_at(3, 0, 23, "################################################################"));
    CHECK(snap_shows(4, "##[#]######### Window 4 #######4#[#]##"));
    CHECK(snap_at(5, 2, 2, "##[#]######### Window 1 #######1#[#]##"));
}

/**
 * F8 moves the window with the arrows: ENTER keeps the place, ESC puts it
 * back.
 *
 * @param folder  the disk's folder
 */
static void test_key_move(const char *folder) {
    static const int keys[] = { KEY_F(8), KEY_RIGHT, KEY_RIGHT, KEY_DOWN, KEY_RETURN, SNAP,
                                KEY_F(8), KEY_LEFT,  KEY_UP,    KEY_CLEAR, SNAP,      END };
    CHECK(run_demo(folder, keys));
    CHECK(snap_at(0, 12, 7, "##[#]######### Window 3 #######3#[#]##"));
    CHECK(snap_at(1, 12, 7, "##[#]######### Window 3 #######3#[#]##"));
}

/**
 * The mouse: a click selects a window, the top line drags it, the corner
 * sizes it, the zoom box zooms and the close box closes it.
 *
 * @param folder  the disk's folder
 */
static void test_mouse(const char *folder) {
    static const int keys[] = { PRESS(30, 6),     RELEASE(40, 10), SNAP,          PRESS(57, 20),
                                RELEASE(65, 22),  SNAP,            CLICK(62, 10), SNAP,
                                CLICK(77, 1),     CLICK(23, 10),   SNAP,          CLICK(5, 3),
                                SNAP,             END };
    CHECK(run_demo(folder, keys));

    /* Window 3 10 right and 4 down; then larger. */
    CHECK(snap_at(0, 20, 10, "##[#]######### Window 3 #######3#[#]##"));
    CHECK(snap_at(1, 20, 10, "##[#]############# Window 3 ###########3#[#]##"));
    CHECK(snap_at(1, 20, 22, "##############################################"));

    /* Zoomed with its box, back, and closed with its box; a click on a
     * window behind selects it. */
    CHECK(snap_at(2, 0, 1, "##[#]####"));
    CHECK(!snap_shows(3, "Window 3"));
    CHECK(snap_at(3, 6, 4, "##[#]######### Window 2 #######2#[#]##"));
    CHECK(snap_at(4, 2, 2, "##[#]######### Window 1 #######1#[#]##"));
}

/**
 * The colours: the Workbench theme by default, the classic one after
 * ALT+S, with the classic look's desktop pattern and drop shadows.
 *
 * @param folder  the disk's folder
 */
static void test_styles(const char *folder) {
    static const int keys[] = { SNAP, END };
    CHECK(run_demo(folder, keys));
    screen_cell_t desk = machine_snapshot_cell(0, 1);
    CHECK(desk.ch == ' ' && desk.fg == WB_WHITE && desk.bg == WB_BLUE);
    screen_cell_t close = machine_snapshot_cell(13, 6);
    CHECK(close.ch == 0xFE && close.fg == WB_ORANGE && close.bg == WB_BLUE);
    screen_cell_t frame = machine_snapshot_cell(10, 6);
    CHECK(frame.ch == 0xC9 && frame.fg == WB_WHITE && frame.bg == WB_BLUE);
    CHECK(machine_snapshot_cell(2, 2).ch == 0xDA); /* a window not selected: single lines */

    static const int classic[] = { KEY_ALT('S'), SNAP, END };
    CHECK(run_demo(folder, classic));
    desk = machine_snapshot_cell(0, 1);
    CHECK(desk.ch == 0xB0 && desk.fg == VGA_BLUE && desk.bg == VGA_GREY);
    frame = machine_snapshot_cell(10, 6);
    CHECK(frame.ch == 0xC9 && frame.fg == WB_WHITE && frame.bg == VGA_BLUE);

    /* Window 3's shadow: two columns right of it, a row below. */
    screen_cell_t shade = machine_snapshot_cell(48, 7);
    CHECK(shade.ch == 0xB0 && shade.fg == VGA_DARKGREY && shade.bg == 0);
    CHECK(machine_snapshot_cell(48, 6).bg == VGA_GREY);
    CHECK(machine_snapshot_cell(20, 17).bg == 0);
}

/**
 * The menu bar and the status line: ALT with a menu's letter opens it, ESC
 * closes it; F10 runs the bar, whose arrows move and open a menu, RETURN
 * chooses, a submenu opens beside its item; an item whose command is
 * disabled is ghosted.
 *
 * @param folder  the disk's folder
 */
static void test_menus(const char *folder) {
    static const int keys[] = { SNAP,       KEY_ALT('W'), SNAP,      KEY_CLEAR, SNAP,
                                KEY_F(10),  KEY_LEFT,     KEY_LEFT,  KEY_LEFT,  KEY_DOWN,
                                'w',        SNAP,         KEY_F(10), KEY_RIGHT, KEY_RIGHT,
                                KEY_RIGHT,  KEY_RIGHT,    KEY_DOWN,  KEY_RETURN, SNAP,
                                KEY_DOWN,   KEY_RETURN,   SNAP,      END };
    CHECK(run_demo(folder, keys));
    CHECK(snap_at(0, 0, 0, "  File  Edit  Search  Window  Options   "));
    CHECK(snap_at(0, 0, 24, " Alt+X Exit  F4 New  F5 Zoom  F6 Next  F10 Menu   "));

    /* The Window menu, below its name; gone again after ESC. */
    CHECK(snap_at(1, 20, 1, "###################"));
    CHECK(snap_at(1, 20, 2, "#  Size/Move  F8  #"));
    CHECK(snap_at(1, 20, 6, "#  Close      F3  #"));
    CHECK(!snap_shows(2, "Size/Move"));

    /* F10, LEFT from Window to File, DOWN opens it: New window, by its
     * letter. */
    CHECK(snap_shows(3, "Window 4"));

    /* Options, Style beside it, and Turbo Vision's look chosen. */
    CHECK(snap_at(4, 30, 4, "#  Workbench 1.3  #"));
    CHECK(snap_at(4, 30, 5, "#  Turbo Vision   #"));
    CHECK(machine_snapshot_cell(0, 1).ch == 0xB0);
}

/**
 * The mouse on the menu bar and the status line: a click on a menu's name
 * opens it and one on an item chooses it; a click on a key of the status
 * line sends its command. With no window, the window commands' items are
 * ghosted.
 *
 * @param folder  the disk's folder
 */
static void test_menu_mouse(const char *folder) {
    static const int keys[] = { CLICK(23, 0), SNAP,     CLICK(23, 3), SNAP,     CLICK(14, 24),
                                SNAP,        KEY_F(3),   KEY_F(3),    KEY_F(3),  KEY_F(3),
                                KEY_ALT('W'), SNAP,      KEY_CLEAR,   END };
    CHECK(run_demo(folder, keys));
    CHECK(snap_at(0, 20, 3, "#  Zoom       F5  #"));
    CHECK(snap_at(1, 0, 1, "##[#]####"));
    CHECK(snap_shows(2, "Window 4"));

    /* All four closed: Next is ghosted, in the menu's colours (Zoom, the
     * item chosen last, is current, in the selection's). */
    CHECK(!snap_shows(3, "Window 1") && !snap_shows(3, "Window 4"));
    screen_cell_t next = machine_snapshot_cell(23, 4);
    CHECK(next.ch == 'N' && next.fg == WB_GHOST && next.bg == WB_WHITE);
}

/**
 * Dialogs: File, About opens a grey dialog in the middle with its text
 * centred and an OK button that RETURN presses; File, Close all asks in a
 * message box, where N answers No and RETURN the default, Yes. A click on
 * a button presses it, ESC cancels.
 *
 * @param folder  the disk's folder
 */
static void test_dialogs(const char *folder) {
    static const int keys[] = { KEY_ALT('F'), 'b',  SNAP,         KEY_RETURN, SNAP,
                                KEY_ALT('F'), 'c',  'n',          SNAP,       KEY_ALT('F'),
                                'b',          CLICK(38, 14),      KEY_ALT('F'), 'c',
                                KEY_CLEAR,    SNAP, KEY_ALT('F'), 'c',        KEY_RETURN,
                                SNAP,         END };
    CHECK(run_demo(folder, keys));
    CHECK(snap_at(0, 20, 7, "##[#]########### About #################"));
    CHECK(snap_at(0, 20, 9, "#        Turbo Vision in BASIC         #"));
    CHECK(snap_at(0, 20, 14, "#              ##  OK  ##              #"));
    CHECK(!snap_shows(1, "About"));

    /* No, and cancelled after a click on OK: the windows stay. */
    CHECK(snap_shows(2, "Window 3") && !snap_shows(2, "Confirm"));
    CHECK(snap_shows(3, "Window 3") && !snap_shows(3, "About") && !snap_shows(3, "Confirm"));

    /* Yes: all closed. */
    CHECK(!snap_shows(4, "Window 1") && !snap_shows(4, "Window 3"));
}

/**
 * Options, Controls: a dialog with an input line, check boxes, radio
 * buttons and a list, each with a label. The labels' letters focus their
 * controls, typing replaces the selected text, ALT with an item's letter
 * presses it, the arrows move in the list; OK shows the data in a message
 * box, and the dialog shows it again when it opens next.
 *
 * @param folder  the disk's folder
 */
static void test_controls(const char *folder) {
    static const int keys[] = { KEY_ALT('O'), 'c',          SNAP,         KEY_ALT('N'),
                                'H',          'i',          KEY_ALT('B'), KEY_ALT('U'),
                                KEY_ALT('R'), KEY_ALT('F'), KEY_DOWN,     KEY_DOWN,
                                KEY_RETURN,   SNAP,         KEY_RETURN,   KEY_ALT('O'),
                                'c',          SNAP,         KEY_CLEAR,    END };
    CHECK(run_demo(folder, keys));
    CHECK(snap_at(0, 14, 6, "#  Name                              Fruit         #"));
    CHECK(snap_at(0, 14, 7, "#   SIXTYFOUR                         Apple"));
    CHECK(snap_at(0, 14, 10, "#   [ ] Bold          (#) Left        Date"));
    CHECK(snap_at(0, 14, 12, "#   [ ] Underline     ( ) Right       Fig"));
    CHECK(snap_at(0, 14, 17, "#             #   OK   #   # Cancel #"));

    /* Bold and Underline (5), Right (2), Cherry. */
    CHECK(snap_shows(1, "  Hi  "));
    CHECK(snap_shows(1, "Style 5, align 2"));
    CHECK(snap_shows(1, "Cherry"));

    /* Opened again: as it was left. */
    CHECK(snap_at(2, 14, 7, "#   Hi  "));
    CHECK(snap_at(2, 14, 10, "#   [X] Bold          ( ) Left"));
    CHECK(snap_at(2, 14, 12, "#   [X] Underline     (#) Right"));
}

/**
 * The list with PGDN and the scroll bar: PGDN moves the focus a page on
 * and scrolls; a click on the bar's down arrow moves it one more.
 *
 * @param folder  the disk's folder
 */
static void test_list_scroll(const char *folder) {
    static const int keys[] = { KEY_ALT('O'), 'c',  KEY_ALT('F'), KEY_PAGE_DOWN, SNAP,
                                CLICK(62, 15), SNAP, KEY_CLEAR,   END };
    CHECK(run_demo(folder, keys));
    CHECK(snap_at(0, 52, 7, "Banana"));
    CHECK(snap_at(0, 52, 15, "Mango"));
    CHECK(snap_at(1, 52, 7, "Cherry"));
    CHECK(snap_at(1, 52, 15, "Orange"));
}

/**
 * File, Open: the file dialog lists the directory's directories, the
 * files the wildcard matches and the drives. Moving in the list puts the
 * entry in the name line and the pane; a directory typed is gone to, a
 * wildcard lists its files, "#9" goes to that drive; a name without an
 * extension takes the wildcard's, and the demo opens the file chosen in an
 * editor.
 *
 * @param folder  the disk's folder
 */
static void test_file_dialog(const char *folder) {
    static const int keys[] = { KEY_ALT('F'), 'o', KEY_TAB, KEY_DOWN, SNAP, KEY_RETURN, SNAP,
                                KEY_ALT('N'), '*', '.', 'T', 'X', 'T', KEY_RETURN, SNAP,
                                KEY_ALT('N'), '#', '9', KEY_RETURN, SNAP, KEY_ALT('N'), 'N',
                                'E', 'W', KEY_RETURN, SNAP, END };
    CHECK(run_demo(folder, keys));
    CHECK(snap_at(0, 15, 3, "##[#]############# Open a File ##################"));
    CHECK(snap_at(0, 15, 6, "#   GAMES/                         #  Open   #  #"));
    CHECK(snap_at(0, 15, 9, "#   BASIC/        # LOOP.BAS       # Cancel  #  #"));
    CHECK(snap_at(0, 15, 15, "#   GUESS.BAS     # #8 "));
    CHECK(snap_at(0, 15, 19, "# #8 /*.BAS "));
    CHECK(snap_at(0, 15, 20, "# GAMES/  Directory "));

    /* GAMES: up and its program. */
    CHECK(snap_at(1, 15, 9, "#   ../           #"));
    CHECK(snap_at(1, 15, 10, "#   MAZE.BAS      #"));
    CHECK(snap_at(1, 15, 19, "# #8 /GAMES/*.BAS "));
    CHECK(snap_at(2, 15, 10, "#   #8            #"));
    CHECK(snap_at(2, 15, 19, "# #8 /GAMES/*.TXT "));

    /* Drive 9, in its current directory; then a file there. */
    CHECK(snap_at(3, 15, 19, "# #9 /*.TXT "));
    CHECK(snap_at(3, 15, 10, "#   GAMES/        #"));
    CHECK(snap_shows(4, " /NEW.TXT "));
}

/* A file dialog's own work, called by a program: its paths, a name's
 * extension, and the drive put back when it is cancelled. */
static const char file_program[] =
    "#include \"tvision.bi\"\n"
    "DIM app AS TApplication\n"
    "app.Init()\n"
    "DIM fd AS TFileDialog PTR = NEW TFileDialog(\"*.TXT\", \"T\", \"X\", fdOpenButton, 0)\n"
    "PRINT fd->directory & \"|\" & fd->FExpand(\"GAMES/../A/./B\") & \"|\" "
    "& fd->FExpand(\"/X/..\") & \"|\" & fd->FExpand(\"..\") & \"|\" & fd->FExpand(\"A/\")\n"
    "PRINT fd->WithExtension(\"/N\") & \"|\" & fd->WithExtension(\"/N.B\") & \"|\" "
    "& fd->fileName->data\n"
    "FOR i AS LONG = 0 TO fd->fileList->count - 1\n"
    "    PRINT fd->fileList->GetText(i, 99); \" \";\n"
    "NEXT\n"
    "PRINT\n"
    "PRINT fd->OpenName(\"games/../games\"); \" \" & fd->directory\n"
    "PRINT fd->OpenName(\"#9\"); fd->drive; SixtyFour.Device()\n"
    "PRINT fd->OpenName(\"NOPE/\"); \" \" & fd->infoPane->errorText\n"
    "Destroy(fd)\n"
    "PRINT SixtyFour.Device()\n"
    "app.Done()\n";

/**
 * A file dialog's own work, called by a program of its own: its paths
 * from its directory, ".." at the top staying there, and a directory
 * as the disk spells it; the wildcard's
 * extension for a name without one; the entries; a drive gone to, and
 * the program's put back once it is done without a file chosen.
 */
static void test_file_parts(void) {
    interpreter_reset();
    CHECK(interpreter_runs("files", file_program));
    const char *out    = machine_output();
    const char *wanted = "/|/A/B|/|/|/A/\n/N.TXT|/N.B|X\n"
                         "BASIC/ GAMES/ README.TXT SCORES.TXT #8 #9 \n"
                         "false /GAMES/\nfalse 9 9\nfalse No such directory\n 8\n";
    if (!strstr(out, wanted)) {
        printf("  files: wanted [%s] in [%s]\n", wanted, out);
        CHECK(false);
    }
}

/**
 * File, New: an editor window, Untitled; typing with auto indent, the
 * indicator; SHIFT and the arrows select, CTRL+C copies, CTRL+V pastes,
 * CTRL+Z takes the paste back; CTRL+F asks what to find and selects it.
 * Quitting asks to save the untitled text: No. The mouse is let go first:
 * held down, a click in the editor would select until it is let go.
 *
 * @param folder  the disk's folder
 */
static void test_editor(const char *folder) {
    static const int keys[] = { MACHINE_KEY_MOUSE(0, 0, 0), KEY_ALT('F'), 'n', 'H', 'e', 'l',
                                'l', 'o', KEY_RETURN, ' ',
                                ' ', 'W', 'o', 'r', 'l', 'd', SNAP, KEY_UP,
                                KEY_SHIFT(KEY_LEFT), KEY_SHIFT(KEY_LEFT), KEY_CTRL('C'),
                                KEY_DOWN, KEY_CTRL('V'), SNAP, KEY_CTRL('Z'), SNAP,
                                KEY_CTRL('F'), 'o', 'r', 'l', SNAP, KEY_RETURN, SNAP,
                                KEY_ALT('X'), SNAP, KEY_ALT('N'), END };
    CHECK(run_demo(folder, keys));
    CHECK(snap_shows(0, " Untitled "));
    CHECK(snap_at(0, 1, 2, "Hello "));
    CHECK(snap_at(0, 1, 3, "  World "));
    CHECK(snap_at(0, 8, 23, " 2:8 "));

    /* "lo" pasted after "  W", then taken back. */
    CHECK(snap_at(1, 1, 3, "  Wloorld "));
    CHECK(snap_at(1, 8, 23, " 2:6 "));
    CHECK(snap_at(2, 1, 3, "  World "));

    /* Find, and what it found selected: the cursor after it. */
    CHECK(snap_shows(3, " Find ") && snap_shows(3, "Text to find") && snap_shows(3, "orl"));
    CHECK(snap_at(4, 1, 3, "  World "));
    CHECK(snap_at(4, 8, 23, " 2:7 "));
    CHECK(snap_shows(5, "Save untitled file?"));
}

/* An editor's own work, called by a program: lines and columns, Undo,
 * the clipboard, searching and replacing, a program's own editorDialog,
 * and a file editor saving and loading. */
static const char editor_program[] =
    "#include \"tvision.bi\"\n"
    "FUNCTION Answer (aDialog AS LONG, info AS ANY PTR) AS USHORT\n"
    "    IF aDialog = edFind THEN\n"
    "        CAST(TFindDialogRec PTR, info)->find = \"two\"\n"
    "        RETURN cmOK\n"
    "    END IF\n"
    "    PRINT \"dialog\"; aDialog\n"
    "    RETURN cmCancel\n"
    "END FUNCTION\n"
    "DIM app AS TApplication\n"
    "app.Init()\n"
    "TEditor.editorDialog = @Answer\n"
    "DIM e AS TEditor PTR = NEW TEditor(TRect(0, 0, 20, 5), 0, 0, 0, 0)\n"
    "e->InsertText(\"ab\" & CHR(10, 9) & \"cd\" & CHR(10) & \"ef\", FALSE)\n"
    "e->Update()\n"
    "PRINT e->curPtr; e->curPos.x; e->curPos.y; e->limit.x; e->limit.y\n"
    "PRINT e->LineStart(5); e->LineEnd(3); e->NextLine(7); e->PrevLine(3); "
    "e->CharPos(3, 5); e->CharPtr(3, 5); e->CountLines(0, 9)\n"
    "e->Undo()\n"
    "PRINT LEN(e->buffer); e->canUndo\n"
    "e->SetText(\"one two one\")\n"
    "e->SetSelect(0, 3, FALSE)\n"
    "e->ClipCut()\n"
    "e->SetSelect(LEN(e->buffer), LEN(e->buffer), TRUE)\n"
    "e->ClipPaste()\n"
    "PRINT \"[\" & e->buffer & \"]\"; \n"
    "e->Undo()\n"
    "e->Undo()\n"
    "PRINT \"[\" & e->buffer & \"]\"\n"
    "e->SetSelect(0, 0, TRUE)\n"
    "PRINT e->Search(\"ONE\", 0); e->selStart; e->selEnd; \n"
    "e->SetSelect(0, 0, TRUE)\n"
    "PRINT e->Search(\"ONE\", efCaseSensitive)\n"
    "e->SetText(\"bone one\")\n"
    "PRINT e->Search(\"one\", efWholeWordsOnly); e->selStart; e->selEnd\n"
    "e->SetText(\"abc\")\n"
    "e->SetSelect(3, 3, TRUE)\n"
    "e->DeleteKey(TRUE)\n"
    "e->DeleteKey(TRUE)\n"
    "e->Undo()\n"
    "PRINT e->buffer; e->selStart; e->selEnd\n"
    "e->SetText(\"  x\")\n"
    "e->SetSelect(3, 3, TRUE)\n"
    "e->NewLine()\n"
    "PRINT LEN(e->buffer); e->curPtr\n"
    "TEditor.findStr     = \"o\"\n"
    "TEditor.replaceStr  = \"0\"\n"
    "TEditor.editorFlags = efReplaceAll OR efDoReplace\n"
    "e->SetText(\"foo boo\")\n"
    "e->DoSearchReplace()\n"
    "PRINT e->buffer\n"
    "e->SetText(\"one two\")\n"
    "e->Find()\n"
    "PRINT e->selStart; e->selEnd; TEditor.editorFlags\n"
    "e->DoSearchReplace()\n"
    "Destroy(e)\n"
    "DIM f AS TFileEditor PTR = NEW TFileEditor(TRect(0, 0, 20, 5), 0, 0, 0, \"ED.TXT\")\n"
    "f->InsertText(\"hi\" & CHR(13, 10) & \"yo\", FALSE)\n"
    "PRINT f->Valid(cmValid); f->Save(); f->modified\n"
    "Destroy(f)\n"
    "f = NEW TFileEditor(TRect(0, 0, 20, 5), 0, 0, 0, \"ED.TXT\")\n"
    "PRINT LEN(f->buffer); f->modified; f->Valid(cmQuit)\n"
    "Destroy(f)\n"
    "app.Done()\n";

/**
 * An editor's own work, called by a program of its own: where lines
 * start and end, columns with a tab, the text's size; Undo of a group of
 * changes, once only; cut and paste; searching with the options; RETURN
 * indenting; replacing all without asking; Find through the program's
 * editorDialog, and the dialog it is asked when the text is not found;
 * a file saved and loaded again with its CR LF made LF.
 */
static void test_editor_parts(void) {
    interpreter_reset();
    CHECK(interpreter_runs("editor", editor_program));
    const char *out    = machine_output();
    const char *wanted = " 9 2 2 6 3\n 3 6-1 0 5 5 2\n 0false\n[ two oneone][ two one]\n"
                         "true 5 8false\ntrue 5 8\nabc 1 3\n 6 6\nf00 b00\n 4 70\n"
                         "dialog 8\ntruetruefalse\n 5falsetrue\n";
    if (!strstr(out, wanted)) {
        printf("  editor: wanted [%s] in [%s]\n", wanted, out);
        CHECK(false);
    }
}

/* The library's parts, called by a program: rectangles, texts with
 * shortcuts, the commands enabled, colours through palettes, a group's
 * order and the selection. */
static const char parts_program[] =
    "#include \"tvision.bi\"\n"
    "FUNCTION TF (x AS BOOLEAN) AS STRING\n"
    "    RETURN IIF(x, \"T\", \"F\")\n"
    "END FUNCTION\n"
    "DIM r AS TRect = TRect(1, 2, 11, 7)\n"
    "r.Move(1, 1)\n"
    "r.Grow(-1, 0)\n"
    "PRINT r.a.x & \",\" & r.a.y & \",\" & r.b.x & \",\" & r.b.y & TF(r.Contains(tvPoint(3, 3))) "
    "& TF(r.IsEmpty())\n"
    "r.Intersect(TRect(0, 0, 4, 4))\n"
    "PRINT r.a.x & \",\" & r.a.y & \",\" & r.b.x & \",\" & r.b.y\n"
    "PRINT CStrLen(\"~F~ile\") & HotKey(\"~f~ile\") & \"|\" & HotKey(\"none\") & \"|\"\n"
    "PRINT GetAltChar(kbAltX) & GetAltChar(kbAltQ) & GetAltChar(kbF1) & \"|\" & "
    "HEX(GetAltCode(\"f\")) & \"|\" & GetAltCode(\"1\")\n"
    "DIM b AS TDrawBuffer\n"
    "DIM n AS TColorAttr\n"
    "DIM h AS TColorAttr\n"
    "h.fg = 7\n"
    "PRINT b.MoveCStr(2, \"a~b~c\", n, h) & CHR(b.ch(3)) & b.fg(3) & b.fg(4)\n"
    "DIM app AS TApplication\n"
    "app.Init()\n"
    "PRINT TF(TView.CommandEnabled(cmClose)) & TF(TView.CommandEnabled(cmQuit)) "
    "& TF(TView.CommandEnabled(300))\n"
    "DIM w AS TWindow PTR = NEW TWindow(TRect(0, 0, 20, 8), \"W\", 1)\n"
    "deskTop->Insert(w)\n"
    "PRINT TF(TView.CommandEnabled(cmClose)) & TF(deskTop->current = w) & TF(w->GetState(sfActive))\n"
    "DIM v AS TWindow PTR = NEW TWindow(TRect(5, 5, 30, 12), \"V\", 2)\n"
    "v->palette = wpCyanWindow\n"
    "deskTop->Insert(v)\n"
    "PRINT TF(deskTop->First() = v) & TF(v->NextView() = w) & TF(w->GetState(sfActive)) "
    "& HEX(v->GetColor(6).fg, 6)\n"
    "w->SelectView()\n"
    "PRINT TF(deskTop->First() = w) & TF(v->GetState(sfSelected))\n"
    "PRINT TF(Message(deskTop, evBroadcast, cmSelectWindowNum, CAST(ANY PTR, CINT(2))) = v)\n"
    "w->Close()\n"
    "PRINT TF(deskTop->First() = v) & TF(v->GetState(sfSelected))\n"
    "app.Done()\n"
    "DIM sc AS TStringCollection\n"
    "sc.Insert(\"pear\")\n"
    "sc.Insert(\"apple\")\n"
    "sc.Insert(\"fig\")\n"
    "sc.Insert(\"apple\")\n"
    "PRINT sc.count & sc.At(0) & sc.At(2) & sc.IndexOf(\"fig\") & sc.IndexOf(\"kiwi\")\n"
    "DIM cb AS TCheckBoxes = TCheckBoxes(TRect(0, 0, 20, 2), NewSItem(\"~A~\", "
    "NewSItem(\"~B~\", 0)))\n"
    "DIM cv AS USHORT = 2\n"
    "cb.SetData(@cv)\n"
    "PRINT cb.count & cb.strings(1) & TF(cb.Mark(0)) & TF(cb.Mark(1)) & cb.DataSize()\n"
    "PRINT \"done\"\n";

/**
 * The library's parts, called by a program of their own. In the Workbench
 * theme a cyan window's text (its colour 6, entry 21) is white.
 */
static void test_parts(void) {
    interpreter_reset();
    CHECK(interpreter_runs("parts", parts_program));
    const char *out = machine_output();
    const char *wanted =
        "3,3,11,8TF\n3,3,4,4\n4F||\nXQ|2100|0\n3b70\nFTT\nTTT\nTTFFFFFFF\nTF\nT\nTT\n"
        "3applepear1-1\n2~B~FT2\ndone\n";
    if (!strstr(out, wanted)) {
        printf("  parts: wanted [%s] in [%s]\n", wanted, out);
        CHECK(false);
    }
}

/**
 * TVHELLO.BAS shows its clock; F2 asks a name, and OK says hello to it.
 *
 * @param folder  the disk's folder
 */
static void test_hello(const char *folder) {
    static const int keys[] = { SNAP, KEY_F(2), 'A', 'd', 'a', SNAP, KEY_RETURN, SNAP,
                                KEY_RETURN, SNAP, END };
    CHECK(run_program(folder, "TVHELLO.BAS", keys));
    CHECK(snap_at(0, 20, 7, "##[#]#### Clock ###1#[#]##"));
    CHECK(snap_at(0, 29, 10, "00:00:"));
    CHECK(snap_at(0, 1, 24, "Alt+X Exit  F2 Hello  F10 Menu"));
    CHECK(snap_at(1, 25, 10, "Your name"));
    CHECK(snap_at(1, 26, 11, "Ada"));
    CHECK(snap_shows(2, "Hello, Ada!"));
    CHECK(!snap_shows(3, "Hello, Ada!"));
    CHECK(snap_at(3, 29, 10, "00:00:"));
}

/* Two windows of views that count how often they are drawn: only the view
 * that asked is drawn again, nothing for a moved cursor; where a window
 * was and where it went are drawn apart, and there only the front one,
 * which hides the other. */
static const char redraw_program[] =
    "#include \"tvision.bi\"\n"
    "TYPE TCount EXTENDS TView\n"
    "    draws AS LONG\n"
    "    DECLARE CONSTRUCTOR (BYREF r AS TRect)\n"
    "    DECLARE SUB Draw () OVERRIDE\n"
    "END TYPE\n"
    "CONSTRUCTOR TCount (BYREF r AS TRect)\n"
    "    BASE(r)\n"
    "END CONSTRUCTOR\n"
    "SUB TCount.Draw ()\n"
    "    draws += 1\n"
    "    DIM b AS TDrawBuffer\n"
    "    b.MoveChar(0, \"x\", GetColor(1), size.x)\n"
    "    WriteLine(0, 0, size.x, size.y, b)\n"
    "END SUB\n"
    "DIM app AS TApplication\n"
    "app.Init()\n"
    "DIM w1 AS TWindow PTR = NEW TWindow(TRect(0, 0, 20, 8), \"A\", 1)\n"
    "DIM c1 AS TCount PTR = NEW TCount(w1->Interior())\n"
    "w1->Insert(c1)\n"
    "deskTop->Insert(w1)\n"
    "DIM w2 AS TWindow PTR = NEW TWindow(TRect(30, 0, 50, 8), \"B\", 2)\n"
    "DIM c2 AS TCount PTR = NEW TCount(w2->Interior())\n"
    "w2->Insert(c2)\n"
    "deskTop->Insert(w2)\n"
    "app.Redraw()\n"
    "DIM s AS STRING = c1->draws & c2->draws\n"
    "c1->DrawView()\n"
    "app.Redraw()\n"
    "s &= \" \" & c1->draws & c2->draws\n"
    "c1->SetCursor(1, 1)\n"
    "app.Redraw()\n"
    "s &= \" \" & c1->draws & c2->draws\n"
    "w2->Locate(TRect(0, 0, 20, 8))\n"
    "app.Redraw()\n"
    "s &= \" \" & c1->draws & c2->draws\n"
    "c1->DrawView()\n"
    "app.Redraw()\n"
    "s &= \" \" & c1->draws & c2->draws\n"
    "app.Done()\n"
    "PRINT s\n";

/**
 * Only the part of the screen views ask for is drawn again, and in it only
 * the views not hidden behind one that covers it all.
 */
static void test_redraw(void) {
    interpreter_reset();
    CHECK(interpreter_runs("redraw", redraw_program));
    const char *out = machine_output();
    if (!strstr(out, "11 21 21 22 23\n")) {
        printf("  redraw: wanted [11 21 21 22 23] in [%s]\n", out);
        CHECK(false);
    }
}

/* Views far apart ask to be drawn: two parts, so the view between them is
 * not drawn; two rows one over the other make one part; five cells far
 * apart make no more than four. */
static const char dirty_parts_program[] =
    "#include \"tvision.bi\"\n"
    "TYPE TCount EXTENDS TView\n"
    "    draws AS LONG\n"
    "    DECLARE CONSTRUCTOR (BYREF r AS TRect)\n"
    "    DECLARE SUB Draw () OVERRIDE\n"
    "END TYPE\n"
    "CONSTRUCTOR TCount (BYREF r AS TRect)\n"
    "    BASE(r)\n"
    "END CONSTRUCTOR\n"
    "SUB TCount.Draw ()\n"
    "    draws += 1\n"
    "    DIM b AS TDrawBuffer\n"
    "    b.MoveChar(0, \"x\", GetColor(1), size.x)\n"
    "    WriteLine(0, 0, size.x, size.y, b)\n"
    "END SUB\n"
    "DIM app AS TApplication\n"
    "app.Init()\n"
    "DIM a AS TCount PTR = NEW TCount(TRect(0, 0, 10, 1))\n"
    "DIM m AS TCount PTR = NEW TCount(TRect(0, 5, 80, 10))\n"
    "DIM b AS TCount PTR = NEW TCount(TRect(70, 20, 80, 21))\n"
    "deskTop->Insert(a)\n"
    "deskTop->Insert(m)\n"
    "deskTop->Insert(b)\n"
    "app.Redraw()\n"
    "a->DrawView()\n"
    "b->DrawView()\n"
    "DIM s AS STRING = STR(tvDirtyCount)\n"
    "app.Redraw()\n"
    "s &= \" \" & a->draws & m->draws & b->draws\n"
    "tvMarkDirty(TRect(20, 1, 30, 2))\n"
    "tvMarkDirty(TRect(20, 2, 30, 3))\n"
    "s &= \" \" & tvDirtyCount & tvDirty(0).a.y & tvDirty(0).b.y\n"
    "app.Redraw()\n"
    "FOR i AS LONG = 0 TO 4\n"
    "    tvMarkDirty(TRect(i * 15, 1 + i * 4, i * 15 + 1, 2 + i * 4))\n"
    "NEXT\n"
    "s &= \" \" & tvDirtyCount\n"
    "app.Redraw()\n"
    "app.Done()\n"
    "PRINT s\n";

/**
 * Parts far apart are drawn apart; parts that touch along a whole side go
 * together; no more parts wait than fit.
 */
static void test_dirty_parts(void) {
    interpreter_reset();
    CHECK(interpreter_runs("dirty parts", dirty_parts_program));
    const char *out = machine_output();
    if (!strstr(out, "2 212 113 4\n")) {
        printf("  parts: wanted [2 212 113 4] in [%s]\n", out);
        CHECK(false);
    }
}

/* A status line whose hint changes in the same help context: it is drawn
 * again when the program is idle (Update), and only if the hint changed. */
static const char hint_program[] =
    "#include \"tvision.bi\"\n"
    "DIM SHARED hintText AS STRING\n"
    "hintText = \"one\"\n"
    "TYPE TMyStatus EXTENDS TStatusLine\n"
    "    draws AS LONG\n"
    "    DECLARE CONSTRUCTOR (BYREF r AS TRect, d AS TStatusDef PTR)\n"
    "    DECLARE SUB Draw () OVERRIDE\n"
    "    DECLARE FUNCTION Hint (aHelpCtx AS USHORT) AS STRING OVERRIDE\n"
    "END TYPE\n"
    "CONSTRUCTOR TMyStatus (BYREF r AS TRect, d AS TStatusDef PTR)\n"
    "    BASE(r, d)\n"
    "END CONSTRUCTOR\n"
    "SUB TMyStatus.Draw ()\n"
    "    draws += 1\n"
    "    BASE.Draw()\n"
    "END SUB\n"
    "FUNCTION TMyStatus.Hint (aHelpCtx AS USHORT) AS STRING\n"
    "    RETURN hintText\n"
    "END FUNCTION\n"
    "TYPE TMyApp EXTENDS TApplication\n"
    "    DECLARE SUB InitStatusLine () OVERRIDE\n"
    "END TYPE\n"
    "SUB TMyApp.InitStatusLine ()\n"
    "    DIM r AS TRect = GetExtent()\n"
    "    r.a.y = r.b.y - 1\n"
    "    statusLine = NEW TMyStatus(r, NewStatusDef(0, &HFFFF, _\n"
    "        NewStatusKey(\"~Alt+X~ Exit\", kbAltX, cmQuit, 0), 0))\n"
    "END SUB\n"
    "DIM app AS TMyApp\n"
    "app.Init()\n"
    "app.Redraw()\n"
    "DIM s AS TMyStatus PTR = CAST(TMyStatus PTR, statusLine)\n"
    "DIM t AS STRING = STR(s->draws)\n"
    "statusLine->Update()\n"
    "app.Redraw()\n"
    "t &= \" \" & s->draws\n"
    "hintText = \"two\"\n"
    "app.Redraw()\n"
    "t &= \" \" & s->draws\n"
    "statusLine->Update()\n"
    "app.Redraw()\n"
    "t &= \" \" & s->draws\n"
    "app.Done()\n"
    "PRINT t\n";

/**
 * A hint that changes is drawn again when the program is idle, and only
 * then.
 */
static void test_hint(void) {
    interpreter_reset();
    CHECK(interpreter_runs("hint", hint_program));
    const char *out = machine_output();
    if (!strstr(out, "1 1 1 2\n")) {
        printf("  hint: wanted [1 1 1 2] in [%s]\n", out);
        CHECK(false);
    }
}

/**
 * Runs the tests of Turbo Vision in BASIC.
 *
 * @param folder  the folder the disk is made from
 */
void test_tvision(const char *folder) {
    test_start(folder);
    test_window_keys(folder);
    test_key_move(folder);
    test_mouse(folder);
    test_styles(folder);
    test_menus(folder);
    test_menu_mouse(folder);
    test_dialogs(folder);
    test_controls(folder);
    test_list_scroll(folder);
    test_file_dialog(folder);
    test_editor(folder);
    test_parts();
    test_file_parts();
    test_editor_parts();
    test_hello(folder);
    test_redraw();
    test_hint();
    test_dirty_parts();
}
