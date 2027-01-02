/* UTC now, and how good: see utc_clock.h */
#define LOG_TAG "clock"
#include <stddef.h>
#include "FreeRTOS.h"
#include "task.h"
#include "gps.h"
#include "i2c.h"
#include "lang.h"
#include "lib.h"
#include "log.h"
#include "ntp_text.h"
#include "ontime.h"
#include "remote.h"
#include "settings.h"
#include "timeset.h"
#include "tx_guard.h"
#include "tz_clock.h"
#include "utc_clock.h"

/* -------------------------------------------------------------- the rule */

#define AT_MIN 1735689600u              /* 2025-01-01: no kept difference is older */
#define AT_MAX 4102444800u              /* 2100-01-01 */
#define OFF_MAX (1 << 30)               /* s: a chip as far off as that is not to be reckoned with */
#define ZONE_MAX (14 * 3600)            /* UTC-14:00 .. UTC+14:00 */

int utc_off_ok(const struct utc_off *k)
{
    return k->at >= AT_MIN && k->at < AT_MAX && k->off > -OFF_MAX && k->off < OFF_MAX;
}

static int64_t raw_now(const struct utc_rule *r, uint32_t now_ms)
{
    return (int64_t)r->raw + (now_ms - r->raw_ms) / 1000;
}

enum utc_src utc_rule_now(struct utc_rule *r, uint32_t gps, const struct utc_off *k, uint32_t oldest,
                          uint32_t now_ms, struct utc_now *o)
{
    memset(o, 0, sizeof *o);
    if (gps) {
        r->held = gps;
        r->held_ms = now_ms;
        r->have_held = 1;
        o->unix_s = gps;
        return o->src = UTC_GPS;
    }
    if (r->have_held && now_ms - r->held_ms < UTC_HOLD_MS) {
        o->age_s = (now_ms - r->held_ms) / 1000;
        o->unix_s = r->held + o->age_s;
        return o->src = UTC_HELD;
    }
    if (r->have_raw && now_ms - r->raw_ms < UTC_RAW_MS) {
        int64_t raw = raw_now(r, now_ms), t;

        if (r->learned || utc_off_ok(k)) {
            t = raw - (r->learned ? r->off : k->off);
            if (t >= oldest && t < AT_MAX) {
                o->unix_s = (uint32_t)t;
                return o->src = UTC_CHIP;
            }
        }
        if (raw >= oldest && raw < AT_MAX) {
            o->unix_s = (uint32_t)raw;
            return o->src = UTC_CHIP_RAW;
        }
    }
    return o->src = UTC_NONE;
}

static enum utc_src given(struct utc_now *o, enum utc_src by, uint32_t unix_s, uint32_t age_s)
{
    if (unix_s && (o->src < UTC_HELD || (o->src == UTC_HELD && age_s < o->age_s))) {
        o->src = by;
        o->unix_s = unix_s;
        o->age_s = age_s;
    }
    return o->src;
}

enum utc_src utc_rule_pc(struct utc_now *o, uint32_t pc, uint32_t pc_age_s)
{
    return given(o, UTC_PC, pc, pc_age_s);
}

enum utc_src utc_rule_net(struct utc_now *o, uint32_t net, uint32_t net_age_s)
{
    return given(o, UTC_NET, net, net_age_s);
}

void utc_rule_steady(struct utc_rule *r, uint32_t gps, uint32_t now_ms)
{
    int64_t d = (int64_t)gps - r->last - (now_ms - r->last_ms) / 1000;

    if (!gps)
        r->steady = 0;
    else if (!r->steady || d < -1 || d > 1)
        r->steady = 1;
    else if (r->steady < UTC_STEADY)
        r->steady++;
    r->last = gps;
    r->last_ms = now_ms;
}

