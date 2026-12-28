/* The clock chip (drivers/rtc_rx8803.c), its registers on a stand-in bus:
 * - every field decoded and checked: BCD digits over 9, values over and
 *   under, the weekday one bit alone, 0x00 and 0xFF everywhere, February 29
 *   in leap years only, 2000..2099;
 * - its flags: VLF, VDET, RESET, TEST: never a time;
 * - every day of 2000..2099 encoded and decoded back, the weekday right;
 * - the read: two alike in a row, the second's change between them, a bus
 *   that does not answer (one try, no more), one that gives rubbish;
 * - set: the seven time registers in one write, only on a chip that runs. */
#include <stddef.h>
#include "host.h"
#include "i2c.h"
#include "lib.h"
#include "../drivers/rtc_rx8803.c"

struct i2c_bus i2c_riic1;
static uint8_t script[8][RTC_REGS], wrote[16];
static int n_script, reads, silent, writes, wrote_n, refusals;
static int first;                       /* the chip's first register: 0 RX-8803, 0x10 RX8130CE, -1 refuses both */

int i2c_read(struct i2c_bus *bus, uint8_t dev, const uint8_t *wr, int nw, uint8_t *buf, int n)
{
    CHECK(bus == &i2c_riic1);
    CHECK_EQ(dev, 0x32);
    CHECK_EQ(nw, 1);
    CHECK_EQ(n, RTC_REGS);
    bus->refused = I2C_OK;
    if (silent) {
        reads++;
        bus->refused = I2C_NO_ADDRESS;
        return -1;
    }
    if (wr[0] != first) {               /* the other chip's register */
        CHECK(wr[0] == 0 || wr[0] == 0x10);
        refusals++;
        bus->refused = I2C_NO_REGISTER;
        return -1;
    }
    reads++;
    memcpy(buf, script[reads <= n_script ? reads - 1 : n_script - 1], (size_t)n);
    return 0;
}

int i2c_write(struct i2c_bus *bus, uint8_t dev, const uint8_t *wr, int nw)
{
    CHECK_EQ(dev, 0x32);
    writes++;
    wrote_n = nw;
    memcpy(wrote, wr, (size_t)nw);
    return 0;
}

static const uint8_t good[RTC_REGS] = { 0x56, 0x34, 0x12, 0x20, 0x25, 0x12, 0x26, 0, 0, 0, 0, 0, 0, 0, 0, 0x40 };

/* good[] with register @i = @v: what it decodes to */
static enum rtc_state with(int i, int v)
{
    uint8_t r[RTC_REGS];
    struct rtc_time t;
    enum rtc_state st;

    memcpy(r, good, sizeof r);
    r[i] = (uint8_t)v;
    st = rtc_decode(RTC_RX8803, r, &t);
    if (st != RTC_OK)
        CHECK(!t.year && !t.month && !t.day);   /* nothing half read is given */
    return st;
}

static enum rtc_state date(int y, int m, int d)     /* BCD */
{
    uint8_t r[RTC_REGS];
    struct rtc_time t;

    memcpy(r, good, sizeof r);
    r[6] = (uint8_t)y, r[5] = (uint8_t)m, r[4] = (uint8_t)d;
    return rtc_decode(RTC_RX8803, r, &t);
}

