/* tuner: the antenna tuner's sequence (app/tuner.c) on the PC: every state,
 * every refusal, every way it stops, its time limits, the settings' two
 * bytes, and random readings that must never keep a carrier wanted past the
 * limit or bring one back without a new TUNE. Then the page's test part:
 * the SWR bar's scale and colours, and what a key-down read, TUNE's or the
 * operator's own. All readings are made up. */
#include <stdio.h>
#include "host.h"
#include "../app/tuner.c"

#define HZ 14100000u
#define DT 20

static struct tuner t;
static struct tuner_ask ask;
static struct tuner_in in;

static void ready(void)
{
    tuner_init(&t);
    ask = (struct tuner_ask){ .type = TUNER_ATU10, .open = 1, .tx_on = 1, .hand = 1, .band_ok = 1, .pct = 20,
                              .hz = HZ, .mode = 2, .touches = 7 };
    in = (struct tuner_in){ .dt_ms = DT, .mw = 2000, .swr = 45, .tx_on = 1, .hz = HZ, .mode = 2, .touches = 7 };
}

/* a poll after another for @ms, at @swr */
static void run(int ms, int swr)
{
    in.swr = swr;
    for (int k = 0; k < ms; k += DT)
        tuner_poll(&t, &in);
}

/* on the air, @ms of carrier at @swr */
static void on_air(int ms, int swr)
{
    ready();
    CHECK_EQ(tuner_ask(&t, &ask), 1);
    CHECK_EQ(t.state, TUNER_ASKED);
    CHECK_EQ(tuner_want(&t), 1);
    run(DT, swr);
    CHECK_EQ(t.state, TUNER_ASKED);     /* not on the air yet */
    in.on = 1;
    run(DT, swr);
    CHECK_EQ(t.state, TUNER_CARRIER);
    run(ms, swr);
}

static void ends(int state, int why)
{
    CHECK_EQ(t.state, state);
    CHECK_EQ(t.why, why);
    CHECK_EQ(tuner_want(&t), 0);
    CHECK_EQ(tuner_running(&t), 0);
    CHECK_EQ(tuner_left_s(&t), 0);
    in.on = 1;                          /* and nothing brings it back but a new TUNE */
    run(25000, 15);
    CHECK_EQ(t.state, state);
    CHECK_EQ(tuner_want(&t), 0);
}

static void refusals(void)
{
    static const int whys[] = { TUNER_W_OFF, TUNER_W_LOCKED, TUNER_W_TX_OFF, TUNER_W_HAND, TUNER_W_BUSY,
                                TUNER_W_BAND, TUNER_W_BAND, TUNER_W_WEAK };

    for (int k = 0; k < 8; k++) {
        ready();
        switch (k) {
        case 0: ask.type = TUNER_OFF; break;
        case 1: ask.open = 0; break;
        case 2: ask.tx_on = 0; break;
        case 3: ask.hand = 0; break;
        case 4: ask.busy = 1; break;
        case 5: ask.band_ok = 0; break;
        case 6: ask.hz = 145000000u; break;
        case 7: ask.pct = 9; break;
        }
        CHECK_EQ(tuner_ask(&t, &ask), 0);
        ends(TUNER_REFUSED, whys[k]);
    }
    ready();                            /* exactly 1 W, and 6 m's top */
    ask.pct = 10;
    ask.hz = TUNER_MAX_HZ;
    CHECK_EQ(tuner_ask(&t, &ask), 1);
    CHECK_EQ(TUNER_BENCH_OPEN, 0);      /* this build's own answer */
    ready();
    ask.open = TUNER_BENCH_OPEN;
    CHECK_EQ(tuner_ask(&t, &ask), 0);
    CHECK_EQ(t.why, TUNER_W_LOCKED);
    ready();                            /* asked, and the safeguards said no */
    tuner_ask(&t, &ask);
    run(TUNER_WAIT_ON_MS - DT, -1);
    CHECK_EQ(t.state, TUNER_ASKED);
    run(DT, -1);
    CHECK_EQ(t.state, TUNER_REFUSED);
    ends(TUNER_REFUSED, TUNER_W_NO_CARRIER);
}