int utc_rule_due(const struct utc_rule *r, uint32_t now_ms)
{
    uint32_t since = now_ms - r->asked_ms;

    if (!r->asked)
        return 1;
    if (r->fails)
        return r->fails < UTC_TRIES || since >= UTC_RETRY_MS;
    return since >= UTC_READ_MS || (!r->compared && r->steady >= UTC_STEADY);
}

int utc_rule_take(struct utc_rule *r, enum rtc_state st, const struct rtc_time *t, uint32_t gps,
                  uint32_t now_ms)
{
    uint32_t raw = st == RTC_OK ? timeset_unix_of(t->year, t->month, t->day, t->hh, t->mm, t->ss) : 0;
    int64_t d;

    r->st = st;
    r->asked = 1;
    r->asked_ms = now_ms;
    if (!raw) {
        if (r->fails < UTC_TRIES)
            r->fails++;
        return 0;                       /* a good one before it runs on by the tick */
    }
    r->fails = 0;
    r->have_raw = 1;
    r->raw = raw;
    r->raw_ms = now_ms;
    if (!gps || r->steady < UTC_STEADY)
        return 0;
    r->compared = 1;
    d = (int64_t)raw - gps;
    if (d <= -OFF_MAX || d >= OFF_MAX) {
        r->learned = 0;
        return 0;
    }
    if (r->learned && d - r->off < 2 && d - r->off > -2)
        return 0;                       /* the seconds' own scatter */
    r->off = (int32_t)d;
    r->learned = 1;
    return 1;
}

int utc_rule_keep(const struct utc_rule *r, const struct utc_off *k)
{
    int64_t d = (int64_t)r->off - k->off;

    return r->learned && (!utc_off_ok(k) || d >= UTC_KEEP_S || d <= -UTC_KEEP_S);
}

int utc_rule_set(const struct utc_rule *r, uint32_t gps, uint32_t now_ms, uint32_t *to)
{
    int32_t zone, err;

    if (!r->learned || !gps || r->steady < UTC_STEADY || r->st != RTC_OK ||
        (r->was_set && now_ms - r->set_ms < UTC_SET_MS))
        return 0;
    zone = (r->off + (r->off < 0 ? -450 : 450)) / 900 * 900;    /* to the quarter hour */
    if (zone > ZONE_MAX || zone < -ZONE_MAX)
        zone = 0;                       /* no zone at all: UTC */
    err = r->off - zone;
    if (err < UTC_SET_S && err > -UTC_SET_S)
        return 0;
    *to = gps + (uint32_t)zone;
    return 1;
}

/* ------------------------------------------------------------- the radio */

static struct utc_rule rule = { .st = RTC_NOT_READ };   /* under a critical section */
static uint8_t regs[RTC_REGS];                  /* the chip's as last read */
static struct rtc_time chip;                    /* ... decoded */
static volatile int read_wanted;                /* the console's: the gui task reads */

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;  /* as gps.c's */
}

/* No chip time before this firmware was built is believed (a day less, as
 * the chip may be in a zone behind): its __DATE__, "Dec 25 2026" */
