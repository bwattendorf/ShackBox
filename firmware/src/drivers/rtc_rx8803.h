/* The battery-backed clock chip, Epson RX-8803 or RX8130CE (rtc_rx8803.c;
 * the radio this was tried on has the RX8130CE): on the
 * RIIC1 pins (i2c.h) with the battery charger, 7-bit address 0x32. It
 * keeps a date and time through power-off. WHICH zone it keeps is not
 * known here: stock firmware sets it, and the operator can set stock's
 * clock. app/utc_clock.h makes UTC of it.
 *
 * Registers (Epson's application manual ETM34E-06, docs/PROVENANCE.md):
 *   00 SEC 01 MIN 02 HOUR (24 h), 04 DAY 05 MONTH 06 YEAR: BCD, bits not
 *      used read 0; 03 WEEK: one bit of 0..6 set
 *   0D extension: bit 7 TEST, to be 0
 *   0E flags: bit 1 VLF, data lost (the supply was too low: every register
 *      undefined); bit 0 VDET, the temperature compensation had stopped.
 *      Both stay 1 until written 0
 *   0F control: bit 0 RESET, the clock stopped
 * The RX8130CE (ETM50E-10) answers at the same address, but has no 00..0F
 * and refuses them. 10..16 the same time as 00..06 above; 1D flags: bit 1
 * VLF, bit 0 VBFF the back-up battery full; 1E control: bit 7 TEST, bit 6
 * STOP. */
#ifndef RTC_RX8803_H
#define RTC_RX8803_H

#include <stdint.h>

#define RTC_REGS 16

enum rtc_chip { RTC_RX8803, RTC_RX8130 };
/* the one there is, as the last read found it (the RX-8803 before any) */
enum rtc_chip rtc_chip(void);

enum rtc_state {
    RTC_OK,
    RTC_NOT_READ,                       /* not asked yet */
    RTC_NO_ANSWER,                      /* nobody at 0x32, or the bus stuck high */
    RTC_LOST,                           /* VLF: it lost its time */
    RTC_LOW,                            /* VDET: the supply was low, the time not to be trusted */
    RTC_STOPPED,                        /* RESET or TEST set */
    RTC_BAD,                            /* not a date and time, or two reads that do not agree */
};
const char *rtc_state_text(enum rtc_state st);     /* for the console */

struct rtc_time {
    int year, month, day, hh, mm, ss;   /* year 2000..2099 */
    int wday;                           /* 0 Sunday .. 6, as the chip has it */
};

/* @c's registers, 16 from its first (00 or 10), into @t: RTC_OK, or why not (@t then all 0) */
enum rtc_state rtc_decode(enum rtc_chip c, const uint8_t r[RTC_REGS], struct rtc_time *t);
/* @t into registers 00..06 (the weekday made from the date); 0, or -1 for
 * one that is not a date and time */
int rtc_encode(const struct rtc_time *t, uint8_t r[7]);

/* The chip read: 2 ms when all is well, 3 short reads at most. RTC_OK only
 * for a time two reads in a row agree on, so never one torn by the
 * second's change. @r: the registers as last read (0xFF: no answer).
 * The gui task's only, as charger_poll(): one bus, one task. */
enum rtc_state rtc_read(uint8_t r[RTC_REGS], struct rtc_time *t);

/* The clock set to @t: only a chip that runs well (RTC_OK now) and only
 * its time (00..06): no flag, alarm or control bit is touched. 0, or -1:
 * always for an RX8130CE, whose clock is set another way.
 * Called only with UTC_CLOCK_SET_CHIP (app/utc_clock.h), OFF. The gui
 * task's only. */
int rtc_set(const struct rtc_time *t);

#endif
