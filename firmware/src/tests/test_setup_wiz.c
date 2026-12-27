/* setup_wiz.c: the first-run setup wizard's rules. When it opens at a
 * start, which screens it shows from what the radio holds, what it
 * offers, why the band plan is the one in force, and that its NARROWER
 * key only ever narrows and never touches Transmit or the power. Made-up
 * calls and grids only. */
#include "host.h"
#include "lib.h"
#include "../app/setup_wiz.c"
#include "../app/station.c"
#include "../ui/str_id.h"

/* 1 if @sub is in @s (lib.h has no strstr) */
static int has(const char *s, const char *sub)
{
    int n = (int)strlen(sub);

    for (; s && *s; s++)
        if (!strncmp(s, sub, n))
            return 1;
    return 0;
}

static void put(char *dst, int size, const char *s)
{
    int n = (int)strlen(s);

    memset(dst, 0, size);
    memcpy(dst, s, n < size ? n : size - 1);
}

static struct setup_have have(const char *call, const char *grid, const char *dv, const char *gps, int wifi)
{
    struct setup_have h;

    memset(&h, 0, sizeof h);
    put(h.call, sizeof h.call, call);
    put(h.grid, sizeof h.grid, grid);
    put(h.dv_call, sizeof h.dv_call, dv);
    put(h.gps, sizeof h.gps, gps);
    h.wifi_net = wifi;
    h.dmr_id = h.nxdn_id = h.p25_id = 1;
    h.lookup = 1;
    return h;
}

/* opened at a power-up with the settings read and the byte not set; never
 * with no card (it would be back at every start), from an app, or done */
static void at_start(void)
{
    CHECK_EQ(setup_wiz_at_start(0, 1, 0), 1);           /* a fresh card, or a file from before the byte */
    CHECK_EQ(setup_wiz_at_start(1, 1, 0), 1);           /* anything but the one value */
    CHECK_EQ(setup_wiz_at_start(0xFF, 1, 0), 1);
    CHECK_EQ(setup_wiz_at_start(SETUP_DONE_SAVED, 1, 0), 0);
    CHECK_EQ(setup_wiz_at_start(0, 0, 0), 0);           /* the settings not read (no card) */
    CHECK_EQ(setup_wiz_at_start(0, 1, 1), 0);           /* back from an app */
    CHECK_EQ(setup_wiz_at_start(SETUP_DONE_SAVED, 0, 1), 0);
}

/* WELCOME, PLAN, CARD and DONE always; LANG only when a card translation
 * is there to choose; STATION only for a missing (or bad) call or grid;
 * CLOCK only when the UTC offset is Manual; WIFI only with no network */