static void results(void)
{
    tuner_init(&t);                     /* idle: polls do nothing */
    in.on = 1;
    run(1000, 30);
    CHECK_EQ(t.state, TUNER_IDLE);
    CHECK_EQ(tuner_want(&t), 0);

    on_air(2500, 45);                   /* 4.5, still: no result yet, the tuner has not begun */
    CHECK_EQ(t.state, TUNER_CARRIER);
    CHECK_EQ(t.before, 45);
    CHECK_EQ(tuner_left_s(&t), 17);     /* 19 s less 2.5, up */
    for (int k = 0; k < 60; k++)        /* the search: never still */
        run(DT * 2, 20 + (k * 37) % 80);
    CHECK_EQ(t.state, TUNER_CARRIER);
    CHECK_EQ(tuner_ask(&t, &ask), 0);   /* a TUNE during it: nothing */
    CHECK_EQ(t.state, TUNER_CARRIER);
    run(TUNER_STILL_MS - DT, 13);
    CHECK_EQ(t.state, TUNER_CARRIER);
    run(DT * 2, 13);
    CHECK_EQ(t.state, TUNER_SETTLED);
    CHECK_EQ(tuner_want(&t), 0);        /* let go ... */
    CHECK_EQ(tuner_running(&t), 1);     /* ... and waiting for the transmitter */
    in.on = 0;
    run(DT, -1);
    CHECK_EQ(t.before, 45);
    CHECK_EQ(t.after, 13);
    CHECK_EQ(tuner_half_done(&t), 0);
    ends(TUNER_DONE, TUNER_W_TUNED);

    on_air(1600, 11);                   /* good already: short */
    CHECK_EQ(t.state, TUNER_SETTLED);
    in.on = 0;
    run(DT, -1);
    CHECK_EQ(t.after, 11);
    ends(TUNER_DONE, TUNER_W_GOOD);

    on_air(600, 99);                    /* better, and poor all the same */
    run(1600, 40);
    in.on = 0;
    run(DT, -1);
    ends(TUNER_DONE, TUNER_W_POOR);

    on_air(600, 999);                   /* total reflection, and its jitter is no start */
    for (int k = 0; k < 100; k++)
        run(DT, k & 1 ? 999 : 930);
    CHECK_EQ(t.moved, 0);
    CHECK_EQ(t.state, TUNER_CARRIER);

    on_air(600, 45);                    /* it did not go off */
    for (int k = 0; t.state == TUNER_CARRIER && k < 200; k++)
        run(DT, 13);
    CHECK_EQ(t.state, TUNER_SETTLED);
    run(TUNER_WAIT_OFF_MS - DT, 13);
    CHECK_EQ(t.state, TUNER_SETTLED);
    run(DT, 13);
    ends(TUNER_CUT, TUNER_W_STUCK);
}

static void no_power(void)
{
    on_air(200, 45);
    in.mw = TUNER_MIN_MW - 1;
    run(TUNER_LOW_MS - DT, 45);
    CHECK_EQ(t.state, TUNER_CARRIER);
    in.mw = TUNER_MIN_MW;               /* back in time: counted anew */
    run(DT, 45);
    in.mw = TUNER_MIN_MW - 1;
    run(TUNER_LOW_MS - DT, 45);
    CHECK_EQ(t.state, TUNER_CARRIER);
    run(DT, 45);
    CHECK_EQ(tuner_half_done(&t), 1);
    ends(TUNER_NO_POWER, TUNER_W_LOW);

    on_air(200, 45);
    run(TUNER_LOW_MS, -1);
    ends(TUNER_NO_POWER, TUNER_W_NO_READING);

    on_air(200, 45);                    /* the power not known: the SWR alone decides */
    in.mw = -1;
    run(3000, 45);
    CHECK_EQ(t.state, TUNER_CARRIER);
}

