/* UTC now, and how good (app/utc_clock.c), on a stand-in clock chip that
 * keeps the true time + @chip_off, a stand-in GPS and settings:
 *
 * - the first power-on ever: the chip's date is there, its zone not known:
 *   no clock shows it; the GPS comes, runs on right for 5 s with a fix, and
 *   the difference is kept; no write to the chip in any of it;
 * - the next power-on: UTC from the chip in the first second, whatever zone
 *   the chip is in; the GPS takes over, and when lost runs on by the tick
 *   for 12 h, then the chip;
 * - a clock changed in stock: found and kept anew when the GPS comes, one
 *   save; the seconds' own scatter saves nothing;
 * - a chip that lost its time, stopped, does not answer, or is older than
 *   this firmware: none; tried 5 times, then once a minute;
 * - a GPS that jumps about, or without a fix, teaches nothing;
 * - Dec 31/Jan 1 and Feb 29, UTC and local;
 * - what transmits on time or checks a certificate (timeset_ok,
 *   timeset_unix) has no time from the chip;
 * - the PC's time (rtos/ontime.c, stood in for): under the GPS's, over the
 *   chip's, and over the GPS's earlier time only when it is the younger;
 *   said to be the PC's with its age; teaches the chip nothing;
 * - the network's the same way, before the PC's. */
#include "rtos.h"
#include "host.h"
#include "i2c.h"
#include "../app/utc_clock.c"

struct gps_state gps;
struct i2c_bus i2c_riic1;
static struct settings kept_set;
static int saves, set_ready, held_set, reads, writes, tz_known = 1, offset_q;
static uint32_t t0;                     /* the true UTC at tick 0 */
static int32_t chip_off;
static int chip_flags, chip_gone, gps_run, gps_late;

static uint32_t truth(void) { return t0 + host_rtos_ticks / 1000; }

/* the PC's time (rtos/ontime.c's ontime_pc): UTC @pc_unix at tick @pc_ms,
 * run on by the tick; 0 none */
static uint32_t pc_unix, pc_ms;

int ontime_pc(uint32_t *unix_s, uint32_t *age_s)
{
    uint32_t age = (host_rtos_ticks - pc_ms) / 1000;

    if (!pc_unix)
        return 0;
    *unix_s = pc_unix + age;
    *age_s = age;
    return 1;
}

/* the network's, the same */
static uint32_t net_unix, net_ms;

/* (the order of the two is tests/test_ontime.c's) */
enum ontime_src ontime_clock(uint32_t *unix_s, uint32_t *age_s)
{
    if (net_unix) {
        *age_s = (host_rtos_ticks - net_ms) / 1000;
        *unix_s = net_unix + *age_s;
        return ONTIME_NET;
    }
    return ontime_pc(unix_s, age_s) ? ONTIME_PC : ONTIME_NONE;
}

/* the PC gives its time, @wrong s from the true one (to tell it from the others) */
static void pc_gives(int wrong)
{
    pc_unix = truth() + (uint32_t)wrong;
    pc_ms = host_rtos_ticks;
}

static int whole, apart, pointed;       /* 0x52: read in one, read apart, its register address sent */

int i2c_read(struct i2c_bus *bus, uint8_t dev, const uint8_t *wr, int nw, uint8_t *buf, int n)
{
    struct timeset_tm c;
    struct rtc_time t = { 0 };

    if (dev == 0x52) {                  /* the scan's: answers its address, does not read */
        CHECK(nw == 1 || nw == -1);
        *(nw < 0 ? &apart : &whole) += 1;
        bus->refused = I2C_NO_READ;
        return -1;
    }
    if (dev != 0x32) {                  /* the scan's: another chip that answered */
        memset(buf, 0x11, (size_t)n);
        return 0;
    }
    reads++;
    if (chip_gone)
        return -1;
    timeset_civil(truth() + (uint32_t)chip_off, &c);
    t.year = c.year, t.month = c.month, t.day = c.day, t.hh = c.hh, t.mm = c.mm, t.ss = c.ss;
    memset(buf, 0, (size_t)n);
    CHECK_EQ(rtc_encode(&t, buf), 0);
    buf[14] = (uint8_t)chip_flags;
    return 0;
}