static void steps_shown(void)
{
    struct setup_have h = have("W1BAW", "FN42", "W1BAW", "FN42ab", 1);

    CHECK_EQ(setup_wiz_steps(&h), SW_ALWAYS);           /* all there: the band plan and the card to look at */
    CHECK(SW_ALWAYS & SW_BIT(SW_WELCOME));
    CHECK(SW_ALWAYS & SW_BIT(SW_PLAN));
    CHECK(SW_ALWAYS & SW_BIT(SW_CARD));                 /* the SD card is always checked */
    CHECK(SW_ALWAYS & SW_BIT(SW_DONE));
    CHECK(!(SW_ALWAYS & (SW_BIT(SW_LANG) | SW_BIT(SW_STATION) | SW_BIT(SW_CLOCK) | SW_BIT(SW_WIFI) |
                         SW_BIT(SW_IDS) | SW_BIT(SW_KEYS))));
    h = have("W1BAW", "FN42", "W1BAW", "FN42ab", 1);
    h.lang_avail = 1;
    CHECK_EQ(setup_wiz_steps(&h), SW_ALWAYS | SW_BIT(SW_LANG));        /* a card language to pick */
    h = have("W1BAW", "FN42", "W1BAW", "FN42ab", 1);
    h.clock_manual = 1;
    CHECK_EQ(setup_wiz_steps(&h), SW_ALWAYS | SW_BIT(SW_CLOCK));       /* UTC offset still Manual */
    h = have("", "FN42", "", "", 1);
    CHECK_EQ(setup_wiz_steps(&h), SW_ALWAYS | SW_BIT(SW_STATION));     /* no call */
    h = have("W1", "FN42", "", "", 1);
    CHECK_EQ(setup_wiz_steps(&h), SW_ALWAYS | SW_BIT(SW_STATION));     /* not a call */
    h = have("W1BAW", "", "", "FN42ab", 1);
    CHECK_EQ(setup_wiz_steps(&h), SW_ALWAYS | SW_BIT(SW_STATION));     /* no grid saved, even with a fix */
    h = have("W1BAW", "ZZ99", "", "", 1);
    CHECK_EQ(setup_wiz_steps(&h), SW_ALWAYS | SW_BIT(SW_STATION));     /* not a grid */
    h = have("W1BAW", "FN42", "", "", 0);
    CHECK_EQ(setup_wiz_steps(&h), SW_ALWAYS | SW_BIT(SW_WIFI));        /* no network */
    for (int i = 0; i < 3; i++) {       /* any one of the three IDs missing */
        h = have("W1BAW", "FN42", "", "", 1);
        *(i == 0 ? &h.dmr_id : i == 1 ? &h.nxdn_id : &h.p25_id) = 0;
        CHECK_EQ(setup_wiz_steps(&h), SW_ALWAYS | SW_BIT(SW_IDS));
    }
    h = have("W1BAW", "FN42", "", "", 1);
    h.lookup = 0;
    CHECK_EQ(setup_wiz_steps(&h), SW_ALWAYS | SW_BIT(SW_KEYS));        /* Call Lookup is OFF */
    h = have("", "", "", "", 0);
    h.dmr_id = h.nxdn_id = h.p25_id = 0;
    h.lookup = 0;
    h.lang_avail = 1;
    h.clock_manual = 1;
    CHECK_EQ(setup_wiz_steps(&h), (unsigned)(SW_BIT(SW_N) - 1));       /* a fresh radio: every screen */
}

/* NEXT and BACK walk the screens shown, in order, and stop at the ends */
static void walk(void)
{
    unsigned all = SW_BIT(SW_N) - 1, few = SW_ALWAYS;
    int n;

    CHECK_EQ(setup_wiz_next(SW_WELCOME, all), SW_LANG);
    CHECK_EQ(setup_wiz_next(SW_LANG, all), SW_STATION);
    CHECK_EQ(setup_wiz_next(SW_STATION, all), SW_CLOCK);
    CHECK_EQ(setup_wiz_next(SW_CLOCK, all), SW_PLAN);
    CHECK_EQ(setup_wiz_next(SW_PLAN, all), SW_WIFI);
    CHECK_EQ(setup_wiz_next(SW_WIFI, all), SW_IDS);
    CHECK_EQ(setup_wiz_next(SW_IDS, all), SW_KEYS);
    CHECK_EQ(setup_wiz_next(SW_KEYS, all), SW_CARD);
    CHECK_EQ(setup_wiz_next(SW_CARD, all), SW_DONE);
    CHECK_EQ(setup_wiz_next(SW_DONE, all), SW_DONE);
    CHECK_EQ(setup_wiz_prev(SW_DONE, all), SW_CARD);
    CHECK_EQ(setup_wiz_prev(SW_LANG, all), SW_WELCOME);
    CHECK_EQ(setup_wiz_prev(SW_WELCOME, all), SW_WELCOME);
    CHECK_EQ(setup_wiz_next(SW_WELCOME, few), SW_PLAN);         /* LANG, STATION, CLOCK skipped: all there */
    CHECK_EQ(setup_wiz_next(SW_PLAN, few), SW_CARD);            /* WIFI skipped */
    CHECK_EQ(setup_wiz_next(SW_CARD, few), SW_DONE);
    CHECK_EQ(setup_wiz_prev(SW_DONE, few), SW_CARD);
    CHECK_EQ(setup_wiz_prev(SW_CARD, few), SW_PLAN);
    CHECK_EQ(setup_wiz_prev(SW_PLAN, few), SW_WELCOME);
    /* every walk forward from WELCOME ends on DONE, through each screen shown once */
    for (unsigned m = 0; m < SW_BIT(SW_N); m++) {
        unsigned steps = m | SW_ALWAYS, seen = 0;
        int at = SW_WELCOME, k = 0;

        while (at != SW_DONE && k++ < SW_N) {
            seen |= SW_BIT(at);
            at = setup_wiz_next(at, steps);
        }
        CHECK_EQ(at, SW_DONE);
        CHECK_EQ(seen | SW_BIT(SW_DONE), steps);
    }
    CHECK_EQ(setup_wiz_place(SW_WELCOME, all, &n), 1);
    CHECK_EQ(n, 10);
    CHECK_EQ(setup_wiz_place(SW_DONE, all, &n), 10);
    CHECK_EQ(setup_wiz_place(SW_PLAN, few, &n), 2);
    CHECK_EQ(n, 4);
    CHECK_EQ(setup_wiz_place(SW_DONE, few, &n), 4);
}

