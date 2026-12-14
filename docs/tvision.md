# Turbo Vision (src/tvision)

A library for text-mode programs with a desktop, windows, dialogs, menus
and controls, in the design of Borland's Turbo Vision 2.0, written anew in
C for SIXTYFOUR OS. It is not Borland's code; it follows the design and the
names of Borland's guides, so that what those guides say of a class holds
for its C version. `EDIT.PRG` is built on it.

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
always covers the ones behind; one with `TV_SF_SHADOW` darkens the cells two
columns right of it and one row below. The cursor shows where the focused
view puts it (`tv_set_cursor`, `tv_show_cursor`).

## Colours

Colours are pairs of RGB colours. A view's colour number goes through its
palette (`get_palette`) and its owners' up to the theme, as in Turbo
Vision. The theme is the classic one: Turbo Vision's application palette
(`cpAppColor`) with the EGA's 16 colours: a blue-on-grey shaded desktop,
blue, cyan and grey windows, grey dialogs, green buttons.

## Tests

`tools/test-tvision.ps1` (run by `build.ps1`) builds the library on the PC
with a fake platform: an 80 by 25 screen in memory and keys and mouse
events from a script (`tests/tvision`).