static void test_decode(void)
{
    struct rtc_time t;
    uint8_t all[RTC_REGS];
    int ok = 0;

    CHECK_EQ(rtc_decode(RTC_RX8803, good, &t), RTC_OK);
    CHECK_EQ(t.year, 2026);
    CHECK_EQ(t.month, 12);
    CHECK_EQ(t.day, 25);
    CHECK_EQ(t.hh, 12);
    CHECK_EQ(t.mm, 34);
    CHECK_EQ(t.ss, 56);
    CHECK_EQ(t.wday, 5);                /* a Friday */

    /* each register, all 256 values: exactly the real ones pass */
    for (int v = 0; v < 256; v++) {
        int lo = v & 15, hi = v >> 4, n = hi * 10 + lo, bcd = lo <= 9 && hi <= 9;

        CHECK_EQ(with(0, v) == RTC_OK, bcd && n <= 59);
        CHECK_EQ(with(1, v) == RTC_OK, bcd && n <= 59);
        CHECK_EQ(with(2, v) == RTC_OK, bcd && n <= 23);
        CHECK_EQ(with(4, v) == RTC_OK, bcd && n >= 1 && n <= 31);
        CHECK_EQ(with(5, v) == RTC_OK, bcd && n >= 1 && n <= 12);
        CHECK_EQ(with(6, v) == RTC_OK, bcd);
        ok += with(3, v) == RTC_OK;
    }
    CHECK_EQ(ok, 7);                    /* the weekday: 01 02 04 .. 40 */
    CHECK_EQ(with(3, 0x00), RTC_BAD);
    CHECK_EQ(with(3, 0x03), RTC_BAD);
    CHECK_EQ(with(3, 0x80), RTC_BAD);

    /* the calendar */
    CHECK_EQ(date(0x28, 0x02, 0x29), RTC_OK);
    CHECK_EQ(date(0x26, 0x02, 0x29), RTC_BAD);
    CHECK_EQ(date(0x26, 0x02, 0x28), RTC_OK);
    CHECK_EQ(date(0x00, 0x02, 0x29), RTC_OK);
    CHECK_EQ(date(0x28, 0x02, 0x30), RTC_BAD);
    CHECK_EQ(date(0x26, 0x04, 0x31), RTC_BAD);
    CHECK_EQ(date(0x26, 0x12, 0x31), RTC_OK);
    CHECK_EQ(date(0x27, 0x01, 0x01), RTC_OK);
    CHECK_EQ(date(0x26, 0x13, 0x01), RTC_BAD);

    /* the flags */
    CHECK_EQ(with(0x0E, 0x02), RTC_LOST);
    CHECK_EQ(with(0x0E, 0x01), RTC_LOW);
    CHECK_EQ(with(0x0E, 0x03), RTC_LOST);
    CHECK_EQ(with(0x0E, 0x3C), RTC_OK);     /* UF TF AF EVF: interrupts', not the time's */
    CHECK_EQ(with(0x0F, 0x01), RTC_STOPPED);
    CHECK_EQ(with(0x0D, 0x80), RTC_STOPPED);

    /* a bus stuck high or low */
    memset(all, 0xFF, sizeof all);
    CHECK(rtc_decode(RTC_RX8803, all, &t) != RTC_OK);
    memset(all, 0, sizeof all);
    CHECK_EQ(rtc_decode(RTC_RX8803, all, &t), RTC_BAD);
    for (int s = RTC_OK; s <= RTC_BAD; s++)
        CHECK(rtc_state_text((enum rtc_state)s)[0] != '?');
}

static void test_round(void)
{
    static const uint8_t mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int wday = 6, days = 0;             /* 2000-01-01: a Saturday */
    struct rtc_time t = { 0 }, u;
    uint8_t r[RTC_REGS] = { 0 };

    for (t.year = 2000; t.year <= 2099; t.year++)
        for (t.month = 1; t.month <= 12; t.month++)
            for (t.day = 1; t.day <= mdays[t.month - 1] + (t.month == 2 && t.year % 4 == 0); t.day++) {
                t.hh = days % 24, t.mm = days % 60, t.ss = days % 59;
                if (rtc_encode(&t, r) || rtc_decode(RTC_RX8803, r, &u) != RTC_OK || u.year != t.year || u.month != t.month ||
                    u.day != t.day || u.hh != t.hh || u.mm != t.mm || u.ss != t.ss || u.wday != wday) {
                    CHECK(!"a day did not come back");
                    return;
                }
                wday = (wday + 1) % 7;
                days++;
            }
    CHECK_EQ(days, 36525);
    t = (struct rtc_time){ .year = 2027, .month = 2, .day = 29 };
    CHECK_EQ(rtc_encode(&t, r), -1);
    t = (struct rtc_time){ .year = 2100, .month = 1, .day = 1 };
    CHECK_EQ(rtc_encode(&t, r), -1);
    t = (struct rtc_time){ .year = 2026, .month = 1, .day = 1, .ss = 60 };
    CHECK_EQ(rtc_encode(&t, r), -1);
}

static enum rtc_state read_with(int n, struct rtc_time *t)
{
    uint8_t r[RTC_REGS];

    n_script = n;
    reads = 0;
    return rtc_read(r, t);
}

static void test_read(void)
{
    struct rtc_time t;

    for (int i = 0; i < 8; i++)
        memcpy(script[i], good, sizeof good);
    CHECK_EQ(read_with(1, &t), RTC_OK);
    CHECK_EQ(reads, 2);
    CHECK_EQ(t.ss, 56);
    /* 23:59:59 on December 31 torn: the seconds and minutes of the new year,
     * the date of the old; the next two agree */
    memcpy(script[0], (uint8_t[7]){ 0x00, 0x00, 0x00, 0x10, 0x31, 0x12, 0x26 }, 7);
    memcpy(script[1], (uint8_t[7]){ 0x00, 0x00, 0x00, 0x20, 0x01, 0x01, 0x27 }, 7);
    memcpy(script[2], script[1], 7);
    CHECK_EQ(read_with(3, &t), RTC_OK);
    CHECK_EQ(reads, 3);
    CHECK(t.year == 2027 && t.month == 1 && t.day == 1 && !t.hh && !t.mm && !t.ss);
    /* never two alike: no time, and no more than three reads */
    script[2][0] = 0x07;
    CHECK_EQ(read_with(3, &t), RTC_BAD);
    CHECK_EQ(reads, 3);
    CHECK_EQ(t.year, 0);
    /* the flag comes up in the second read */
    memcpy(script[0], good, sizeof good);
    memcpy(script[1], good, sizeof good);
    script[1][14] = 0x02;
    CHECK_EQ(read_with(2, &t), RTC_LOST);
    CHECK_EQ(t.year, 0);
    /* nobody there: asked once, not three times (a stuck bus is slow) */
    silent = 1;
    CHECK_EQ(read_with(1, &t), RTC_NO_ANSWER);
    CHECK_EQ(reads, 1);
    CHECK_EQ(writes, 0);                /* reading writes nothing */
    silent = 0;
}

