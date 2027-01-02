/* The PC's time from ShackBox to a card app and back (rtos/ontime_pass.c,
 * #278), with the rule (rtos/ontime.c) and the log's clock (lib/log.c) as
 * they are. Each "program" here starts its tick from 0 and its memory empty;
 * only the note, the log's RAM and the cycle counter go on:
 *
 * - the time in the next program is the time that went by, to the ms, its
 *   age counted from when the PC gave it: 2 hours for the slots, 12 for the
 *   clocks, however many apps were started meanwhile;
 * - the GPS's time wins in the next program as in this one;
 * - none after a power-off, a damaged note, a stop on the way, for the other
 *   kind of program, or a second time; none where none was;
 * - what was only held ("time set" without "use") does not go along. */
#include "host.h"
#include "../lib/log.c"
#include "../rtos/ontime.c"
#define ONTIME_NOTE_TEST
#undef LOG_TAG
#define now_ms pass_now_ms
#include "../rtos/ontime_pass.c"
#undef now_ms

struct gps_state gps;
int remote_local(void) { return 1; }
int same_text(const char *a, const char *b) { return !strcmp(a, b); }
uint32_t parse_number(const char *s, int base, int *ok) { *ok = 0; return 0; }

#define MIN 60000u
#define H   (60u * MIN)
#define T0  1798000000000LL             /* what the PC gives */

static int64_t truth;                   /* the real UTC, ms */

/* @ms go by: the tick runs (@tick) or is between two programs; the log
 * looks at its clock, as the remote poll does */
static void pass(uint32_t ms, int tick)
{
    while (ms) {
        uint32_t n = ms < 5 * MIN ? ms : 5 * MIN;

        host_ticks += n * TICKS_PER_MS;
        if (tick)
            host_rtos_ticks += n;
        truth += n;
        ms -= n;
        log_tick();
    }
}

static void radio_on(void)
{
    host_ticks = 12345 + host_ticks % 977;
    log_init(1);
    memset(&pc, 0, sizeof pc);
    memset(&gps, 0, sizeof gps);
    host_rtos_ticks = 5000;
    truth = T0;
}

static void pc_gives(uint32_t rt)
{
    ontime_pc_hold(&pc, truth, 0, host_rtos_ticks);
    CHECK_EQ(ontime_pc_use(&pc, rt, host_rtos_ticks), ONTIME_OK);
}

/* this program ends, another begins after @gap ms: 1 the time came */
static int next(int to, uint32_t gap)
{
    ontime_pass_on(to);
    pass(gap, 0);
    log_init(0);                        /* BOOT.BIN's, and the program's */
    memset(&pc, 0, sizeof pc);
    memset(&gps, 0, sizeof gps);
    host_rtos_ticks = 0;
    pass(700, 1);                       /* until its remote task runs */
    return ontime_arrive(to);
}

/* the slots' time is right to @ms, its age @age_ms */
static void right(int ms, uint32_t age_ms)
{
    struct ontime o;
    int64_t d;

    CHECK_EQ(ontime_get(&o), ONTIME_PC);
    d = o.unix_ms - truth;
    CHECK(d <= ms && d >= -ms);
    CHECK(o.err_ms >= (uint32_t)(d < 0 ? -d : d));
    CHECK(o.age_s + 1 >= age_ms / 1000 && o.age_s <= age_ms / 1000 + 1);
}

static void test_there_and_back(void)
{
    struct ontime o;
    uint32_t u, age;

    radio_on();
    pc_gives(0);
    pass(20 * MIN, 1);
    right(3, 20 * MIN);
    CHECK_EQ(next(ONTIME_TO_APP, 4200), 1);
    right(5, 20 * MIN + 4900);
    pass(30 * MIN, 1);                  /* over the counter's wrap */
    CHECK_EQ(next(ONTIME_TO_SHACKBOX, 5100), 1);
    right(7, 50 * MIN + 10700);
    CHECK_EQ(ontime_arrive(ONTIME_TO_SHACKBOX), 0);     /* good once */
    /* the 2 hours are from when the PC gave it, not from the app's start */
    pass(69 * MIN, 1);
    CHECK_EQ(ontime_get(&o), ONTIME_PC);
    pass(MIN, 1);
    CHECK_EQ(ontime_get(&o), ONTIME_NONE);
    CHECK(o.pc_old);
    CHECK_EQ(next(ONTIME_TO_APP, 4000), 1);             /* too old for the slots there too, and said so */
    CHECK_EQ(ontime_get(&o), ONTIME_NONE);
    CHECK(o.pc_old);
    CHECK_EQ(ontime_day_ms(), -1);
    CHECK_EQ(ontime_pc(&u, &age), 1);                   /* the clocks have it */
    CHECK_EQ(u, truth / 1000);
    pass(10 * H, 1);
    CHECK_EQ(next(ONTIME_TO_SHACKBOX, 4000), 0);        /* 12 hours: forgotten */
    CHECK_EQ(ontime_pc(&u, &age), 0);
}

