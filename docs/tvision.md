# Turbo Vision (src/tvision)

A library for text-mode programs with a desktop, windows, dialogs, menus
and controls, in the design of Borland's Turbo Vision 2.0, written anew in
C for SIXTYFOUR OS. It is not Borland's code; it follows the design and the
names of Borland's guides, so that what those guides say of a class holds
for its C version. `EDIT.PRG` is built on it: its text is the library's editor.

Every program can use it: `build.ps1` links `src/tvision` into each `.PRG`
as a library (ld.lld's `--start-lib`), so a program gets the parts it uses
and nothing if it uses none.

## Names

| Turbo Vision            | C                                        |
|-------------------------|------------------------------------------|
| `TView`, `TGroup`       | `tv_view_t`, `tv_group_t`                |
| `TProgram`, `TDeskTop`  | `tv_program_t`, `tv_desk_top_t`          |
| `TView::handleEvent`    | `tv_handle_event` (virtual), `tv_view_handle_event` (TView's own) |
| `TGroup::insert`        | `tv_insert`                              |
| `evKeyDown`, `cmOK`     | `TV_EV_KEYDOWN`, `TV_CM_OK`              |
| `sfFocused`, `ofSelectable` | `TV_SF_FOCUSED`, `TV_OF_SELECTABLE`  |
| `application`, `deskTop` | `tv_application`, `tv_desk_top`         |

Flags, events and commands have Turbo Vision's numbers.

## Objects

A view type is a struct whose first member is its base type's struct, and
whose `vt` points at a table of virtual functions (`tv_vtable_t`). An entry
left NULL is taken from the base table, so a type sets only what it
changes:

```c
static const tv_vtable_t clock_vtable = {
    .base = &tv_view_vtable,
    .name = "TClock",
    .draw = clock_draw,
};
```

`tv_draw(v)`, `tv_handle_event(v, e)` and the other virtual calls go
through the table; an override calls the base's own version
(`tv_view_handle_event`, `tv_group_handle_event`) where Turbo Vision would
call `TView::handleEvent`. `tv_is_a(v, &tv_group_vtable)` asks a view's
type. A type has `tv_xxx_init` (the constructor, on zeroed memory) and
`tv_xxx_new` (allocate and init); `tv_destroy` takes a view out of its
owner, lets it free what it holds (`shutdown`) and frees it.

Memory comes from `tv_alloc` and `tv_free`, a heap over the program's
(`k_mem_grow`). A program that uses Turbo Vision takes all its memory from
there, since the heap is no longer one block.

## A program

```c
#include "tvision/tvision.h"

int main(void) {
    static tv_program_t app;
    if (tv_program_init(&app, tv_sixtyfour())) {
        tv_insert(&tv_desk_top->group, my_view_new());
        tv_program_run(&app);       /* until TV_CM_QUIT */
    }
    tv_program_done(&app);          /* the screen as it was */
    return 0;
}
```

`tv_program_init` takes the screen in text mode, puts its text and cursor
aside, and makes the desktop between the top row (the menu bar's) and the
bottom row (the status line's). `tv_program_done` puts the screen back, so
BASIC goes on where it left off.

## Events

The program makes events of the keys (`TV_EV_KEYDOWN`, with the key codes
of `shared/keys.h`: ALT+letter, SHIFT+cursor keys and SHIFT+TAB included)
and of the mouse (`TV_EV_MOUSE_DOWN`, `_UP`, `_MOVE`, `_AUTO` while a
button is held; a second click within a quarter second is a double click).
Groups pass them on as Turbo Vision does: keys and commands to the views
that pre-process, the focused view, and the views that post-process; mouse
events to the view under the mouse; broadcasts to all. `tv_message` sends a
command or broadcast to a view; `tv_exec_view` runs a view modally until
`tv_end_modal`. When nothing happens the program is idle: it broadcasts
`TV_CM_COMMAND_SET_CHANGED` if the enabled commands changed, and waits for
the next frame.

## Drawing

A view's `draw` fills draw buffers (`tv_move_char`, `tv_move_str`,
`tv_move_cstr` for texts with `~` around the shortcut) and writes them
(`tv_write_line`, `tv_write_buf`, `tv_write_str`), clipped to the view and
its owners. `tv_draw_view` does not draw at once: it marks the screen, and
before the program waits for the next event it draws all views from the
back to the front into its screen buffer and shows that. A view in front
always covers the ones behind; one with `TV_SF_SHADOW` darkens the cells
right of it and below it (in the classic style two columns and one row,
see [Colours and styles](#colours-and-styles)). The cursor shows where the focused
view puts it (`tv_set_cursor`, `tv_show_cursor`).

## Windows and dialogs

`tv_window_new(&bounds, "Title", 1)` makes a blue window with a frame
(`TFrame`): with the close box, the zoom box and the sizing corner while
it is selected (a double line in the classic style, a white title bar
in the Workbench style), a single line or thick edge otherwise, the title centred and
the number at the right. Views go inside `tv_window_interior(w)`. With the
mouse the close box closes it, the zoom box (or a double click on the top
line) zooms it to fill the desktop and back, dragging the top line moves it
and dragging the corner sizes it; ALT and its number select it, TAB and
SHIFT+TAB move between its views. While a window is selected the window
commands (`TV_CM_CLOSE`, `_ZOOM`, `_RESIZE`, `_NEXT`, `_PREV`) are enabled.

A dialog (`tv_dialog_new`) is a grey window that moves and closes but does
not size. `tv_execute_dialog(d, data)` runs it modally on the desktop: ESC
cancels it, RETURN presses the default button, and the buttons' commands
`TV_CM_OK`, `_CANCEL`, `_YES` and `_NO` end it. `tv_static_text_new` shows
a text, wrapped at spaces (`` at a line's start centres it);
`tv_button_new(&bounds, "~O~K", TV_CM_OK, TV_BF_DEFAULT)` makes a green
button with a shadow, pressed by a click, ALT and its shortcut (or the
shortcut alone where the focused view does not take it), SPACE while it is
focused, or RETURN while it is the default. A button whose command is
disabled shows so and does nothing.

`tv_message_box("Save changes?", TV_MF_CONFIRMATION | TV_MF_YES_NO_CANCEL)`
shows a message box in the middle of the desktop and returns the command
of the button pressed.

## Controls

`tv_input_line_new(&bounds, 31)` is a line to type in (`TInputLine`): the
arrows, HOME and END move, with SHIFT they select, typing replaces the
selection, INS switches to overwriting, and it scrolls sideways with
arrows at its ends; all of it is selected when it gets the focus. A label
(`tv_label_new(&bounds, "~N~ame", input)`) names a view: its letter or a
click gives that view the focus. `tv_check_boxes_new` and
`tv_radio_buttons_new` take an array of texts (`TCheckBoxes`,
`TRadioButtons`): the arrows move, SPACE, a click or an item's letter
presses it. `tv_list_box_new(&bounds, 1, scroll_bar)` lists strings
(`TListBox`, on `TListViewer`, whose `get_text` gives any list's texts):
the arrows, PGUP, PGDN, HOME and END move the focus, a double click or
SPACE broadcasts `TV_CM_LIST_ITEM_SELECTED`. A scroll bar
(`tv_scroll_bar_new`, or `tv_window_standard_scroll_bar(w, TV_SB_VERTICAL)`
in a window's frame) steps by its arrows, pages by a click beside its
indicator, which can be dragged, and broadcasts `TV_CM_SCROLL_BAR_CHANGED`
to its owner.

A dialog's data is the data of its views one after the other, in the
order they were inserted, without gaps (as Turbo Vision's records): an
input line's text and its 0 (`max_len + 1` bytes), a cluster's value
(`uint16_t`: a bit per check box, the radio button's number), a list box's
`tv_list_box_rec_t`. `tv_execute_dialog(d, &rec)` puts it in, and takes it
back unless the dialog was cancelled. A C struct matches it when its
fields need no padding; order the views so they don't.

## The file dialog

```c
int  drive = 8;
char path[TV_PATH_SIZE] = "";   /* or the file to start from */
if (tv_file_dialog(tv_sixtyfour_files(), "Open a File", "~O~pen", &drive, path)) {
    /* path is the file chosen on that drive, from the root: "/GAMES/BRICKS.BAS" */
}
```

`TFileDialog` has the name line, the files of a directory in two columns
(`../` for the one above, directories with a `/` after them, files, then
the drives as `#8`, `#9`), a pane with the drive and directory and the
focused entry's size, and the Open and Cancel buttons. Moving in the list
puts the focused entry in the name line; Open (RETURN, a double click or
SPACE in the list) goes into a directory, `..` or a drive typed or
chosen, and ends the dialog with any other name. Errors (no such drive)
show in the pane. The dialog keeps its own directory and changes no
drive's current one. It gets its files from a `tv_file_system_t`:
`tv_sixtyfour_files()` is the KERNAL's drives (`sixtyfs.c`), and the
tests have a fake one; `tv_sixtyfour_error_text` gives the KERNAL's error
codes in words.

## The editor

```c
tv_scroll_bar_t *h = tv_window_standard_scroll_bar(w, TV_SB_HORIZONTAL);
tv_scroll_bar_t *v = tv_window_standard_scroll_bar(w, TV_SB_VERTICAL);
tv_rect_t        r = tv_window_interior(w);
tv_editor_t     *e = tv_editor_new(&r, h, v);
tv_insert(&w->group, &e->view);
```

`TEditor` edits a text in a gap buffer (`e->buf`, `tv_buf_*`; `edbuf.c`),
with the scroll bars following it. The arrows, HOME, END, PAGE UP and
PAGE DOWN move, and with SHIFT they select; the mouse puts the cursor,
drags a selection and selects a word with a double click. RETURN indents
the new line like the one before (`auto_indent`), TAB inserts spaces to
the next stop (`tab_width`), INSERT switches to overwriting (a block
cursor). Typing replaces the selection. CTRL+Z undoes the last group of
changes (what was typed together, or one deletion), CTRL+X, CTRL+C and
CTRL+V cut, copy and paste with a clipboard all editors share, CTRL+A
selects all. CTRL+F and CTRL+R open the Find and Replace dialogs
(`TFindDialog`, `TReplaceDialog`: case sensitive, whole words, prompt on
replace, replace all), and CTRL+L searches again; a search goes forward
from the cursor. These are also commands (`TV_CM_UNDO`, `TV_CM_CUT`,
`TV_CM_COPY`, `TV_CM_PASTE`, `TV_CM_CLEAR`, `TV_CM_SELECT_ALL`,
`TV_CM_FIND`, `TV_CM_REPLACE`, `TV_CM_SEARCH_AGAIN`), which the editor
enables while its window is active and they can be done, so a menu with
them greys what cannot. `modified` tells whether the text changed;
`tv_editor_clear` empties it, and a program loads a file straight into the
buffer with `tv_buf_fill_begin`/`tv_buf_fill_end` and saves it from
`tv_buf_halves`. Keys the editor does not use go on to its window.

## Menus and the status line

```c
tv_program_init_menu_bar(&app, tv_menu_new(
    tv_sub_menu("~F~ile",
        tv_menu_item("~O~pen...", CM_OPEN, KEY_F(3), "F3",
        tv_menu_line(
        tv_menu_item("E~x~it", TV_CM_QUIT, KEY_ALT('X'), "Alt+X", NULL))),
    NULL)));
tv_program_init_status_line(&app, tv_status_def(0, 0xFFFF,
    tv_status_item("~F1~ Help", KEY_F1, TV_CM_HELP,
    tv_status_item("~F10~ Menu", KEY_F(10), TV_CM_MENU, NULL)), NULL));
```

The menu bar (`TMenuBar`) takes the top row and the status line
(`TStatusLine`) the bottom one; each frees its items when the program
ends. A menu opens with a click, with ALT and its letter, or with
`TV_CM_MENU` (F10 on the status line above); in it the arrows move (LEFT
and RIGHT go to the next menu), the letters and RETURN choose, ESC goes
back, and a box (`TMenuBox`) opens below the bar with a frame and a
shadow, each item's key at the right and a triangle for a submenu. An
item's key sends its command from anywhere. Items whose command is
disabled are greyed and cannot be chosen; they follow
`tv_enable_command`/`tv_disable_command` as the program goes idle.

The status line shows the items of the definition whose range holds the
help context (`help_ctx`) of the focused view; a key on it becomes its
command before any view sees it, and a click sends it too. Its `hint`
function gives the text after the items, as `TStatusLine::hint` does.

## Colours and styles

Colours are pairs of RGB colours. A view's colour number goes through its
palette (`get_palette`) and its owners' up to the theme, as in Turbo
Vision.

A style (`tv_style_t`) is a look: the theme it fills, and the characters
and shapes the views are drawn with. Everything stays text in the 8x8
font; a style only chooses other characters of code page 437. A program
picks one with `tv_set_style` before `tv_program_init` (the desktop and
the scroll bars take their characters when they are made); without one it
gets the classic style.

- `tv_style_classic` is Turbo Vision's look. Its theme is Turbo Vision's
  application palette (`cpAppColor`) with the EGA's 16 colours: a
  blue-on-grey shaded desktop, blue, cyan and grey windows, grey dialogs,
  green buttons with a shadow, cyan check boxes, radio buttons and lists,
  and a grey menu bar and status line with red shortcuts and a green
  selection. The selected window has a double frame; shadows are dark,
  two columns wide.
- `tv_style_workbench` is a look in the manner of Amiga Workbench 1.3,
  in its four colours: blue, white, black and orange. The desktop is
  plain blue. Frames are half blocks (`0xDC`-`0xDF`), half a cell thick
  on the window's outer edge. The selected window has a white title bar
  with the close gadget at the left (`0x08`, a square with a hole) and
  the zoom box at the right drawn as Workbench's depth gadget (two offset
  halves, `0xDF 0xDC`); other windows have a thick white edge, the title
  in a gap. The sizing corner is a small square in a white cell. Scroll
  bars have a dotted track (`0xB0`) and a white knob. Buttons are white
  with blue text, starting and ending half a cell in (`0xDE` and
  `0xDD`), with no shadow: the focused one has a triangle inside each
  end, and a pressed one turns orange. Menus are white with blue items
  and black shortcut letters; dialogs have orange ones. Whatever is
  chosen (a menu item, selected text, the focused list item) is in the
  complement of its colours, black on orange or orange on black, as
  Intuition shows it. Menu boxes have their frame on their edge, and
  nothing casts a shadow.

A program can make a style of its own: a `tv_style_t` with its own
characters and a theme function that fills the theme with
`tv_theme_classic` or entries of its own.

## Tests

`tools/test-tvision.ps1` (run by `build.ps1`) builds the library on the PC
with a fake platform: an 80 by 25 screen in memory and keys and mouse
events from a script (`tests/tvision`).