static uint32_t not_before(void)
{
#ifdef UTC_CLOCK_FLOOR
    return UTC_CLOCK_FLOOR;             /* the simulator's and the tests' */
#else
    static const char built[] = __DATE__, names[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    int m = 0;

    while (m < 11 && memcmp(names + 3 * m, built, 3))
        m++;
    return timeset_unix_of((built[7] - '0') * 1000 + (built[8] - '0') * 100 + (built[9] - '0') * 10 + built[10] - '0',
                           m + 1, (built[4] == ' ' ? 0 : built[4] - '0') * 10 + built[5] - '0', 0, 0, 0) - 86400u;
#endif
}

static void kept(struct utc_off *k)
{
    _Static_assert(offsetof(struct settings, rtc_off_at) == offsetof(struct settings, rtc_off) + 4 &&
                   sizeof *k == 8, "the two fields in one read");
    settings_read(offsetof(struct settings, rtc_off), k, sizeof *k);
}

enum utc_src utc_clock_get(struct utc_now *o)
{
    uint32_t now = now_ms(), g = timeset_unix(&gps, now), oldest = not_before();
    uint32_t t = 0, age = 0;
    struct utc_off k;

    kept(&k);
    taskENTER_CRITICAL();
    utc_rule_now(&rule, g, &k, oldest, now, o);
    taskEXIT_CRITICAL();
    if (o->src != UTC_GPS)
        switch (ontime_clock(&t, &age)) {       /* before the chip's */
        case ONTIME_NET: utc_rule_net(o, t, age); break;
        case ONTIME_PC:  utc_rule_pc(o, t, age); break;     /* the operator's, over USB */
        default: break;
        }
    return o->src;
}

uint32_t utc_clock_unix(void)
{
    struct utc_now u;

    return utc_clock_get(&u) >= UTC_CHIP ? u.unix_s : 0;
}

void utc_clock_date(char *out, int size)
{
    uint32_t u = utc_clock_unix();
    struct timeset_tm t;

    timeset_civil(u, &t);
    if (u)
        format(out, size, "%04d-%02d-%02d", t.year, t.month, t.day);
    else
        format(out, size, "--");
}

static void hms(char *out, int size, uint32_t s, const char *after)
{
    format(out, size, "%02d:%02d:%02d%s", (int)(s / 3600 % 24), (int)(s / 60 % 60), (int)(s % 60), after);
}

void utc_clock_utc(char *out, int size)
{
    uint32_t u = utc_clock_unix();

    if (u)
        hms(out, size, u, "");
    else
        format(out, size, "--");
}

/* the local time as Unix seconds of its own; 0 not known */
static uint32_t local(uint32_t *utc)
{
    struct utc_now u;

    if (utc_clock_get(&u) < UTC_CHIP || ((u.src == UTC_CHIP || u.src == UTC_PC || u.src == UTC_NET) && !tz_clock_known()))
        return 0;
    *utc = u.unix_s;
    return u.unix_s + (uint32_t)(tz_clock_offset_q() * 900);
}

void utc_clock_local(char *out, int size)
{
    uint32_t utc = 0, l = local(&utc), day = utc / 86400;

    if (l)
        hms(out, size, l, l / 86400 < day ? " -1d" : l / 86400 > day ? " +1d" : "");
    else
        format(out, size, "--");
}

int utc_clock_local_minutes(void)
{
    uint32_t utc, l = local(&utc);

    return l ? (int)(l / 60 % 1440) : -1;
}

void utc_clock_sync(char *out, int size)
{
    struct utc_now u;

    switch (utc_clock_get(&u)) {
    case UTC_NET:
        ntp_words(out, size, 0, (unsigned)(u.age_s / 60));
        break;
    case UTC_PC:
        format(out, size, tr(STR_MENU_CLOCK_PC), (unsigned)(u.age_s / 60));
        break;
    case UTC_HELD:
        format(out, size, tr(STR_MENU_CLOCK_HELD), (unsigned)u.age_s);
        break;
    case UTC_CHIP:
        format(out, size, "%s", tr(STR_MENU_CLOCK_CHIP));
        break;
    case UTC_CHIP_RAW:
        format(out, size, "%s", tr(STR_MENU_CLOCK_CHIP_ZONE));
        break;
    default:
        timeset_sync(out, size, &gps, now_ms());
        break;
    }
}

static int keep(struct settings *s, void *arg)
{
    const struct utc_off *k = arg;

    s->rtc_off = k->off;
    s->rtc_off_at = k->at;
    return 1;
}

/* the chip set right (UTC_CLOCK_SET_CHIP): then read again next second */
static void set_chip(uint32_t g, uint32_t now)
{
    struct timeset_tm c;
    struct rtc_time t = { 0 };
    uint32_t to;
    int r;

    if (!utc_rule_set(&rule, g, now, &to))
        return;
    timeset_civil(to, &c);
    t.year = c.year, t.month = c.month, t.day = c.day;
    t.hh = c.hh, t.mm = c.mm, t.ss = c.ss;
    r = rtc_set(&t);
    LOGI("clock chip %s", r ? "NOT set: it did not take it" : "set right from the GPS, in its own zone");
    taskENTER_CRITICAL();
    rule.was_set = 1;
    rule.set_ms = now;
    rule.compared = 0;
    taskEXIT_CRITICAL();
}

/* 0x@dev acknowledged its address but its registers did not read: which
 * byte it refused, and two other ways to read it: the register's address
 * and the read apart (a stop between), and a read alone. Nothing but the
 * register address 0 is sent, as every read sends */
static void bus_ask_again(uint8_t dev)
{
    static const char *const at[] = { "nothing", "its address", "the register", "data", "the read" };
    static const uint8_t from;
    uint8_t r[8];
    int whole = i2c_riic1.refused, reg, apart, alone;

    i2c_write(&i2c_riic1, dev, &from, 1);
    reg = i2c_riic1.refused;
    apart = i2c_read(&i2c_riic1, dev, 0, -1, r, sizeof r);
    LOGI("clock chip's bus: 0x%02x answers, its registers do not read: refused %s; the register alone: refused %s",
         dev, at[whole], at[reg]);
    if (!apart)
        LOGI("clock chip's bus: 0x%02x read apart: %02x %02x %02x %02x %02x %02x %02x %02x",
             dev, r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]);
    alone = i2c_read(&i2c_riic1, dev, 0, -1, r, sizeof r);
    LOGI("clock chip's bus: 0x%02x read apart %s, read alone %s", dev, apart ? "no" : "yes", alone ? "no" : "yes");
}