static void timeouts(void)
{
    on_air(TUNER_START_MS - 100, 45);
    CHECK_EQ(t.state, TUNER_CARRIER);
    run(200, 45);
    CHECK_EQ(tuner_half_done(&t), 0);
    ends(TUNER_TIMEOUT, TUNER_W_NO_START);

    on_air(600, 45);                    /* it never stands still */
    for (int k = 0; t.state == TUNER_CARRIER && k < 5000; k++)
        run(DT, 20 + (k * 37) % 80);
    CHECK(t.on_ms >= TUNER_MAX_MS && t.on_ms < TUNER_MAX_MS + 2 * DT);
    CHECK_EQ(tuner_half_done(&t), 1);
    ends(TUNER_TIMEOUT, TUNER_W_LONG);

    on_air(600, 45);                    /* one long poll: the limit holds, and it is no standing still */
    in.dt_ms = 3000;
    in.swr = 13;
    tuner_poll(&t, &in);
    tuner_poll(&t, &in);
    CHECK_EQ(t.state, TUNER_CARRIER);
    in.dt_ms = 60000;
    tuner_poll(&t, &in);
    in.dt_ms = DT;
    ends(TUNER_TIMEOUT, TUNER_W_LONG);
}

/* every way the operator ends it, before the carrier and during it */
static void stops(void)
{
    static const int whys[] = { TUNER_W_TOUCH, TUNER_W_PTT, TUNER_W_PAGE, TUNER_W_MOVED, TUNER_W_MOVED,
                                TUNER_W_TX_OFF, TUNER_W_TOUCH };

    for (int during = 0; during < 2; during++)
        for (int k = 0; k < 7; k++) {
            if (during)
                on_air(800, 45);
            else {
                ready();
                tuner_ask(&t, &ask);
            }
            switch (k) {
            case 0: in.touches++; break;
            case 1: in.ptt = 1; break;
            case 2: in.closed = 1; break;
            case 3: in.hz += 10; break;
            case 4: in.mode = 1; break;
            case 5: in.tx_on = 0; break;
            case 6: tuner_stop(&t); break;
            }
            tuner_poll(&t, &in);        /* one poll is enough */
            CHECK_EQ(tuner_half_done(&t), during);
            ends(TUNER_STOPPED, whys[k]);
        }
    on_air(800, 45);                    /* the radio's own protection */
    in.on = 0;
    run(DT, -1);
    CHECK_EQ(tuner_half_done(&t), 1);
    ends(TUNER_CUT, TUNER_W_PROTECT);
    tuner_stop(&t);                     /* STOP with none running: nothing */
    CHECK_EQ(t.state, TUNER_CUT);
    ready();                            /* a new TUNE after any end */
    t.state = TUNER_CUT;
    CHECK_EQ(tuner_ask(&t, &ask), 1);
    CHECK_EQ(t.before, 0);
}

static void settings_bytes(void)
{
    for (int b = 0; b < 256; b++) {
        CHECK_EQ(tuner_type_of(b), b >= 0xC5 && b <= 0xC9 ? b - 0xC5 + TUNER_ATU10 : TUNER_OFF);
        CHECK_EQ(tuner_watts_of(b), b >= 0xE1 && b <= 0xE3 ? b - 0xE0 : 2);
    }
    for (int k = 0; k < TUNER_TYPES; k++)
        CHECK_EQ(tuner_type_of(tuner_type_saved(k)), k);
    for (int w = 1; w <= TUNER_W_MAX; w++)
        CHECK_EQ(tuner_watts_of(tuner_watts_saved(w)), w);
    CHECK_EQ(tuner_watts_saved(0), 0);
    CHECK_EQ(tuner_watts_saved(4), 0);
    for (int w = -1; w <= 12; w++)      /* never over the tune power's most, RF POWER or the ceiling */
        for (int rf = 0; rf <= 100; rf += 5)
            for (int c = 0; c <= 100; c += 5) {
                int p = tuner_pct(w, rf, c);

                CHECK(p >= 0 && p <= TUNER_W_MAX * 10 && p <= rf && p <= c);
            }
    CHECK_EQ(tuner_pct(2, 100, 100), 20);
}

