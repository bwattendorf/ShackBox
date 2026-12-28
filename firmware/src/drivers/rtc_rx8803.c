/* The clock chip, Epson RX-8803 or RX8130CE: see rtc_rx8803.h */
#include "i2c.h"
#include "lib.h"
#include "rtc_rx8803.h"

#define RX8803 0x32                     /* 7-bit */

#define EXT  0x0D
#define FLAG 0x0E
#define CTRL 0x0F
#define EXT_TEST   0x80
#define FLAG_VLF   0x02
#define FLAG_VDET  0x01
#define CTRL_RESET 0x01

/* the RX8130CE's, as places in what is read from 0x10 on */
#define FLAG30 0x0D
#define CTRL30 0x0E
#define CTRL30_TEST 0x80
#define CTRL30_STOP 0x40

static enum rtc_chip which;

enum rtc_chip rtc_chip(void)
{
    return which;
}

const char *rtc_state_text(enum rtc_state st)
{
    switch (st) {
    case RTC_OK:        return "ok";
    case RTC_NOT_READ:  return "not read yet";
    case RTC_NO_ANSWER: return "does not answer";
    case RTC_LOST:      return "lost its time (VLF)";
    case RTC_LOW:       return "its supply was low (VDET)";
    case RTC_STOPPED:   return "stopped (RESET or TEST)";
    case RTC_BAD:       return "not a time";
    }
    return "?";
}

/* two BCD digits, 0..99; -1 if a digit is over 9 */
static int from_bcd(uint8_t v)
{
    return (v & 15) > 9 || v >> 4 > 9 ? -1 : (v >> 4) * 10 + (v & 15);
}

static uint8_t to_bcd(int v)
{
    return (uint8_t)(v / 10 << 4 | v % 10);
}

/* days in @month; 2000..2099: every fourth year is a leap year, as the
 * chip counts */
static int month_days(int year, int month)
{
    static const uint8_t mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

    return mdays[month - 1] + (month == 2 && year % 4 == 0);
}

static int time_ok(const struct rtc_time *t)
{
    return t->year >= 2000 && t->year <= 2099 && t->month >= 1 && t->month <= 12 && t->day >= 1 &&
           t->day <= month_days(t->year, t->month) && t->hh >= 0 && t->hh <= 23 && t->mm >= 0 &&
           t->mm <= 59 && t->ss >= 0 && t->ss <= 59;
}

static int weekday(const struct rtc_time *t)    /* 0 Sunday; 2000-01-01 was a Saturday */
{
    int y = t->year - 2000, days = y * 365 + (y + 3) / 4 + t->day - 1;

    for (int m = 1; m < t->month; m++)
        days += month_days(t->year, m);
    return (days + 6) % 7;
}

static enum rtc_state flags_of(enum rtc_chip c, const uint8_t r[RTC_REGS])
{
    if (c == RTC_RX8130)                /* bit 0 of its flags, VBFF, is a full back-up battery: no fault */
        return r[FLAG30] & FLAG_VLF ? RTC_LOST : r[CTRL30] & (CTRL30_TEST | CTRL30_STOP) ? RTC_STOPPED : RTC_OK;
    if (r[FLAG] & FLAG_VLF)
        return RTC_LOST;
    if (r[FLAG] & FLAG_VDET)
        return RTC_LOW;
    if (r[EXT] & EXT_TEST || r[CTRL] & CTRL_RESET)
        return RTC_STOPPED;
    return RTC_OK;
}

enum rtc_state rtc_decode(enum rtc_chip c, const uint8_t r[RTC_REGS], struct rtc_time *t)
{
    enum rtc_state st = flags_of(c, r);
    struct rtc_time d = { 0 };
    int year = from_bcd(r[6]);

    memset(t, 0, sizeof *t);
    if (st != RTC_OK)
        return st;
    d.ss = from_bcd(r[0]);              /* a bit that always reads 0 makes a value out of range */
    d.mm = from_bcd(r[1]);
    d.hh = from_bcd(r[2]);
    d.day = from_bcd(r[4]);
    d.month = from_bcd(r[5]);
    d.year = year < 0 ? -1 : 2000 + year;
    if (!r[3] || r[3] & 0x80 || r[3] & (r[3] - 1) || !time_ok(&d))
        return RTC_BAD;
    while (r[3] >> d.wday != 1)
        d.wday++;
    *t = d;
    return RTC_OK;
}

int rtc_encode(const struct rtc_time *t, uint8_t r[7])
{
    if (!time_ok(t))
        return -1;
    r[0] = to_bcd(t->ss);
    r[1] = to_bcd(t->mm);
    r[2] = to_bcd(t->hh);
    r[3] = (uint8_t)(1 << weekday(t));
    r[4] = to_bcd(t->day);
    r[5] = to_bcd(t->month);
    r[6] = to_bcd(t->year - 2000);
    return 0;
}

/* the registers of the chip there is: the one that refuses the other's
 * first register is the other, asked once */
static int read_regs(uint8_t r[RTC_REGS])
{
    static const uint8_t from[] = { [RTC_RX8803] = 0x00, [RTC_RX8130] = 0x10 };

    for (int i = 0; i < 2; i++) {
        if (!i2c_read(&i2c_riic1, RX8803, &from[which], 1, r, RTC_REGS))
            return 0;
        if (i2c_riic1.refused != I2C_NO_REGISTER)
            return -1;
        which = which == RTC_RX8803 ? RTC_RX8130 : RTC_RX8803;
    }
    return -1;
}

enum rtc_state rtc_read(uint8_t r[RTC_REGS], struct rtc_time *t)
{
    uint8_t before[7];
    enum rtc_state st = RTC_BAD;

    for (int i = 0; i < 3; i++) {
        if (read_regs(r)) {
            memset(r, 0xFF, RTC_REGS);
            memset(t, 0, sizeof *t);
            return RTC_NO_ANSWER;       /* at once: a stuck bus is slow */
        }
        if ((st = rtc_decode(which, r, t)))
            return st;
        if (i && !memcmp(before, r, sizeof before))
            return RTC_OK;
        memcpy(before, r, sizeof before);
    }
    memset(t, 0, sizeof *t);
    return RTC_BAD;
}

int rtc_set(const struct rtc_time *t)
{
    uint8_t w[8] = { 0 }, r[RTC_REGS];
    struct rtc_time was;

    if (rtc_encode(t, w + 1) || rtc_read(r, &was) != RTC_OK || which != RTC_RX8803)
        return -1;
    return i2c_write(&i2c_riic1, RX8803, w, sizeof w);
}
