/*
 * The screens: twelve C64s in one, each with a READY. prompt of its own.
 * Alt and a function key puts one on the monitor, Alt with the cursor keys
 * the one before or after it, as Linux's virtual consoles. Each is a task
 * (task.h); all but the first start the first time they are chosen, and
 * then run on, on the monitor or not. A bar along the bottom of the monitor
 * (video_set_bar) shows which is on it, for a moment after each switch and
 * while Alt is held.
 */
#ifndef SIXTYFOUR_SCREENS_H
#define SIXTYFOUR_SCREENS_H

#include "arch/x86_64/usermode.h"

void screens_init(task_main_t run);
void screens_check(void);

#endif
