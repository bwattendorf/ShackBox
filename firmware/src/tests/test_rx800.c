/* rx800.c: the 800 MHz receive-only option (drivers/rx800.h). The cellular
 * edges and ranges below are written out from 47 CFR 15.121 and the task's
 * numbers, not taken from the code under test, so a wrong constant fails
 * here. No hardware: the harmonic sub-CPU tune itself is in radio.c and is
 * not exercised here (it needs a radio). */
#include "host.h"
#include "lib.h"
#include "../drivers/rx800.c"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

/* The normal band table (drivers/radio.c band_of): 30 kHz .. 470 MHz. The
 * gate below is given this as @in_band, exactly as radio_can_tune does
 * (rx800_tune_ok(hz, band_of(hz) >= 0)). */
static int in_band(uint32_t hz)
{
    return hz >= 30000u && hz < 470000000u;
}

/* radio_can_tune's exact composition, so this test exercises the gate the
 * way the tuning code does. Every live-tune entry point (the dial, a typed
 * frequency, a memory channel, the scanner, the console, CI-V) reaches the
 * hardware through radio_set -> radio_can_tune, so a frequency this refuses
 * is refused from all of them. */
static int can_tune(uint32_t hz)
{
    return rx800_tune_ok(hz, in_band(hz));
}

/* --------------------------------------------------- the cellular block */

static void cellular_edges(void)
{
    /* the four edges, inclusive, and one Hz on each side */
    CHECK(rx800_cellular(824000000u));              /* lower edge of band 1, inside */
    CHECK(!rx800_cellular(823999999u));             /* one Hz below: not cellular */
    CHECK(rx800_cellular(849000000u));              /* upper edge of band 1, inside */
    CHECK(!rx800_cellular(849000001u));             /* one Hz above: not cellular */
    CHECK(rx800_cellular(869000000u));              /* lower edge of band 2 */
    CHECK(!rx800_cellular(868999999u));
    CHECK(rx800_cellular(894000000u));              /* upper edge of band 2 */
    CHECK(!rx800_cellular(894000001u));
    /* the gap between the two cellular bands (849..869) is not blocked */
    CHECK(!rx800_cellular(850000000u));
    CHECK(!rx800_cellular(868000000u));
}

/* every frequency in both cellular segments, each edge +-1 Hz, is refused
 * from the tuning gate whether the option is on or off (the hard block) */
static void cellular_block(void)
{
    static const struct { uint32_t lo, hi; } seg[] = {
        { 824000000u, 849000000u }, { 869000000u, 894000000u },
    };

    for (int on = 0; on <= 1; on++) {
        rx800_set_enabled(on);
        for (unsigned s = 0; s < sizeof seg / sizeof seg[0]; s++) {
            /* a step across the segment, plus the exact edges +-1 Hz */
            for (uint32_t hz = seg[s].lo; hz <= seg[s].hi; hz += 25000u) {
                CHECK(rx800_cellular(hz));
                CHECK_EQ(can_tune(hz), 0);          /* never tunable */
                /* even if something ever marked it "in band", the hard
                 * block still wins */
                CHECK_EQ(rx800_tune_ok(hz, 1), 0);
            }
            CHECK_EQ(can_tune(seg[s].hi), 0);        /* the exact top edge */
            CHECK_EQ(can_tune(seg[s].lo - 1u), on);  /* one Hz below the block: extended, so on only when enabled */
            CHECK_EQ(can_tune(seg[s].hi + 1u), on);  /* one Hz above: extended */
        }
    }
    rx800_set_enabled(0);
}

/* ---------------------------------------------- the extended range gate */

static void extended_gate(void)
{
    /* off by default (after rx800_set_enabled(0)): the extended range is
     * not tunable, the normal range is */
    rx800_set_enabled(0);
    CHECK(!rx800_enabled());
    CHECK_EQ(can_tune(MHZ(470.0)), 0);              /* the first extended Hz, off */
    CHECK_EQ(can_tune(MHZ(500.0)), 0);              /* extended, off */
    CHECK_EQ(can_tune(MHZ(860.0)), 0);              /* extended (non-cellular), off */
    CHECK_EQ(can_tune(MHZ(146.52)), 1);             /* normal V/UHF: always */
    CHECK_EQ(can_tune(MHZ(14.074)), 1);             /* normal HF */
    CHECK_EQ(can_tune(MHZ(469.999)), 1);            /* the last normal Hz, below the extended range */

    /* on: the extended range opens, except the cellular segments */
    rx800_set_enabled(1);
    CHECK(rx800_enabled());
    CHECK_EQ(can_tune(MHZ(470.0)), 1);              /* bottom of the extended range */
    CHECK_EQ(can_tune(MHZ(500.0)), 1);
    CHECK_EQ(can_tune(MHZ(800.0)), 1);
    CHECK_EQ(can_tune(MHZ(860.0)), 1);              /* between the two cellular bands */
    CHECK_EQ(can_tune(MHZ(900.0)), 1);              /* top of the extended range */
    CHECK_EQ(can_tune(MHZ(900.0) + 1u), 0);         /* just past the top: not reachable */
    CHECK_EQ(can_tune(MHZ(830.0)), 0);              /* inside cellular band 1: refused even on */
    CHECK_EQ(can_tune(MHZ(880.0)), 0);              /* inside cellular band 2 */
    /* the normal range is unaffected by the option being on */
    CHECK_EQ(can_tune(MHZ(146.52)), 1);
    CHECK_EQ(can_tune(MHZ(0.5)), 1);
    CHECK_EQ(can_tune(10000u), 0);                  /* below 30 kHz: still nothing */
    rx800_set_enabled(0);
}