/* No clock chip where it should be: which addresses of its bus answer, once
 * a start, in the log. Address bytes only and, of one that answers, its
 * first 16 registers read; nothing is written to any register. The gui task, as the
 * charger's own use of the bus */
static void bus_scan(void)
{
    static uint8_t done;
    static const uint8_t from;

    if (done || tx_guard_keyed_now())   /* not during a transmission: the gui task is above the one that watches it */
        return;
    done = 1;
    for (int dev = 0x08; dev < 0x78; dev++) {
        uint8_t r[16];

        if (dev == 0x35 || dev == 0x6B)
            continue;                   /* the charger's two (charger.c): reading may clear their flags */
        if (i2c_write(&i2c_riic1, (uint8_t)dev, 0, 0))
            continue;
        if (i2c_read(&i2c_riic1, (uint8_t)dev, &from, 1, r, sizeof r))
            bus_ask_again((uint8_t)dev);
        else
            LOGI("clock chip's bus: 0x%02x answers: %02x %02x %02x %02x %02x %02x %02x %02x  %02x %02x %02x %02x %02x %02x %02x %02x",
                 dev, r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8], r[9], r[10], r[11], r[12], r[13], r[14], r[15]);
    }
}

void utc_clock_poll(void)
{
    uint32_t now = now_ms(), g = timeset_unix(&gps, now);
    struct utc_off k;
    struct utc_now u;
    int save;

    utc_clock_get(&u);                  /* the GPS's kept for later, whoever asks */
    if (!gps.fix)
        g = 0;                          /* to learn from: with a fix only */
    taskENTER_CRITICAL();
    utc_rule_steady(&rule, g, now);
    taskEXIT_CRITICAL();
    if (read_wanted || utc_rule_due(&rule, now)) {
        uint8_t r[RTC_REGS];
        struct rtc_time t;
        enum rtc_state st = rtc_read(r, &t);
        int was, changed;
        int32_t old;

        taskENTER_CRITICAL();
        was = rule.st;
        memcpy(regs, r, sizeof regs);
        chip = t;
        kept(&k);
        old = rule.learned ? rule.off : k.off;
        save = rule.learned || utc_off_ok(&k);
        changed = utc_rule_take(&rule, st, &t, g, now);
        taskEXIT_CRITICAL();
        read_wanted = 0;
        if (st != (enum rtc_state)was)
            LOGI("clock chip %s: %s", rtc_chip() == RTC_RX8130 ? "RX8130" : "RX-8803", rtc_state_text(st));
        if (st == RTC_NO_ANSWER)
            bus_scan();
        if (changed && (!save || rule.off - old >= UTC_KEEP_S || old - rule.off >= UTC_KEEP_S))
            LOGI("clock chip: %ld s from UTC by the GPS%s", (long)rule.off, save ? " (it was another)" : "");
        if (UTC_CLOCK_SET_CHIP)
            set_chip(g, now);
    }
    kept(&k);
    if (utc_rule_keep(&rule, &k) && settings_ready() && !settings_held()) {
        k.off = rule.off;
        k.at = utc_clock_unix();
        if (utc_off_ok(&k))
            settings_update(keep, &k);
    }
}