/* the call: DV My Station's MY CALL offered when no call is saved; the
 * grid: the GPS's square when it is not the one saved */
static void offers(void)
{
    char c[STATION_CALL_MAX + 1], g[STATION_GRID_LEN + 1];
    struct setup_have h = have("", "", "w1baw", "FN42ab", 0);

    CHECK_EQ(setup_wiz_call_offer(&h, c, sizeof c), 0);
    CHECK_STR(c, "W1BAW");                              /* in capitals, as My Station keeps it */
    CHECK_EQ(setup_wiz_grid_offer(&h, g), 0);
    CHECK_STR(g, "FN42");                               /* the square, not the six characters */
    h = have("N0CALL", "FN42", "W1BAW", "FN42cd", 0);
    CHECK_EQ(setup_wiz_call_offer(&h, c, sizeof c), -1);       /* a call saved: kept */
    CHECK_STR(c, "");
    CHECK_EQ(setup_wiz_grid_offer(&h, g), -1);          /* the GPS's square is the one saved */
    CHECK_STR(g, "");
    h = have("", "FN31", "", "FN42ab", 0);
    CHECK_EQ(setup_wiz_call_offer(&h, c, sizeof c), -1);       /* no DV call either: typed in My Station */
    CHECK_EQ(setup_wiz_grid_offer(&h, g), 0);           /* moved: the new square */
    CHECK_STR(g, "FN42");
    h = have("", "", "W1", "", 0);
    CHECK_EQ(setup_wiz_call_offer(&h, c, sizeof c), -1);       /* a DV call that is not a call */
    CHECK_EQ(setup_wiz_grid_offer(&h, g), -1);          /* no fix */
    h = have("", "", "W1BAW", "", 0);
    CHECK_EQ(setup_wiz_call_offer(&h, c, 5), -1);       /* no room */
}