static int asked;
static int keyed_now = 1;               /* on the air at first: no scan then */
int tx_guard_keyed_now(void) { return keyed_now; }
/* asked: addresses the bus scan asked, no data */
int i2c_write(struct i2c_bus *bus, uint8_t dev, const uint8_t *wr, int nw)
{
    if (dev == 0x52 && nw) {
        CHECK_EQ(nw, 1);                /* the register's address, 0; never data */
        CHECK_EQ(wr[0], 0);
        pointed++;
        bus->refused = I2C_OK;
        return 0;
    }
    if (nw) {
        writes++;
        return 0;
    }
    asked++;
    CHECK(!keyed_now);
    CHECK(chip_gone);                   /* only when the clock chip is not there */
    CHECK(dev >= 0x08 && dev < 0x78 && dev != 0x35 && dev != 0x6B);    /* never the charger's two */
    return dev == 0x51 || dev == 0x52 ? 0 : -1;
}
void settings_read(size_t off, void *dst, size_t n) { memcpy(dst, (const char *)&kept_set + off, n); }
void settings_update(int (*fn)(struct settings *s, void *arg), void *arg) { saves += fn(&kept_set, arg) != 0; }
int settings_ready(void) { return set_ready; }
int settings_held(void) { return held_set; }
int tz_clock_known(void) { return tz_known; }
int tz_clock_offset_q(void) { return offset_q; }

/* a second goes by: the GPS's sentence (@gps_run), then the gui task's poll */
static void second(void)
{
    struct timeset_tm c;

    host_rtos_ticks += 1000;
    if (gps_run) {
        timeset_civil(truth() - (uint32_t)gps_late, &c);
        gps.on = gps.time_ok = 1;
        gps.year = c.year, gps.month = c.month, gps.day = c.day;
        gps.hh = c.hh, gps.mm = c.mm, gps.ss = c.ss;
        gps.rmc_ms = host_rtos_ticks;
    }
    utc_clock_poll();
}

static void seconds(int n) { while (n--) second(); }

/* a power-on at UTC @y..: RAM gone, the settings kept */
static void power_on(int y, int mo, int d, int hh, int mm, int ss)
{
    memset(&rule, 0, sizeof rule);
    rule.st = RTC_NOT_READ;
    memset(&gps, 0, sizeof gps);
    host_rtos_ticks = 0;
    t0 = timeset_unix_of(y, mo, d, hh, mm, ss);
    gps_run = gps_late = chip_flags = chip_gone = saves = reads = held_set = 0;
    pc_unix = net_unix = 0;             /* in RAM: gone too */
    set_ready = 1;
}

static enum utc_src src(void)
{
    struct utc_now u;

    return utc_clock_get(&u);
}

#define NEAR(a, b) CHECK((int64_t)(a) - (int64_t)(b) <= 2 && (int64_t)(b) - (int64_t)(a) <= 2)

static void gps_on(void) { gps_run = gps.fix = 1; }
static void gps_off(void) { gps_run = 0; }

static void test_first(void)
{
    char t[48];
    struct utc_now u;

    power_on(2026, 12, 25, 18, 0, 0);
    chip_off = -5 * 3600;               /* set by stock to the operator's local time */
    CHECK_EQ(src(), UTC_NONE);
    second();
    CHECK_EQ(utc_clock_get(&u), UTC_CHIP_RAW);
    NEAR(u.unix_s, truth() - 5 * 3600);
    CHECK_EQ(utc_clock_unix(), 0u);     /* not a time for anybody */
    CHECK_EQ(utc_clock_local_minutes(), -1);
    utc_clock_utc(t, sizeof t);
    CHECK_STR(t, "--");
    utc_clock_date(t, sizeof t);
    CHECK_STR(t, "--");
    utc_clock_local(t, sizeof t);
    CHECK_STR(t, "--");
    utc_clock_sync(t, sizeof t);
    CHECK_STR(t, "clock chip, zone unknown");
    CHECK_EQ(reads, 2);                 /* one look: two reads that agree */
    seconds(30);
    CHECK_EQ(reads, 2);                 /* not again each second */

    gps_on();
    seconds(4);
    CHECK_EQ(src(), UTC_GPS);
    CHECK_EQ(saves, 0);                 /* not steady yet */
    seconds(2);
    CHECK_EQ(saves, 1);
    NEAR(kept_set.rtc_off, -5 * 3600);
    NEAR(kept_set.rtc_off_at, truth());
    seconds(3600);
    CHECK_EQ(saves, 1);
    utc_clock_sync(t, sizeof t);
    CHECK_STR(t, "from the GPS");
}

