/* aprs_timer: the timed APRS beacon's clock (app/aprs_timer.c): the
 * minutes held to 5..60; the first beacon at once, then every N minutes
 * without drift; never two at once; stopped (never again by itself) by
 * the operator, Transmit OFF, the dial or the mode changed, its arming
 * lost, a beacon refused or cut, the radio busy too long. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../app/aprs_timer.c"
#include "../drivers/tx_guard.c"

#define HZ 144390000u
#define FM 5

static void minutes(void)
{
    CHECK_EQ(aprs_timer_minutes(0), APRS_TIMER_MIN_MIN);
    CHECK_EQ(aprs_timer_minutes(-3), APRS_TIMER_MIN_MIN);
    CHECK_EQ(aprs_timer_minutes(4), 5);
    CHECK_EQ(aprs_timer_minutes(10), 10);
    CHECK_EQ(aprs_timer_minutes(61), APRS_TIMER_MAX_MIN);
    CHECK_EQ(APRS_TIMER_MIN_MIN, 5);
    CHECK_EQ(APRS_TIMER_MAX_MIN, 60);
}

static void every_n(void)
{
    struct aprs_timer t;
    uint32_t now = 1000;
    int sends = 0;

    memset(&t, 0, sizeof t);
    CHECK_EQ(aprs_timer_poll(&t, now, HZ, FM, 1, 1), APRS_TIMER_OFF);  /* nothing before a start */
    aprs_timer_start(&t, now, 10, HZ, FM);
    CHECK_EQ(aprs_timer_poll(&t, now, HZ, FM, 1, 1), APRS_TIMER_SEND); /* the first at once */
    for (uint32_t s = now; s < now + 3600; s++) {
        if (aprs_timer_poll(&t, s, HZ, FM, 1, 1) == APRS_TIMER_SEND) {
            CHECK_EQ((s - now) % 600, 0);
            sends++;
            aprs_timer_asked(&t, s, 1);
            CHECK_EQ(aprs_timer_poll(&t, s, HZ, FM, 1, 1), APRS_TIMER_WAIT);   /* not twice */
            aprs_timer_done(&t, s + 1, 1);
        }
    }
    CHECK_EQ(sends, 6);
    CHECK_EQ(t.sent, 6);
    CHECK(aprs_timer_running(&t));
    /* the radio busy at a beacon's time: tried again, then stopped */
    aprs_timer_start(&t, 0, 5, HZ, FM);
    CHECK_EQ(aprs_timer_poll(&t, 0, HZ, FM, 1, 1), APRS_TIMER_SEND);
    aprs_timer_asked(&t, 0, 0);
    CHECK_EQ(aprs_timer_poll(&t, APRS_TIMER_LATE_S - 1, HZ, FM, 1, 1), APRS_TIMER_SEND);
    aprs_timer_asked(&t, APRS_TIMER_LATE_S - 1, 1);         /* late, but in time */
    aprs_timer_done(&t, APRS_TIMER_LATE_S, 1);
    CHECK_EQ(aprs_timer_poll(&t, 299, HZ, FM, 1, 1), APRS_TIMER_WAIT);
    CHECK_EQ(aprs_timer_poll(&t, 300, HZ, FM, 1, 1), APRS_TIMER_SEND);  /* no drift */
    CHECK_EQ(aprs_timer_poll(&t, 300 + APRS_TIMER_LATE_S, HZ, FM, 1, 1), APRS_TIMER_STOPPED);
    CHECK_EQ(t.why, APRS_STOP_LATE);
}

