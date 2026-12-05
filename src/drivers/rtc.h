/*
 * Real-time clock: the PC's CMOS clock (the MC146818 and its successors),
 * read through ports 0x70 and 0x71. It keeps the date and time while the
 * machine is off; nothing here sets it.
 */
#ifndef SIXTYFOUR_RTC_H
#define SIXTYFOUR_RTC_H

#include "shared/kernal.h"

void rtc_read(kernal_clock_t *now);

#endif