static void test_next(void)
{
    char t[48];
    struct utc_now u;

    /* in every zone the chip may be in, at the edges of the calendar */
    static const int at[][6] = { { 2026, 12, 31, 23, 59, 58 }, { 2027, 1, 1, 0, 0, 0 }, { 2028, 2, 28, 23, 59, 50 },
                                 { 2028, 2, 29, 23, 59, 59 }, { 2027, 2, 28, 23, 59, 59 }, { 2028, 3, 1, 0, 0, 0 } };

    for (int k = 0; k < 6; k++)
        for (int q = -56; q <= 56; q++) {
            power_on(at[k][0], at[k][1], at[k][2], at[k][3], at[k][4], at[k][5]);
            chip_off = q * 900 + 7;
            kept_set.rtc_off = chip_off;
            kept_set.rtc_off_at = timeset_unix_of(2026, 12, 25, 0, 0, 0);
            second();
            CHECK_EQ(src(), UTC_CHIP);
            CHECK_EQ(utc_clock_unix(), truth());
        }

    /* no time for what must be right */
    power_on(2026, 12, 31, 23, 59, 50);
    chip_off = kept_set.rtc_off = 3600;
    offset_q = -20;
    seconds(20);
    CHECK(!timeset_ok(&gps, host_rtos_ticks));
    CHECK_EQ(timeset_unix(&gps, host_rtos_ticks), 0u);
    /* ... and the clocks: the new year in UTC, the old one here */
    utc_clock_date(t, sizeof t);
    CHECK_STR(t, "2027-01-01");
    utc_clock_utc(t, sizeof t);
    CHECK_STR(t, "00:00:10");
    utc_clock_local(t, sizeof t);
    CHECK_STR(t, "19:00:10 -1d");
    CHECK_EQ(utc_clock_local_minutes(), 19 * 60);
    utc_clock_sync(t, sizeof t);
    CHECK_STR(t, "from the clock chip");
    offset_q = 23;
    utc_clock_local(t, sizeof t);
    CHECK_STR(t, "05:45:10");
    tz_known = 0;                       /* Auto, no fix yet: UTC shown, no made-up local time */
    utc_clock_local(t, sizeof t);
    CHECK_STR(t, "--");
    CHECK_EQ(utc_clock_local_minutes(), -1);
    utc_clock_utc(t, sizeof t);
    CHECK_STR(t, "00:00:10");
    tz_known = 1;
    offset_q = 0;

    /* the GPS takes over at once, and is lost again */
    gps_on();
    seconds(10);
    CHECK_EQ(src(), UTC_GPS);
    CHECK_EQ(saves, 0);
    gps_off();
    seconds(3);
    CHECK_EQ(src(), UTC_GPS);
    seconds(60);
    CHECK_EQ(utc_clock_get(&u), UTC_HELD);
    NEAR(u.unix_s, truth());
    CHECK_EQ(u.age_s, 60);
    CHECK(!timeset_ok(&gps, host_rtos_ticks));
    utc_clock_sync(t, sizeof t);
    CHECK_STR(t, "runs on, GPS lost 60 s");
    seconds(12 * 3600);
    CHECK_EQ(utc_clock_get(&u), UTC_CHIP);
    NEAR(u.unix_s, truth());
}