static void stops(void)
{
    static const struct { uint32_t hz; int mode, tx, armed, why; } c[] = {
        { HZ, FM, 0, 1, APRS_STOP_TX_OFF },
        { HZ + 5000, FM, 1, 1, APRS_STOP_MOVED },
        { HZ, FM + 1, 1, 1, APRS_STOP_MOVED },
        { HZ, FM, 1, 0, APRS_STOP_DISARMED },
    };
    struct aprs_timer t;

    for (unsigned k = 0; k < sizeof c / sizeof c[0]; k++) {
        aprs_timer_start(&t, 100, 5, HZ, FM);
        CHECK_EQ(aprs_timer_poll(&t, 200, c[k].hz, c[k].mode, c[k].tx, c[k].armed), APRS_TIMER_STOPPED);
        CHECK_EQ(t.why, c[k].why);
        /* never again by itself, whatever comes back */
        for (uint32_t s = 200; s < 200 + 7200; s += 7)
            CHECK(aprs_timer_poll(&t, s, HZ, FM, 1, 1) != APRS_TIMER_SEND);
    }
    /* the operator */
    aprs_timer_start(&t, 0, 5, HZ, FM);
    aprs_timer_stop(&t, APRS_STOP_OPERATOR);
    CHECK_EQ(aprs_timer_poll(&t, 0, HZ, FM, 1, 1), APRS_TIMER_STOPPED);
    CHECK(aprs_timer_why_text(APRS_STOP_OPERATOR)[0]);
    /* tx_guard refused the ask, or cut the beacon */
    aprs_timer_start(&t, 0, 5, HZ, FM);
    aprs_timer_poll(&t, 0, HZ, FM, 1, 1);
    aprs_timer_asked(&t, 0, -1);
    CHECK_EQ(aprs_timer_poll(&t, 600, HZ, FM, 1, 1), APRS_TIMER_STOPPED);
    CHECK_EQ(t.why, APRS_STOP_LIMIT);
    aprs_timer_start(&t, 0, 5, HZ, FM);
    aprs_timer_poll(&t, 0, HZ, FM, 1, 1);
    aprs_timer_asked(&t, 0, 1);
    aprs_timer_done(&t, 1, 0);
    CHECK_EQ(aprs_timer_poll(&t, 600, HZ, FM, 1, 1), APRS_TIMER_STOPPED);
    CHECK_EQ(t.why, APRS_STOP_LIMIT);
    CHECK(aprs_timer_why_text(99)[0] == '?');
}

/* its own source in tx_guard: automatic (the watchdog holds it), at most
 * one beacon every 290 s, 12 an hour, no try limit, 5 s keyed */
static void source(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_TBEACON];

    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_TBEACON));
    CHECK_EQ(r->key_s, 5);
    CHECK_EQ(r->tries, 0);              /* until the operator stops it */
    CHECK_EQ(r->per_hour, 12);
    CHECK_EQ(r->gap_s, 290);
    CHECK(r->gap_s < APRS_TIMER_MIN_MIN * 60);          /* the shortest timer fits */
    CHECK(r->per_hour * APRS_TIMER_MIN_MIN >= 60);      /* ... all hour */
    /* the one-press beacon's rule is not changed by it */
    CHECK_EQ(tx_guard_rules[TXG_SRC_BEACON].gap_s, 60);
    CHECK_EQ(tx_guard_rules[TXG_SRC_BEACON].per_hour, 30);
}

/* SmartBeaconing mode (#13): no fixed interval, the caller's @due decides;
 * nothing is sent until the first @due; the same stop checks hold; the
 * every_s==0 schedule never loops in aprs_timer_asked. */
