#include "drivers/rtc.h"
#include <stdbool.h>
#include "arch/x86_64/cpu.h"

#define CMOS_INDEX 0x70
#define CMOS_DATA  0x71
#define NMI_OFF    0x80 /* bit 7 of the index: keeps NMI masked while reading */

/* The clock's registers (MC146818 data sheet; century as ACPI's FADT
 * usually names it). */
#define REG_SECONDS  0x00
#define REG_MINUTES  0x02
#define REG_HOURS    0x04
#define REG_DAY      0x07
#define REG_MONTH    0x08
#define REG_YEAR     0x09
#define REG_STATUS_A 0x0A
#define REG_STATUS_B 0x0B
#define REG_CENTURY  0x32

#define UPDATING 0x80 /* status A: the clock is changing its registers */
#define BINARY   0x04 /* status B: values in binary, not BCD */
#define HOURS_24 0x02 /* status B: hours 0-23, not 1-12 with bit 7 for PM */
#define PM       0x80 /* the hours register's PM bit in 12-hour mode */

/**
 * Reads one of the clock's registers.
 *
 * @param reg  the register
 * @return     its value
 */
static uint8_t cmos_read(uint8_t reg) {
    outb(CMOS_INDEX, NMI_OFF | reg);
    return inb(CMOS_DATA);
}

/**
 * Reads the date and time registers as they are, once no update is going
 * on.
 *
 * @param r  receives seconds, minutes, hours, day, month, year, century
 */
static void read_registers(uint8_t r[7]) {
    static const uint8_t regs[7] = { REG_SECONDS, REG_MINUTES, REG_HOURS,  REG_DAY,
                                     REG_MONTH,   REG_YEAR,    REG_CENTURY };
    while (cmos_read(REG_STATUS_A) & UPDATING) {
    }
    for (int i = 0; i < 7; i++) {
        r[i] = cmos_read(regs[i]);
    }
}

/**
 * Turns a register's BCD value into binary.
 *
 * @param v  the value, two BCD digits
 * @return   the number
 */
static uint8_t from_bcd(uint8_t v) {
    return (uint8_t)((v >> 4) * 10 + (v & 0x0F));
}

/**
 * Reads the date and time registers until two reads agree, as an update
 * may start between two registers.
 *
 * @param r  receives seconds, minutes, hours, day, month, year, century
 */
static void read_stable(uint8_t r[7]) {
    uint8_t again[7];
    read_registers(again);
    bool same;
    do {
        for (int i = 0; i < 7; i++) {
            r[i] = again[i];
        }
        read_registers(again);
        same = true;
        for (int i = 0; i < 7; i++) {
            same = same && r[i] == again[i];
        }
    } while (!same);
}

/**
 * Reads the clock: the date and the time of day.
 *
 * @param now  filled in
 */
void rtc_read(kernal_clock_t *now) {
    uint8_t r[7];
    read_stable(r);

    /* The PM bit of a 12-hour clock comes off before any BCD turns into
     * binary (status B says which the clock uses). */
    uint8_t status = cmos_read(REG_STATUS_B);
    bool    pm     = !(status & HOURS_24) && (r[2] & PM);
    r[2] &= (uint8_t)~PM;
    if (!(status & BINARY)) {
        for (int i = 0; i < 7; i++) {
            r[i] = from_bcd(r[i]);
        }
    }
    if (!(status & HOURS_24)) {
        r[2] = (uint8_t)(r[2] % 12 + (pm ? 12 : 0)); /* 12 AM is 0, 12 PM is 12 */
    }

    /* Without a century register that makes sense, the years are 2000's. */
    uint16_t century = r[6] >= 19 && r[6] <= 99 ? r[6] : 20;
    now->year        = (uint16_t)(century * 100 + r[5]);
    now->month       = r[4];
    now->day         = r[3];
    now->hour        = r[2];
    now->minute      = r[1];
    now->second      = r[0];
    now->reserved    = 0;
}