/* why the plan is the one in force, for the PLAN screen */
static void plan_why(void)
{
    CHECK_EQ(setup_wiz_plan_why(0, 0, TXG_REGION_NARROW, TXG_REGION_NARROW, 0), SWP_CHECKING);
    CHECK_EQ(setup_wiz_plan_why(2, RADIO_REGION_HOLD, TXG_REGION_NARROW, TXG_REGION_NARROW, 0), SWP_HELD);
    CHECK_EQ(setup_wiz_plan_why(1, RADIO_REGION_JP | RADIO_REGION_HOLD, TXG_REGION_JP, TXG_REGION_JP, 1),
             SWP_HELD);                 /* held comes first: nothing transmits */
    CHECK_EQ(setup_wiz_plan_why(1, RADIO_REGION_JP, TXG_REGION_NARROW, TXG_REGION_JP, 1), SWP_JAPAN);
    CHECK_EQ(setup_wiz_plan_why(1, 0, TXG_REGION_US, TXG_REGION_US, 0), SWP_CODE);
    CHECK_EQ(setup_wiz_plan_why(1, 0, TXG_REGION_NARROW, TXG_REGION_NARROW, 0), SWP_UNKNOWN);
    CHECK_EQ(setup_wiz_plan_why(1, 0, TXG_REGION_US, TXG_REGION_EU, 0), SWP_CHOSEN);
    CHECK_EQ(setup_wiz_plan_why(1, 0, TXG_REGION_NARROW, TXG_REGION_UK, 0), SWP_CHOSEN);
}

/* NARROWER: from every plan, each press takes a plan inside the one
 * before (tx_guard's own rule), until the narrowest, where it takes
 * nothing and says a wider plan is the USB console's. Transmit stays
 * OFF and Max TX Power where it was, whatever is pressed; a J radio
 * never changes. The wizard has no way to widen. */
static void narrower_only_narrows(void)
{
    const char *note;

    for (int r = 0; r < TXG_REGION_N; r++) {
        int steps = 0, to;

        tx_guard_init();
        CHECK_EQ(tx_guard_set_region(r, 1), 0);         /* the USB console, Transmit OFF */
        CHECK_EQ(tx_guard_set_max_power(5), 0);
        for (;;) {
            int was = tx_guard_region();

            to = setup_wiz_narrow(&note);
            if (to < 0)
                break;
            CHECK(note == 0);
            CHECK_EQ(tx_guard_region(), to);
            CHECK(to != was);
            CHECK(tx_guard_plan_within(to, was));       /* a narrowing */
            CHECK(++steps < TXG_REGION_N);
        }
        CHECK_EQ(tx_guard_region(), TXG_REGION_NARROW);
        CHECK(note != 0 && has(note, "USB console"));
        CHECK_EQ(setup_wiz_narrow(&note), -1);          /* and again: still nothing */
        CHECK_EQ(tx_guard_region(), TXG_REGION_NARROW);
        CHECK_EQ(tx_guard_enabled(), 0);                /* Transmit OFF throughout */
        CHECK_EQ(tx_guard_max_power(), 5);              /* the power cap untouched */
    }
    /* Transmit ON (the operator's, before the wizard): narrowing is still
     * allowed, as from anywhere; it does not turn anything off or on */
    tx_guard_init();
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 1), 0);
    tx_guard_set_enabled(1);
    CHECK(setup_wiz_narrow(&note) >= 0);
    CHECK(tx_guard_plan_within(tx_guard_region(), TXG_REGION_US));
    CHECK_EQ(tx_guard_enabled(), 1);
    /* a J radio: locked to Japan's, nothing taken */
    tx_guard_init();
    tx_guard_set_radio_jp();
    CHECK_EQ(setup_wiz_narrow(&note), -1);
    CHECK(note != 0 && has(note, "locked"));
    CHECK_EQ(tx_guard_region(), TXG_REGION_JP);
    tx_guard_init();
}

/* the last screen (Bruce, 2026-12-24): Transmit OFF until turned on, which
 * gives full power (100 %), and 70 cm still needs testing */
static void done_text(void)
{
    const char *t = STR_SETUP_DONE_TEXT_EN;

    CHECK(has(t, "Transmit is OFF"));
    CHECK(has(t, "SET > Function > Transmit"));
    CHECK(has(t, "100 %"));
    CHECK(has(t, "70 cm"));
}

int main(void)
{
    at_start();
    steps_shown();
    walk();
    offers();
    plan_why();
    narrower_only_narrows();
    done_text();
    return check_done("test_setup_wiz");
}