static void test_set(void)
{
    struct rtc_time t = { .year = 2028, .month = 2, .day = 29, .hh = 23, .mm = 59, .ss = 7 };

    memcpy(script[0], good, sizeof good);
    n_script = 1;
    writes = 0;
    CHECK_EQ(rtc_set(&t), 0);
    CHECK_EQ(writes, 1);
    CHECK_EQ(wrote_n, 8);               /* the register, then 00..06: nothing after them */
    CHECK(!memcmp(wrote, (uint8_t[8]){ 0, 0x07, 0x59, 0x23, 0x04, 0x29, 0x02, 0x28 }, 8));
    script[0][14] = 0x02;               /* it lost its time: stock's to start again */
    CHECK_EQ(rtc_set(&t), -1);
    silent = 1;
    CHECK_EQ(rtc_set(&t), -1);
    silent = 0;
    t.month = 13;
    CHECK_EQ(rtc_set(&t), -1);
    CHECK_EQ(writes, 1);
}

/* the RX8130CE: as read from the radio on 2026-12-28, 04:34:29 UTC, and its
 * flags */
static void test_rx8130(void)
{
    static const uint8_t real[RTC_REGS] = { 0x29, 0x34, 0x04, 0x02, 0x28, 0x12, 0x26, 0x00,
                                            0x09, 0x30, 0x48, 0x01, 0xD0, 0x3C, 0x00, 0x10 };
    uint8_t r[RTC_REGS];
    struct rtc_time t;

    CHECK_EQ(rtc_decode(RTC_RX8130, real, &t), RTC_OK);
    CHECK(t.year == 2026 && t.month == 12 && t.day == 28 && t.hh == 4 && t.mm == 34 && t.ss == 29 && t.wday == 1);
    for (int i = 7; i < RTC_REGS; i++)  /* every bit after the time: only VLF, TEST and STOP matter */
        for (int b = 0; b < 8; b++) {
            memcpy(r, real, sizeof r);
            r[i] ^= (uint8_t)(1 << b);
            CHECK_EQ(rtc_decode(RTC_RX8130, r, &t), i == 13 && b == 1 ? RTC_LOST :
                     i == 14 && b >= 6 ? RTC_STOPPED : RTC_OK);
        }
    /* found by the refusal, once; asked straight after that */
    for (int i = 0; i < 8; i++)
        memcpy(script[i], real, sizeof real);
    first = 0x10;
    refusals = writes = 0;
    CHECK_EQ(read_with(1, &t), RTC_OK);
    CHECK_EQ(rtc_chip(), RTC_RX8130);
    CHECK_EQ(refusals, 1);
    CHECK_EQ(t.day, 28);
    CHECK_EQ(read_with(1, &t), RTC_OK);
    CHECK_EQ(refusals, 1);
    CHECK_EQ(rtc_set(&t), -1);          /* never written */
    CHECK_EQ(writes, 0);
    /* no answer at all: still the RX8130 the next time */
    silent = 1;
    CHECK_EQ(read_with(1, &t), RTC_NO_ANSWER);
    CHECK_EQ(reads, 1);
    silent = 0;
    CHECK_EQ(rtc_chip(), RTC_RX8130);
    /* one that refuses both: two asks, no more */
    first = -1;
    refusals = 0;
    CHECK_EQ(read_with(1, &t), RTC_NO_ANSWER);
    CHECK_EQ(refusals, 2);
    /* and back to the other */
    first = 0;
    memcpy(script[0], good, sizeof good);
    CHECK_EQ(read_with(1, &t), RTC_OK);
    CHECK_EQ(rtc_chip(), RTC_RX8803);
}

int main(void)
{
    test_rx8130();

    test_decode();
    test_round();
    test_read();
    test_set();
    return check_done("test_rtc_rx8803");
}
