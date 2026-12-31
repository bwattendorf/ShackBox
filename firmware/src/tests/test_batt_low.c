/* batt_low.c: the low battery's warning and power-off thresholds (Fix
 * 2026-12-18: the radio fell back to stock at ~6.5 V on USB power) */
#include <stdio.h>
#include "host.h"
#include "../app/batt_low.c"

/* @n readings of @mv; the events seen, as a bit mask (1 << event) */
static unsigned feed(struct batt_low *b, int mv, int n, int tx)
{
    unsigned seen = 0;

    for (int i = 0; i < n; i++)
        seen |= 1u << batt_low_step(b, mv, tx);
    return seen;
}

static void thresholds(void)
{
    /* the values and their order: stock's red bar, a margin over the
     * brown-out seen at 6.5 V, below 2 x 3.7 V nominal */
    CHECK_EQ(BATT_LOW_MV, 6900);
    CHECK_EQ(BATT_OFF_MV, 6600);
    CHECK(BATT_OFF_MV > 6500);
    CHECK(BATT_SANE_MV < BATT_OFF_MV && BATT_OFF_MV < BATT_LOW_MV && BATT_LOW_MV < BATT_CLEAR_MV);
    CHECK(BATT_CLEAR_MV < 7400);
}

static void full_and_dc(void)
{
    struct batt_low b = { 0 };

    CHECK_EQ(feed(&b, 8200, 100, 0), 1u << BATT_NONE);  /* full */
    CHECK_EQ(feed(&b, 7400, 100, 0), 1u << BATT_NONE);  /* nominal */
    CHECK_EQ(feed(&b, 13800, 100, 0), 1u << BATT_NONE); /* external DC */
    CHECK_EQ(feed(&b, BATT_LOW_MV + 1, 100, 0), 1u << BATT_NONE);
}

static void warn(void)
{
    struct batt_low b = { 0 };

    /* BATT_SECONDS readings in a row at the mark: one warning, on the last */
    CHECK_EQ(feed(&b, BATT_LOW_MV, BATT_SECONDS - 1, 0), 1u << BATT_NONE);
    CHECK_EQ(batt_low_step(&b, BATT_LOW_MV, 0), BATT_WARN);
    CHECK_EQ(feed(&b, 6800, 100, 0), 1u << BATT_NONE);  /* said once */
    /* between the marks: still low, nothing new */
    CHECK_EQ(feed(&b, 7000, 30, 0), 1u << BATT_NONE);
    CHECK(b.warned);
    /* above the clear mark: cleared once */
    CHECK_EQ(batt_low_step(&b, BATT_CLEAR_MV, 0), BATT_CLEAR);
    CHECK(!b.warned);
    CHECK_EQ(feed(&b, BATT_CLEAR_MV, 30, 0), 1u << BATT_NONE);
    /* low again: warned again */
    CHECK_EQ(feed(&b, 6850, BATT_SECONDS, 0), 1u << BATT_NONE | 1u << BATT_WARN);
}

static void glitches(void)
{
    struct batt_low b = { 0 };

    /* a dip shorter than BATT_SECONDS readings: nothing */
    for (int k = 0; k < 20; k++) {
        CHECK_EQ(feed(&b, 6400, BATT_SECONDS - 1, 0), 1u << BATT_NONE);
        CHECK_EQ(feed(&b, 7300, 1, 0), 1u << BATT_NONE);
    }
    CHECK(!b.warned && !b.off);
    /* no reading yet (-1), a dead ADC (0) or nonsense: never off */
    CHECK_EQ(feed(&b, -1, 1000, 0), 1u << BATT_NONE);
    CHECK_EQ(feed(&b, 0, 1000, 0), 1u << BATT_NONE);
    CHECK_EQ(feed(&b, BATT_SANE_MV - 1, 1000, 0), 1u << BATT_NONE);
    CHECK(!b.warned && !b.off);
    /* a bad reading starts the count again */
    CHECK_EQ(feed(&b, 6400, BATT_SECONDS - 1, 0), 1u << BATT_NONE);
    CHECK_EQ(feed(&b, 0, 1, 0), 1u << BATT_NONE);
    CHECK_EQ(feed(&b, 6400, BATT_SECONDS - 1, 0), 1u << BATT_NONE);
    CHECK(!b.off);
}