/* the console's "gps" (remote/dsp_cmd.c): read only */
void gps_cmd_clock(void)
{
    static const char *const from[] = { "none", "the clock chip, its zone not known", "the clock chip",
                                        "the GPS earlier", "the PC", "the network", "the GPS" };
    _Static_assert(sizeof from / sizeof from[0] == UTC_GPS + 1, "a name for every source");
    struct utc_rule r;
    struct rtc_time t;
    struct utc_off k;
    struct utc_now u;
    struct timeset_tm c;
    uint8_t b[RTC_REGS];

    read_wanted = 1;                    /* the bus is the gui task's */
    for (int i = 0; i < 20 && read_wanted; i++)
        vTaskDelay(pdMS_TO_TICKS(100));
    read_wanted = 0;
    utc_clock_get(&u);
    kept(&k);
    taskENTER_CRITICAL();
    r = rule;
    t = chip;
    memcpy(b, regs, sizeof b);
    taskEXIT_CRITICAL();
    say("clock chip %s: %s; registers", rtc_chip() == RTC_RX8130 ? "RX8130" : "RX-8803", rtc_state_text(r.st));
    for (int i = 0; i < RTC_REGS; i++)
        say(" %02x", b[i]);
    if (rtc_chip() == RTC_RX8130)
        say("; VLF %d\n", b[13] >> 1 & 1);
    else
        say("; VLF %d, VDET %d\n", b[14] >> 1 & 1, b[14] & 1);
    if (r.st == RTC_OK)
        say("  it says %04d-%02d-%02d %02d:%02d:%02d, weekday %d, read %u s ago\n", t.year, t.month, t.day,
            t.hh, t.mm, t.ss, t.wday, (unsigned)((now_ms() - r.raw_ms) / 1000));
    if (r.learned)
        say("  chip - UTC: %ld s, by the GPS in this power-on\n", (long)r.off);
    if (utc_off_ok(&k)) {
        timeset_civil(k.at, &c);
        say("  chip - UTC: %ld s, kept since %04d-%02d-%02d\n", (long)k.off, c.year, c.month, c.day);
    } else if (!r.learned) {
        say("  chip - UTC: not known until the GPS has a fix\n");
    }
    timeset_civil(u.unix_s, &c);
    say("time now: from %s", from[u.src]);
    if (u.src == UTC_PC)
        say(" (over USB, %u min old)", (unsigned)(u.age_s / 60));
    if (u.src == UTC_NET)
        say(" (NTP, %u min old)", (unsigned)(u.age_s / 60));
    if (u.src)
        say(", %04d-%02d-%02d %02d:%02d:%02d%s", c.year, c.month, c.day, c.hh, c.mm, c.ss,
            u.src >= UTC_CHIP ? " UTC" : "");
    say("\n");
}