static void test_changed(void)
{
    /* the operator set stock's clock to another zone meanwhile */
    power_on(2027, 3, 14, 12, 0, 0);
    chip_off = 0;
    kept_set.rtc_off = 3600;
    kept_set.rtc_off_at = timeset_unix_of(2026, 12, 25, 0, 0, 0);
    second();
    CHECK_EQ(src(), UTC_CHIP);          /* an hour wrong, and cannot know: so "check time" */
    gps_on();
    second();
    CHECK_EQ(src(), UTC_GPS);
    CHECK_EQ(utc_clock_unix(), truth());
    seconds(10);
    CHECK_EQ(saves, 1);
    NEAR(kept_set.rtc_off, 0);
    CHECK(truth() - kept_set.rtc_off_at <= 10);

    /* the sentence a second late, the chip a second off: nothing saved */
    power_on(2027, 3, 15, 12, 0, 0);
    chip_off = 1;
    kept_set.rtc_off = 0;
    gps_on();
    gps_late = 1;
    seconds(1300);
    CHECK_EQ(saves, 0);

    /* the settings not to be changed (a copy loaded), or not read yet */
    power_on(2027, 3, 15, 12, 0, 0);
    chip_off = 7200;
    kept_set.rtc_off = 0;
    held_set = 1;
    gps_on();
    seconds(20);
    CHECK_EQ(saves, 0);
    held_set = 0;
    set_ready = 0;
    seconds(20);
    CHECK_EQ(saves, 0);
    set_ready = 1;
    second();
    CHECK_EQ(saves, 1);
    CHECK_EQ(kept_set.rtc_off, 7200);

    /* damaged bytes, or another branch's: as never learned */
    power_on(2027, 3, 15, 12, 0, 0);
    chip_off = 0;
    memset(&kept_set.rtc_off, 0xFF, 8);
    second();
    CHECK_EQ(src(), UTC_CHIP_RAW);
    kept_set.rtc_off = 0;
    kept_set.rtc_off_at = 0;
    CHECK_EQ(src(), UTC_CHIP_RAW);
}

static void test_bad_chip(void)
{
    char t[48];

    kept_set.rtc_off = 0;
    kept_set.rtc_off_at = timeset_unix_of(2026, 12, 25, 0, 0, 0);
    chip_off = 0;
    for (int k = 0; k < 4; k++) {
        power_on(2027, 5, 1, 12, 0, 0);
        chip_flags = k == 0 ? 2 : k == 1 ? 1 : 0;       /* VLF, VDET */
        chip_gone = k == 2;
        if (k == 3)
            t0 = timeset_unix_of(2020, 1, 1, 0, 0, 0);  /* it runs, and was never set */
        seconds(60);
        CHECK_EQ(src(), UTC_NONE);
        CHECK_EQ(utc_clock_unix(), 0u);
        utc_clock_sync(t, sizeof t);
        CHECK_STR(t, "GPS off");
    }
    /* no answer: 5 tries, then one a minute */
    power_on(2027, 5, 1, 12, 0, 0);
    chip_gone = 1;
    seconds(50);
    CHECK_EQ(reads, 5);
    CHECK_EQ(asked, 0);                 /* transmitting: the bus is not scanned */
    keyed_now = 0;
    seconds(600);
    CHECK_EQ(asked, 0x78 - 0x08 - 2);   /* over: scanned */
    CHECK_EQ(whole, 1);                 /* the one that did not read: asked again, two other ways */
    CHECK_EQ(pointed, 1);
    CHECK_EQ(apart, 2);
    CHECK(reads >= 14 && reads <= 16);
    chip_gone = 0;                      /* and it comes back */
    seconds(61);
    CHECK_EQ(src(), UTC_CHIP);
    /* a chip never set, years behind: the GPS makes it useful all the same */
    power_on(2027, 5, 1, 12, 0, 0);
    chip_off = (int32_t)(timeset_unix_of(2020, 1, 9, 3, 0, 0) - t0);
    gps_on();
    seconds(10);
    CHECK_EQ(saves, 1);
    power_on(2027, 5, 2, 12, 0, 0);
    second();
    CHECK_EQ(src(), UTC_CHIP);
    NEAR(utc_clock_unix(), truth());
    /* the tick's wrap */
    host_rtos_ticks = 0xFFFFF000u;
    memset(&rule, 0, sizeof rule);
    t0 -= 0xFFFFF000u / 1000;
    second();
    CHECK_EQ(src(), UTC_CHIP);
}