static void extended_test(void)
{
    CHECK(!rx800_extended(MHZ(469.999)));
    CHECK(rx800_extended(MHZ(470.0)));
    CHECK(rx800_extended(MHZ(900.0)));
    CHECK(!rx800_extended(MHZ(900.0) + 1u));
    CHECK(!rx800_extended(MHZ(146.52)));
}

/* ----------------------------------------------- the harmonic LO numbers */

static void harmonic(void)
{
    /* LO = (f + IF) / 2, the task's formula; the second harmonic (2*LO =
     * f + IF) mixes f down to the 39.35 MHz IF */
    CHECK_EQ(rx800_lo_hz(MHZ(860.0)), (MHZ(860.0) + RX800_IF_HZ) / 2u);
    CHECK_EQ(rx800_lo_hz(MHZ(470.0)), (MHZ(470.0) + RX800_IF_HZ) / 2u);
    CHECK_EQ(rx800_lo_hz(MHZ(900.0)), (MHZ(900.0) + RX800_IF_HZ) / 2u);
    CHECK_EQ(rx800_lo_hz(MHZ(146.52)), 0u);         /* not extended: no harmonic LO */

    /* the value fed to the sub-CPU's ordinary V/UHF path = LO - IF =
     * (f - IF)/2, so its own LO (that + IF) lands on the harmonic; about
     * 410 MHz for 860 MHz, as seen on the radio 2026-12-19 */
    CHECK_EQ(rx800_sub_hz(MHZ(860.0)), (MHZ(860.0) - RX800_IF_HZ) / 2u);
    CHECK(rx800_sub_hz(MHZ(860.0)) > MHZ(405.0) && rx800_sub_hz(MHZ(860.0)) < MHZ(415.0));
    /* the sub-CPU frequency is far below the wanted one (the harmonic, not
     * the direct injection, which would need the LO at f + IF and cannot
     * lock up there) */
    CHECK(rx800_sub_hz(MHZ(800.0)) < MHZ(800.0) / 2u);
    CHECK_EQ(rx800_sub_hz(MHZ(146.52)), 0u);
    /* the whole extended range maps to a sub-CPU frequency the V/UHF LO
     * can reach (well under 470 MHz), so every extended frequency is
     * reachable by the harmonic */
    for (uint32_t f = MHZ(470.0); f <= MHZ(900.0); f += MHZ(10.0)) {
        CHECK(rx800_sub_hz(f) < 470000000u);
        CHECK_EQ(rx800_lo_hz(f), rx800_sub_hz(f) + RX800_IF_HZ);
    }
}

/* ------------------------------------------------- the saved SET byte */

static void saved_byte(void)
{
    /* off at power-on (a fresh module, as rx800.c's static) */
    rx800_load(0);                                  /* a fresh install / reset: byte 0 */
    CHECK(!rx800_enabled());
    CHECK_EQ(rx800_saved(), 0);

    rx800_load(RX800_ON);                           /* a saved "on" */
    CHECK(rx800_enabled());
    CHECK_EQ(rx800_saved(), RX800_ON);

    rx800_load(0);                                  /* a reset: off again */
    CHECK(!rx800_enabled());

    /* any byte that is not exactly RX800_ON reads off (an older/garbled file) */
    for (int b = 0; b < 256; b++) {
        rx800_load(b);
        CHECK_EQ(rx800_enabled(), b == RX800_ON);
        CHECK_EQ(rx800_on_of(b), b == RX800_ON);
    }

    rx800_set_enabled(1);
    CHECK_EQ(rx800_saved(), RX800_ON);
    rx800_set_enabled(0);
    CHECK_EQ(rx800_saved(), 0);
}

int main(void)
{
    cellular_edges();
    cellular_block();
    extended_test();
    extended_gate();
    harmonic();
    saved_byte();
    return check_done("test_rx800");
}
