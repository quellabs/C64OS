/* System timer: the 8254 PIT on IRQ 0, ticking at a fixed rate ("jiffies"). */
#ifndef SIXTYFOUR_TIMER_H
#define SIXTYFOUR_TIMER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TIMER_HZ 60 /* the C64's own interrupt rate */

typedef void (*timer_hook_t)(void); /* run on every tick, see timer_add_tick_hook */

void     timer_init(void);
uint64_t timer_ticks(void);
void     timer_delay_ms(uint32_t ms);
bool     timer_add_tick_hook(timer_hook_t hook);

#endif