static void test_bad_gps(void)
{
    power_on(2027, 6, 1, 12, 0, 0);
    chip_off = 0;
    memset(&kept_set.rtc_off, 0, 8);
    gps_run = 1;                        /* a time, but no fix: the receiver's own clock, perhaps */
    seconds(60);
    CHECK_EQ(saves, 0);
    gps.fix = 1;
    for (int i = 0; i < 30; i++) {      /* jumping about */
        gps_late = i % 3 * 10;
        second();
    }
    CHECK_EQ(saves, 0);
    gps_late = 0;
    seconds(6);
    CHECK_EQ(saves, 1);
    NEAR(kept_set.rtc_off, 0);
}

/* the setting of the chip: its rule alone, as it is switched off */
static void test_set_rule(void)
{
    struct utc_rule r = { .st = RTC_OK, .learned = 1, .steady = UTC_STEADY };
    uint32_t to, g = timeset_unix_of(2027, 1, 1, 0, 0, 0);

    CHECK_EQ(UTC_CLOCK_SET_CHIP, 0);    /* the owner's decision */
    r.off = 1;
    CHECK(!utc_rule_set(&r, g, 0, &to));
    r.off = -5 * 3600 + 40;             /* local time, 40 s fast: stays local time */
    CHECK(utc_rule_set(&r, g, 0, &to));
    CHECK_EQ(to, g - 5 * 3600);
    r.off = 20700 - 300;                /* UTC+05:45, 5 min slow */
    CHECK(utc_rule_set(&r, g, 0, &to));
    CHECK_EQ(to, g + 20700);
    r.off = -400 * 86400;               /* never set: UTC */
    CHECK(utc_rule_set(&r, g, 0, &to));
    CHECK_EQ(to, g);
    r.was_set = 1;
    CHECK(!utc_rule_set(&r, g, UTC_SET_MS - 1, &to));   /* once a day */
    CHECK(utc_rule_set(&r, g, UTC_SET_MS, &to));
    r.steady = UTC_STEADY - 1;
    CHECK(!utc_rule_set(&r, g, UTC_SET_MS, &to));
    r.steady = UTC_STEADY;
    r.st = RTC_LOST;
    CHECK(!utc_rule_set(&r, g, UTC_SET_MS, &to));
}

static void test_console(void)
{
    power_on(2026, 12, 25, 18, 0, 0);
    chip_off = -18000;
    kept_set.rtc_off = -18000;
    kept_set.rtc_off_at = t0;
    second();
    host_text_clear();
    gps_cmd_clock();
    CHECK(host_text_has("clock chip RX-8803: ok; registers"));
    CHECK(host_text_has("VLF 0, VDET 0"));
    CHECK(host_text_has("it says 2026-12-25 13:00:01, weekday 5"));
    CHECK(host_text_has("chip - UTC: -18000 s, kept since 2026-12-25"));
    CHECK(host_text_has("time now: from the clock chip, 2026-12-25 18:00:"));
}

