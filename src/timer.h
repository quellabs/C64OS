/* System timer: the 8254 PIT on IRQ 0, ticking at a fixed rate ("jiffies"). */
#ifndef C64OS_TIMER_H
#define C64OS_TIMER_H

#include <stdint.h>

#define TIMER_HZ 60     /* the C64's own interrupt rate */

void     timer_init(void);
uint64_t timer_ticks(void);

#endif