static void smart(void)
{
    struct aprs_timer t;
    int sends = 0;

    aprs_timer_start_smart(&t, 100, HZ, FM);
    CHECK(t.smart);
    CHECK_EQ(t.every_s, 0);
    CHECK(aprs_timer_running(&t));
    /* nothing until due, however much time passes */
    for (uint32_t s = 100; s < 100 + 600; s++)
        CHECK_EQ(aprs_timer_poll_smart(&t, s, HZ, FM, 1, 1, 0), APRS_TIMER_WAIT);
    /* due: one beacon, then not twice while it is going */
    CHECK_EQ(aprs_timer_poll_smart(&t, 700, HZ, FM, 1, 1, 1), APRS_TIMER_SEND);
    aprs_timer_asked(&t, 700, 1);       /* must not loop with every_s==0 */
    CHECK_EQ(aprs_timer_poll_smart(&t, 700, HZ, FM, 1, 1, 1), APRS_TIMER_WAIT);
    aprs_timer_done(&t, 701, 1);
    CHECK_EQ(t.sent, 1);
    /* due again later */
    CHECK_EQ(aprs_timer_poll_smart(&t, 760, HZ, FM, 1, 1, 1), APRS_TIMER_SEND);
    sends++;
    /* the busy case: asked but not started (0) stays WAIT, due again next time */
    aprs_timer_asked(&t, 760, 0);
    CHECK_EQ(aprs_timer_poll_smart(&t, 761, HZ, FM, 1, 1, 1), APRS_TIMER_SEND);
    aprs_timer_asked(&t, 761, 1);
    aprs_timer_done(&t, 762, 1);
    CHECK_EQ(t.sent, 2);
    CHECK(aprs_timer_running(&t));

    /* the same stop checks as timed: Transmit OFF, moved, disarmed */
    static const struct { uint32_t hz; int mode, tx, armed, why; } c[] = {
        { HZ, FM, 0, 1, APRS_STOP_TX_OFF },
        { HZ + 5000, FM, 1, 1, APRS_STOP_MOVED },
        { HZ, FM + 1, 1, 1, APRS_STOP_MOVED },
        { HZ, FM, 1, 0, APRS_STOP_DISARMED },
    };
    for (unsigned k = 0; k < sizeof c / sizeof c[0]; k++) {
        aprs_timer_start_smart(&t, 0, HZ, FM);
        CHECK_EQ(aprs_timer_poll_smart(&t, 10, c[k].hz, c[k].mode, c[k].tx, c[k].armed, 1), APRS_TIMER_STOPPED);
        CHECK_EQ(t.why, c[k].why);
        /* never again by itself, however due it is */
        for (uint32_t s = 10; s < 10 + 3600; s += 11)
            CHECK(aprs_timer_poll_smart(&t, s, HZ, FM, 1, 1, 1) != APRS_TIMER_SEND);
    }
    /* a beacon refused or cut stops it, as timed */
    aprs_timer_start_smart(&t, 0, HZ, FM);
    aprs_timer_poll_smart(&t, 0, HZ, FM, 1, 1, 1);
    aprs_timer_asked(&t, 0, -1);
    CHECK_EQ(aprs_timer_poll_smart(&t, 1, HZ, FM, 1, 1, 1), APRS_TIMER_STOPPED);
    CHECK_EQ(t.why, APRS_STOP_LIMIT);
    aprs_timer_start_smart(&t, 0, HZ, FM);
    aprs_timer_poll_smart(&t, 0, HZ, FM, 1, 1, 1);
    aprs_timer_asked(&t, 0, 1);
    aprs_timer_done(&t, 1, 0);
    CHECK_EQ(aprs_timer_poll_smart(&t, 2, HZ, FM, 1, 1, 1), APRS_TIMER_STOPPED);
    CHECK_EQ(t.why, APRS_STOP_LIMIT);
    (void)sends;
}

/* SmartBeaconing keys through TXG_SRC_BEACON (its annotated source: a
 * 60 s gap, 30 an hour), while the timed beacon keeps TXG_SRC_TBEACON.
 * tx_guard is never changed by this item. */
static void smart_source(void)
{
    const struct tx_guard_rule *b = &tx_guard_rules[TXG_SRC_BEACON];

    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_BEACON));
    CHECK_EQ(b->key_s, 5);
    CHECK_EQ(b->tries, 0);
    CHECK_EQ(b->per_hour, 30);
    CHECK_EQ(b->gap_s, 60);
    /* the digipeater's source is there too (no reply to wait for) */
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_DIGI));
    CHECK_EQ(tx_guard_rules[TXG_SRC_DIGI].key_s, 5);
    CHECK_EQ(tx_guard_rules[TXG_SRC_DIGI].per_hour, 30);
    CHECK_EQ(tx_guard_rules[TXG_SRC_DIGI].gap_s, 0);
}

int main(void)
{
    source();
    minutes();
    every_n();
    stops();
    smart();
    smart_source();
    return check_done("test_aprs_timer");
}