/* the PC's time in its place */
static void test_pc(void)
{
    static const enum utc_src under[] = { UTC_NONE, UTC_CHIP_RAW, UTC_CHIP };
    struct utc_now u;
    char t[48];

    /* the rule: over none and the chip; under the GPS; against the GPS's
     * earlier time the younger wins, that one when they are as old */
    for (unsigned i = 0; i < sizeof under / sizeof under[0]; i++) {
        u = (struct utc_now){ .src = under[i], .unix_s = 1000 };
        CHECK_EQ(utc_rule_pc(&u, 0, 0), under[i]);      /* no PC's time: as it was */
        CHECK_EQ(u.unix_s, 1000u);
        CHECK_EQ(utc_rule_pc(&u, 2000, 40000), UTC_PC);
        CHECK(u.src == UTC_PC && u.unix_s == 2000 && u.age_s == 40000);
    }
    u = (struct utc_now){ .src = UTC_GPS, .unix_s = 1000 };
    CHECK_EQ(utc_rule_pc(&u, 2000, 0), UTC_GPS);
    CHECK(u.src == UTC_GPS && u.unix_s == 1000 && u.age_s == 0);
    u = (struct utc_now){ .src = UTC_HELD, .unix_s = 1000, .age_s = 60 };
    CHECK_EQ(utc_rule_pc(&u, 2000, 61), UTC_HELD);
    CHECK_EQ(utc_rule_pc(&u, 2000, 60), UTC_HELD);
    CHECK(u.unix_s == 1000 && u.age_s == 60);
    CHECK_EQ(utc_rule_pc(&u, 2000, 59), UTC_PC);
    CHECK(u.unix_s == 2000 && u.age_s == 59);

    /* the first power-on ever, indoors: the chip's zone not known, no time;
     * the PC gives one */
    power_on(2027, 1, 1, 15, 0, 0);
    chip_off = -18000;
    kept_set.rtc_off = 0;
    kept_set.rtc_off_at = 0;
    offset_q = -20;
    seconds(5);
    CHECK_EQ(src(), UTC_CHIP_RAW);
    CHECK_EQ(utc_clock_unix(), 0u);
    pc_gives(0);
    CHECK_EQ(utc_clock_get(&u), UTC_PC);
    CHECK_EQ(u.unix_s, truth());
    CHECK_EQ(u.age_s, 0u);
    CHECK_EQ(utc_clock_unix(), truth());
    utc_clock_sync(t, sizeof t);
    CHECK_STR(t, "PC time, 0 min old");
    seconds(12 * 60 + 5);
    CHECK_EQ(utc_clock_get(&u), UTC_PC);
    CHECK_EQ(u.unix_s, truth());
    utc_clock_sync(t, sizeof t);
    CHECK_STR(t, "PC time, 12 min old");
    utc_clock_date(t, sizeof t);
    CHECK_STR(t, "2027-01-01");
    utc_clock_utc(t, sizeof t);
    CHECK_STR(t, "15:12:10");
    utc_clock_local(t, sizeof t);
    CHECK_STR(t, "10:12:10");
    CHECK_EQ(utc_clock_local_minutes(), 10 * 60 + 12);
    tz_known = 0;                       /* Auto, no fix yet: UTC shown, no made-up local time */
    utc_clock_local(t, sizeof t);
    CHECK_STR(t, "--");
    CHECK_EQ(utc_clock_local_minutes(), -1);
    tz_known = 1;
    offset_q = 0;
    /* the console's "gps" says whose */
    host_text_clear();
    gps_cmd_clock();
    CHECK(host_text_has("time now: from the PC (over USB, 12 min old), 2027-01-01 15:12:"));
    /* what asks the GPS alone has nothing of it */
    CHECK(!timeset_ok(&gps, host_rtos_ticks));
    CHECK_EQ(timeset_unix(&gps, host_rtos_ticks), 0u);
    /* it teaches the chip nothing: no difference learned, nothing saved */
    CHECK(!rule.learned);
    CHECK_EQ(saves, 0);
    /* the PC's gone (12 hours: ontime.c forgets it): as before it came */
    pc_unix = 0;
    CHECK_EQ(src(), UTC_CHIP_RAW);
    CHECK_EQ(utc_clock_unix(), 0u);

    /* the chip's difference known: the PC's all the same (7 s out, to tell them apart) */
    power_on(2027, 1, 1, 15, 0, 0);
    chip_off = kept_set.rtc_off = -18000;
    kept_set.rtc_off_at = timeset_unix_of(2026, 12, 25, 0, 0, 0);
    seconds(5);
    CHECK_EQ(src(), UTC_CHIP);
    CHECK_EQ(utc_clock_unix(), truth());
    pc_gives(7);
    CHECK_EQ(src(), UTC_PC);
    CHECK_EQ(utc_clock_unix(), truth() + 7);
    /* the GPS comes: the GPS's, at once */
    gps_on();
    seconds(2);
    CHECK_EQ(utc_clock_get(&u), UTC_GPS);
    CHECK_EQ(u.unix_s, truth());
    utc_clock_sync(t, sizeof t);
    CHECK_STR(t, "from the GPS");
    /* lost again: the GPS's earlier time is the younger, so that one */
    seconds(8);
    gps_off();
    seconds(63);                        /* current for 3 s after its last sentence */
    CHECK_EQ(utc_clock_get(&u), UTC_HELD);
    NEAR(u.unix_s, truth());
    utc_clock_sync(t, sizeof t);
    CHECK_STR(t, "runs on, GPS lost 60 s");
    /* the PC gives it anew: now the PC's is the younger */
    pc_gives(7);
    seconds(30);
    CHECK_EQ(utc_clock_get(&u), UTC_PC);
    CHECK_EQ(u.unix_s, truth() + 7);
    CHECK_EQ(u.age_s, 30u);
    utc_clock_sync(t, sizeof t);
    CHECK_STR(t, "PC time, 0 min old");
    /* the difference the GPS taught the chip is the GPS's, not the PC's */
    CHECK_EQ(kept_set.rtc_off, -18000);
    pc_unix = 0;
}

