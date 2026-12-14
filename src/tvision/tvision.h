/*
 * Turbo Vision for SIXTYFOUR OS: a library for text-mode programs with
 * windows, dialogs, menus and controls, in the design of Borland's Turbo
 * Vision 2.0, written anew in C. tv_core.h has the views, groups and
 * events; this header adds the program, its desktop and the platform.
 *
 * A program:
 *
 *     static tv_program_t app;
 *     if (tv_program_init(&app, tv_sixtyfour())) {
 *         ... insert views into tv_desk_top ...
 *         tv_program_run(&app);
 *     }
 *     tv_program_done(&app);
 */
#ifndef SIXTYFOUR_TVISION_H
#define SIXTYFOUR_TVISION_H

#include "tvision/tv_core.h"

/* TBackground: the desktop's pattern. */
typedef struct {
    tv_view_t view;
    uint8_t   pattern;
} tv_background_t;

/* TDeskTop: where the windows are. */
typedef struct {
    tv_group_t group;
    tv_view_t *background;
} tv_desk_top_t;

/* TProgram (and TApplication): the root of all views. */
typedef struct {
    tv_group_t group;
} tv_program_t;

extern tv_program_t  *tv_application;
extern tv_desk_top_t *tv_desk_top;
extern tv_view_t     *tv_menu_bar;
extern tv_view_t     *tv_status_line;

/* desktop.c */
extern const tv_vtable_t tv_background_vtable;
extern const tv_vtable_t tv_desk_top_vtable;
tv_view_t               *tv_background_new(const tv_rect_t *bounds, uint8_t pattern);
tv_desk_top_t           *tv_desk_top_new(const tv_rect_t *bounds);

/* program.c and input.c */
extern const tv_vtable_t tv_program_vtable;
bool                     tv_program_init(tv_program_t *p, const tv_platform_t *platform);
void                     tv_program_run(tv_program_t *p);
void                     tv_program_done(tv_program_t *p);
void                     tv_program_redraw(void);
void                     tv_program_get_event(tv_event_t *e);
void                     tv_program_put_event(const tv_event_t *e);

/* sixtyfour.c: the platform for SIXTYFOUR OS programs. */
const tv_platform_t *tv_sixtyfour(void);

#endif