static void test_counter_wraps_between(void)
{
    radio_on();
    pc_gives(0);
    pass(2000, 1);
    host_ticks = 0xFFFFFFFFu - 1000 * TICKS_PER_MS;     /* it wraps in the second second of the way */
    log_tick();
    CHECK_EQ(next(ONTIME_TO_APP, 4000), 1);
    right(5, 6700);
}

static void test_gps_wins(void)
{
    struct ontime o;

    radio_on();
    pc_gives(0);
    CHECK_EQ(next(ONTIME_TO_APP, 3000), 1);
    gps.on = gps.time_ok = 1;
    gps.year = 2031, gps.month = 5, gps.day = 6, gps.hh = 7, gps.mm = 8, gps.ss = 9;
    gps.rmc_ms = host_rtos_ticks;
    CHECK_EQ(ontime_get(&o), ONTIME_GPS);
    CHECK_EQ(o.day_ms, ((7 * 60 + 8) * 60 + 9) * 1000);
}

static void test_not_taken(void)
{
    struct ontime o;
    struct ontime_note n;

    radio_on();                         /* none given: none comes */
    CHECK_EQ(next(ONTIME_TO_APP, 3000), 0);
    CHECK_EQ(ontime_get(&o), ONTIME_NONE);

    radio_on();                         /* held only */
    ontime_pc_hold(&pc, truth, 0, host_rtos_ticks);
    CHECK_EQ(next(ONTIME_TO_APP, 3000), 0);

    radio_on();                         /* the power went, and the RAM kept every byte */
    pc_gives(0);
    ontime_pass_on(ONTIME_TO_APP);
    n = note_test;
    radio_on();
    note_test = n;
    CHECK_EQ(ontime_arrive(ONTIME_TO_APP), 0);
    CHECK_EQ(ontime_get(&o), ONTIME_NONE);

    for (unsigned i = 0; i < sizeof n - 8; i++) {       /* any byte of it wrong */
        radio_on();
        pc_gives(0);
        ontime_pass_on(ONTIME_TO_APP);
        ((uint8_t *)&note_test)[i] ^= 0x10;
        memset(&pc, 0, sizeof pc);
        CHECK_EQ(ontime_arrive(ONTIME_TO_APP), 0);
    }

    radio_on();                         /* a stop in BOOT.BIN's remote mode */
    pc_gives(0);
    CHECK_EQ(next(ONTIME_TO_APP, 61 * 1000), 0);
    radio_on();
    pc_gives(0);
    CHECK_EQ(next(ONTIME_TO_APP, 3 * H), 0);

    radio_on();                         /* an app that did not know of it: back in ShackBox */
    pc_gives(0);
    ontime_pass_on(ONTIME_TO_APP);
    memset(&pc, 0, sizeof pc);
    CHECK_EQ(ontime_arrive(ONTIME_TO_SHACKBOX), 0);

    radio_on();                         /* one the PC gave here already stays */
    pc_gives(0);
    ontime_pass_on(ONTIME_TO_APP);
    memset(&pc, 0, sizeof pc);
    pass(1000, 1);
    pc_gives(0);
    CHECK_EQ(ontime_arrive(ONTIME_TO_APP), 0);
    right(3, 0);
}

/* app after app: each adds its 2 ms, and a slot's second is never passed */
static void test_many(void)
{
    struct ontime o;
    int n = 0;

    radio_on();
    pc_gives(ONTIME_RT_MAX_MS);
    while (n < 200 && next(n & 1 ? ONTIME_TO_SHACKBOX : ONTIME_TO_APP, 3000)) {
        n++;
        CHECK_EQ(ontime_get(&o), ONTIME_PC);
        CHECK(pc.err_ms + ONTIME_DRIFT_MS(ONTIME_PC_MS) <= ONTIME_WORST_MS);
    }
    CHECK(n > 20 && n < 60);
}

int main(void)
{
    test_there_and_back();
    test_counter_wraps_between();
    test_gps_wins();
    test_not_taken();
    test_many();
    return check_done("test_ontime_pass");
}