static uint32_t rnd(void)
{
    static uint32_t s = 1;

    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

static void random_runs(void)
{
    for (int n = 0; n < 3000; n++) {
        int on_air_ms = 0, ended = 0;

        ready();
        tuner_ask(&t, &ask);
        for (int k = 0; k < 400; k++) {
            int was = tuner_want(&t);

            in.dt_ms = 1 + (int)(rnd() % 120);
            in.on = rnd() % 200 != 0;
            in.swr = rnd() % 30 == 0 ? -1 : 10 + (int)(rnd() % (n % 3 ? 4 : 90));
            in.mw = rnd() % 10 == 0 ? (int)(rnd() % 900) : 2000;
            in.ptt = rnd() % 2000 == 0;
            in.touches += rnd() % 2000 == 0;
            tuner_poll(&t, &in);
            if (was && in.on)
                on_air_ms += in.dt_ms;
            CHECK(!tuner_want(&t) || on_air_ms < TUNER_MAX_MS + 240);
            CHECK(!ended || !tuner_want(&t));
            CHECK(t.state >= 0 && t.state < TUNER_STATES && t.why >= 0 && t.why < TUNER_WHYS);
            CHECK(t.state != TUNER_DONE || (t.before >= 10 && t.after >= 10));
            ended |= !tuner_want(&t);
        }
    }
}

/* the other tuners (docs/TUNERS.md): on the air with one */
static void start(int type)
{
    ready();
    ask.type = type;
    CHECK_EQ(tuner_ask(&t, &ask), 1);
    in.on = 1;
    run(DT, 45);
    CHECK_EQ(t.state, TUNER_CARRIER);
}

static void types(void)
{
    for (int k = 0; k < 256; k++)
        CHECK_EQ(tuner_type_saved(tuner_type_of(k)), k >= 0xC5 && k <= 0xC9 ? k : 0);
    CHECK_EQ(tuner_type_saved(TUNER_TYPES), 0);
    CHECK_EQ(tuner_type_saved(-1), 0);
    for (int type = -1; type <= TUNER_TYPES; type++) {
        int real = type > TUNER_OFF && type < TUNER_TYPES;

        ready();
        ask.type = type;
        ask.open = TUNER_BENCH_OPEN;
        CHECK_EQ(tuner_ask(&t, &ask), 0);       /* every one is locked */
        CHECK_EQ(t.why, real ? TUNER_W_LOCKED : TUNER_W_OFF);
        if (!real || type == TUNER_BY_HAND)
            continue;
        start(type);
        run(600, 45);
        run(200, 80);
        run(TUNER_STILL_MS + 200, 13);
        CHECK_EQ(t.state, TUNER_SETTLED);
        CHECK_EQ(t.why, TUNER_W_TUNED);
    }
    /* by hand: resting on a poor SWR ends nothing, a good one does, the limit holds */
    start(TUNER_BY_HAND);
    run(TUNER_START_MS + 1000, 45);
    CHECK_EQ(t.state, TUNER_CARRIER);
    run(TUNER_HAND_STILL_MS - 200, TUNER_HAND_GOOD);
    CHECK_EQ(t.state, TUNER_CARRIER);
    run(400, TUNER_HAND_GOOD);
    CHECK_EQ(t.state, TUNER_SETTLED);
    start(TUNER_BY_HAND);
    run(TUNER_MAX_MS + 100, 30);
    CHECK_EQ(tuner_half_done(&t), 0);
    ends(TUNER_TIMEOUT, TUNER_W_LONG);
    start(TUNER_BY_HAND);
    run(1000, 30);
    in.touches++;
    run(DT, 30);
    CHECK_EQ(tuner_half_done(&t), 0);
    ends(TUNER_STOPPED, TUNER_W_TOUCH);
}

/* the SWR bar (tuner_bar_pos, tuner_zone): every reading has its own place,
 * most of the bar is where a tuner works, and its colours say what the
 * sequence's own words say */
static void bar(void)
{
    int last = -1, zone = TUNER_Z_GOOD;

    for (int s = -5; s < 10; s++) {     /* no reading: no place, no colour */
        CHECK_EQ(tuner_bar_pos(s), -1);
        CHECK_EQ(tuner_zone(s), TUNER_Z_NONE);
    }
    CHECK_EQ(tuner_bar_pos(10), 0);
    for (int s = 10; s <= 1200; s++) {
        int p = tuner_bar_pos(s), z = tuner_zone(s);

        CHECK(p >= 0 && p <= TUNER_BAR_FULL);
        CHECK(s < 100 ? p > last : p == TUNER_BAR_FULL);        /* a tenth more shows, up to 10; then the end */
        CHECK(z >= zone && z <= TUNER_Z_POOR);                  /* never a better colour for a worse SWR */
        last = p;
        zone = z;
    }
    CHECK_EQ(zone, TUNER_Z_POOR);
    CHECK_EQ(tuner_bar_pos(999), TUNER_BAR_FULL);       /* a total reflection, as the radio gives it */
    CHECK(tuner_bar_pos(30) * 3 >= TUNER_BAR_FULL * 2); /* 1 to 3: two thirds of it or more */
    CHECK(tuner_bar_pos(15) * 5 >= TUNER_BAR_FULL);     /* 1 to 1.5: a fifth or more */
    /* a tune that ends at @s: "still over 3:1" and the red part are the same readings */
    for (int s = 10; s < 90; s++) {
        on_air(600, 99);
        run(TUNER_STILL_MS + 200, s);
        CHECK_EQ(t.state, TUNER_SETTLED);
        CHECK_EQ(t.why == TUNER_W_POOR, tuner_zone(s) == TUNER_Z_POOR);
    }
    /* by hand: it ends by itself on the green part only */
    for (int s = 10; s <= 40; s++) {
        start(TUNER_BY_HAND);
        run(1000, 45);
        run(TUNER_HAND_STILL_MS + 200, s);
        CHECK_EQ(t.state == TUNER_SETTLED, tuner_zone(s) == TUNER_Z_GOOD);
    }
}

static struct tuner_seen seen;
static int began;                       /* tuner_seen_poll's answers, added up */
static int ours;                        /* TUNE's carrier may still be about (the page's tuner_run_busy()) */

/* @ms of polls at @swr, both as the page makes them */
static void both(int ms, int swr)
{
    in.swr = swr;
    for (int k = 0; k < ms; k += DT) {
        tuner_poll(&t, &in);
        began += tuner_seen_poll(&seen, &t, &in, ours);
    }
}

/* what a key-down read (tuner_seen_poll): the operator's own carrier with no
 * tune asked, TUNE's carrier, and that the one is never taken for the other */
static void seen_runs(void)
{
    ready();                            /* receiving: nothing read, nothing said */
    tuner_seen_init(&seen);
    began = 0;
    both(1000, 45);
    CHECK_EQ(seen.on, 0);
    CHECK_EQ(seen.who, TUNER_WHO_NONE);
    CHECK_EQ(seen.before + seen.after + seen.best + seen.swr, 0);
    CHECK_EQ(seen.mw, -1);
    CHECK_EQ(began, 0);

    in.on = 1;                          /* the operator keys: the page idle, and it stays idle */
    in.mw = 5000;
    both(DT, 99);                       /* the carrier's rise: not a reading yet */
    CHECK_EQ(began, 1);
    CHECK_EQ(seen.on, 1);
    CHECK_EQ(seen.who, TUNER_WHO_OTHER);
    CHECK_EQ(seen.before, 0);
    both(300, 45);
    CHECK_EQ(began, 1);                 /* said once */
    CHECK_EQ(t.state, TUNER_IDLE);
    CHECK_EQ(tuner_want(&t), 0);
    CHECK_EQ(seen.before, 45);
    CHECK_EQ(seen.best, 45);
    CHECK_EQ(seen.after, 0);            /* not let go yet */
    CHECK_EQ(seen.swr, 45);
    CHECK_EQ(seen.mw, 5000);
    both(DT, 11);                       /* one low reading alone is no best */
    both(DT, 45);
    CHECK_EQ(seen.best, 45);
    both(DT, 20);                       /* the knobs turned: each step held */
    both(DT, 18);
    CHECK_EQ(seen.best, 20);
    both(DT * 2, 12);
    CHECK_EQ(seen.best, 12);
    both(200, 14);                      /* past the dip */
    CHECK_EQ(seen.best, 12);
    CHECK_EQ(seen.swr, 14);
    CHECK_EQ(seen.before, 45);
    both(DT, -1);                       /* too little power to read for a moment */
    CHECK_EQ(seen.on, 1);
    CHECK_EQ(seen.swr, 0);
    both(DT, 10);                       /* ... and the first one after the gap is alone again */
    CHECK_EQ(seen.best, 12);
    both(DT, 14);
    in.on = 0;                          /* let go: where it was left, and all of it kept */
    both(6000, -1);
    CHECK_EQ(seen.on, 0);
    CHECK_EQ(seen.who, TUNER_WHO_OTHER);
    CHECK_EQ(seen.before, 45);
    CHECK_EQ(seen.after, 14);
    CHECK_EQ(seen.best, 12);
    CHECK_EQ(seen.swr, 0);
    CHECK_EQ(seen.mw, -1);
    CHECK_EQ(began, 1);
    in.on = 1;                          /* the next key-down: anew */
    both(DT * 2, 30);
    CHECK_EQ(began, 2);
    CHECK_EQ(seen.before, 30);
    CHECK_EQ(seen.after, 0);
    CHECK_EQ(seen.best, 0);             /* one reading so far */
    in.on = 0;
    both(DT, -1);
    CHECK_EQ(seen.after, 30);
    CHECK_EQ(seen.best, 0);

    ready();                            /* TUNE's carrier: the sequence's own before and after */
    tuner_seen_init(&seen);
    began = 0;
    CHECK_EQ(tuner_ask(&t, &ask), 1);
    both(DT, 45);
    CHECK_EQ(seen.on, 0);
    in.on = 1;
    both(2500, 45);
    CHECK_EQ(seen.who, TUNER_WHO_TUNE);
    CHECK_EQ(seen.before, t.before);
    CHECK_EQ(seen.before, 45);
    for (int k = 0; k < 60; k++)        /* the search */
        both(DT * 2, 20 + (k * 37) % 80);
    CHECK_EQ(seen.after, 0);
    CHECK(seen.best >= 20 && seen.best < 45);
    both(TUNER_STILL_MS + DT, 13);
    CHECK_EQ(t.state, TUNER_SETTLED);
    CHECK_EQ(seen.after, 13);
    CHECK_EQ(seen.best, 13);            /* what it settled on was held */
    in.on = 0;
    both(DT, -1);
    CHECK_EQ(t.state, TUNER_DONE);
    ask.open = 0;                       /* a TUNE refused after it: the sequence forgets, the numbers stay */
    CHECK_EQ(tuner_ask(&t, &ask), 0);
    CHECK_EQ(t.before, 0);
    both(1000, -1);
    CHECK_EQ(seen.who, TUNER_WHO_TUNE);
    CHECK_EQ(seen.before, 45);
    CHECK_EQ(seen.after, 13);
    CHECK_EQ(seen.best, 13);
    CHECK_EQ(began, 0);                 /* none of it was the operator's */
    in.on = 1;                          /* now the operator keys */
    both(DT, 25);
    CHECK_EQ(began, 1);
    CHECK_EQ(seen.who, TUNER_WHO_OTHER);

    ready();                            /* a tune the PTT ended: the key-down stays TUNE's, though it goes on */
    tuner_seen_init(&seen);
    began = 0;
    tuner_ask(&t, &ask);
    in.on = 1;
    both(800, 45);
    in.ptt = 1;
    both(3000, 20);
    CHECK_EQ(t.state, TUNER_STOPPED);
    CHECK_EQ(t.why, TUNER_W_PTT);
    CHECK_EQ(seen.who, TUNER_WHO_TUNE);
    CHECK_EQ(seen.on, 1);               /* and is still read */
    CHECK_EQ(seen.swr, 20);
    CHECK_EQ(seen.best, 20);
    CHECK_EQ(began, 0);

    ready();                            /* TUNE touched again before its carrier showed: what comes up then is TUNE's */
    tuner_seen_init(&seen);
    began = 0;
    tuner_ask(&t, &ask);
    both(DT, -1);
    tuner_stop(&t);
    CHECK_EQ(t.state, TUNER_STOPPED);
    CHECK_EQ(tuner_running(&t), 0);
    ours = 1;                           /* its carrier's own run is not over */
    in.on = 1;
    both(DT * 4, 45);
    CHECK_EQ(began, 0);                 /* not the operator's: the page goes on saying Stopped */
    CHECK_EQ(seen.who, TUNER_WHO_TUNE);
    CHECK_EQ(seen.on, 1);
    CHECK_EQ(seen.swr, 45);
    in.on = 0;
    both(DT, -1);
    ours = 0;                           /* that run over: the next key-down is the operator's */
    in.on = 1;
    both(DT, 45);
    CHECK_EQ(began, 1);
    CHECK_EQ(seen.who, TUNER_WHO_OTHER);

    for (int n = 0; n < 2000; n++) {    /* anything at all: it only reads */
        int best = 0, on = 0;

        ready();
        tuner_seen_init(&seen);
        if (n & 1)
            tuner_ask(&t, &ask);
        for (int k = 0; k < 300; k++) {
            in.dt_ms = 1 + (int)(rnd() % 120);
            in.on = rnd() % 40 != 0 ? (k ? in.on : 1) : !in.on;
            in.swr = rnd() % 20 == 0 ? -1 : 10 + (int)(rnd() % 90);
            in.mw = rnd() % 10 == 0 ? -1 : (int)(rnd() % 10000);
            ours = rnd() % 6 == 0;
            tuner_poll(&t, &in);
            began = tuner_seen_poll(&seen, &t, &in, ours);
            CHECK_EQ(seen.on, in.on);
            CHECK(!began || (in.on && !on && !tuner_running(&t) && !ours));    /* only at a key-down, never TUNE's */
            CHECK(!(in.on && !on) || began == (seen.who == TUNER_WHO_OTHER));
            if (in.on && !on)
                best = 0;
            CHECK(seen.best == best || (seen.best >= 10 && (!best || seen.best < best)));       /* down only */
            CHECK(in.on || (seen.swr == 0 && seen.mw == -1));
            CHECK(seen.who != TUNER_WHO_OTHER || !seen.after || !in.on);       /* its after: once let go */
            CHECK(seen.who != TUNER_WHO_TUNE || !in.on || (seen.before == t.before && seen.after == t.after));
            best = seen.best;
            on = in.on;
        }
    }
    ours = 0;
}

int main(void)
{
    types();
    bar();
    seen_runs();
    refusals();
    results();
    no_power();
    timeouts();
    stops();
    settings_bytes();
    random_runs();
    return check_done("test_tuner");
}