static void transmitting(void)
{
    struct batt_low b = { 0 };

    /* the sag while transmitting does not count, however long */
    CHECK_EQ(feed(&b, 6000, 1000, 1), 1u << BATT_NONE);
    CHECK(!b.warned && !b.off);
    /* nor does it start the count again: receive readings add up across it */
    CHECK_EQ(feed(&b, 6500, BATT_SECONDS - 1, 0), 1u << BATT_NONE);
    CHECK_EQ(feed(&b, 6000, 50, 1), 1u << BATT_NONE);
    CHECK_EQ(batt_low_step(&b, 6500, 0), BATT_OFF);
}

static void off(void)
{
    struct batt_low b = { 0 };

    /* a battery running down a step a second: warned first, then off,
     * once, at or above BATT_OFF_MV - nothing below the 6.5 V seen */
    int warned_at = 0, off_at = 0;

    for (int mv = 7400; mv >= 6000 && !off_at; mv -= 5) {
        enum batt_event e = batt_low_step(&b, mv, 0);

        if (e == BATT_WARN)
            warned_at = mv;
        if (e == BATT_OFF)
            off_at = mv;
    }
    CHECK(warned_at && warned_at <= BATT_LOW_MV && warned_at > BATT_OFF_MV);
    CHECK(off_at && off_at <= BATT_OFF_MV && off_at > 6500);
    printf("falling 5 mV a second: warned at %d mV, off at %d mV\n", warned_at, off_at);
    /* after BATT_OFF nothing more, even a recovery */
    CHECK_EQ(feed(&b, 8000, 100, 0), 1u << BATT_NONE);
    CHECK_EQ(feed(&b, 6000, 100, 0), 1u << BATT_NONE);
    /* straight to empty: off after BATT_SECONDS readings */
    {
        struct batt_low c = { 0 };

        CHECK_EQ(feed(&c, 6200, BATT_SECONDS - 1, 0), 1u << BATT_NONE);
        CHECK_EQ(batt_low_step(&c, 6200, 0), BATT_OFF);
    }
    CHECK_EQ(batt_low_step(0, 6000, 0), BATT_NONE);       /* no state: nothing */
}

/* the status bar's notes (issue: BATTERY LOW while transmitting on a good
 * battery) */
static int notes(struct batt_note *b, int percent, int n, int fed, int tx)
{
    int said = 0;

    for (int i = 0; i < n; i++) {
        int s = batt_note_step(b, percent, fed, tx);

        CHECK(!s || !said);             /* once */
        if (s)
            said = s;
    }
    return said;
}

static void note(void)
{
    struct batt_note b = { 0, 0 };

    CHECK_EQ(notes(&b, 60, 5, 0, 0), 0);
    CHECK_EQ(notes(&b, 10, 60, 0, 1), 0);       /* the sag of a minute's transmission */
    CHECK_EQ(notes(&b, 10, BATT_NOTE_N - 1, 0, 0), 0);  /* its last reading comes late */
    CHECK_EQ(notes(&b, 60, 5, 0, 0), 0);
    for (int i = 0; i < 20; i++) {              /* FT8, WSPR: over after over */
        CHECK_EQ(notes(&b, 3, 15, 0, 1), 0);
        CHECK_EQ(notes(&b, 3, 1, 0, 0), 0);
        CHECK_EQ(notes(&b, 60, 14, 0, 0), 0);
    }
    CHECK_EQ(notes(&b, 15, 60, 0, 0), 15);      /* really low: said, once */
    CHECK_EQ(notes(&b, 18, 60, 0, 0), 0);
    CHECK_EQ(notes(&b, 15, 60, 0, 0), 0);       /* not again before it was over 20 % */
    CHECK_EQ(notes(&b, 5, 60, 0, 0), 5);
    CHECK_EQ(notes(&b, 12, 60, 0, 0), 0);
    CHECK_EQ(notes(&b, 21, 1, 1, 0), 0);        /* charged */
    CHECK_EQ(notes(&b, 15, 60, 1, 0), 0);       /* on DC or charging: nothing */
    CHECK_EQ(notes(&b, 15, 60, 0, 0), 15);
    CHECK_EQ(notes(&b, -1, 60, 0, 0), 0);
}

int main(void)
{
    note();
    thresholds();
    full_and_dc();
    warn();
    glitches();
    transmitting();
    off();
    return check_done("test_batt_low");
}