/* the network's time in its place */
static void test_net(void)
{
    struct utc_now u;
    char t[48];

    u = (struct utc_now){ .src = UTC_CHIP, .unix_s = 1000 };
    CHECK_EQ(utc_rule_net(&u, 0, 0), UTC_CHIP);
    CHECK_EQ(utc_rule_net(&u, 2000, 40), UTC_NET);
    CHECK(u.unix_s == 2000 && u.age_s == 40);
    u = (struct utc_now){ .src = UTC_GPS, .unix_s = 1000 };
    CHECK_EQ(utc_rule_net(&u, 2000, 0), UTC_GPS);
    u = (struct utc_now){ .src = UTC_HELD, .unix_s = 1000, .age_s = 60 };
    CHECK_EQ(utc_rule_net(&u, 2000, 60), UTC_HELD);
    CHECK_EQ(utc_rule_net(&u, 2000, 59), UTC_NET);

    power_on(2027, 1, 1, 15, 0, 0);
    chip_off = kept_set.rtc_off = -18000;
    kept_set.rtc_off_at = timeset_unix_of(2026, 12, 25, 0, 0, 0);
    offset_q = -20;
    seconds(5);
    CHECK_EQ(src(), UTC_CHIP);
    pc_gives(7);
    net_unix = truth() + 3;             /* each a little wrong: whose it is can be seen */
    net_ms = host_rtos_ticks;
    CHECK_EQ(utc_clock_get(&u), UTC_NET);
    CHECK_EQ(u.unix_s, truth() + 3);
    CHECK_EQ(utc_clock_unix(), truth() + 3);
    seconds(12 * 60);
    utc_clock_sync(t, sizeof t);
    CHECK_STR(t, "Network time, 12 min old");
    utc_clock_local(t, sizeof t);
    CHECK_STR(t, "10:12:08");
    tz_known = 0;
    utc_clock_local(t, sizeof t);
    CHECK_STR(t, "--");
    tz_known = 1;
    host_text_clear();
    gps_cmd_clock();
    CHECK(host_text_has("time now: from the network (NTP, 12 min old), 2027-01-01 15:12:"));
    /* what asks the GPS alone has nothing of it; the chip learns nothing */
    CHECK(!timeset_ok(&gps, host_rtos_ticks));
    CHECK_EQ(timeset_unix(&gps, host_rtos_ticks), 0u);
    CHECK_EQ(saves, 0);
    gps_on();
    seconds(2);
    CHECK_EQ(utc_clock_get(&u), UTC_GPS);
    CHECK_EQ(u.unix_s, truth());
    offset_q = 0;
    net_unix = pc_unix = 0;
}

int main(void)
{
    test_first();
    test_next();
    test_changed();
    test_bad_chip();
    test_bad_gps();
    test_set_rule();
    test_console();
    test_pc();
    test_net();
    CHECK_EQ(writes, 0);                /* nothing was ever written to the chip */
    CHECK_EQ(asked, 0x78 - 0x08 - 2);   /* the bus scanned, once however often it did not answer */
    return check_done("test_utc_clock");
}
