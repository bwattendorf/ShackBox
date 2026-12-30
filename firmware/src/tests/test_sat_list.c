/* sat_list.c (TLE.TXT and SATS.TXT) and sat_tune.c (TRACK's tuning); bad
 * card files through them and sat_look.c's pass search */
#include <stdio.h>
#include <string.h>
#include "host.h"
#include "../apps/sat/sat_math.c"
#include "../app/civil.c"
#include "../apps/sat/sat_sgp4.c"
#include "../apps/sat/sat_list.c"
#include "../apps/sat/sat_look.c"
#include "../apps/sat/sat_tune.c"
#include "../apps/sat/sat_up.c"

static const char TLE[] =
    "ISS (ZARYA)\r\n"
    "1 25544U 98067A   08264.51782528 -.00002182  00000-0 -11606-4 0  2927\r\n"
    "2 25544  51.6416 247.4627 0006703 130.5360 325.0288 15.72125391563537\r\n"
    "\r\n"
    "BADSUM\n"
    "1 25544U 98067A   08264.51782528 -.00002182  00000-0 -11606-4 0  2928\n"
    "2 25544  51.6416 247.4627 0006703 130.5360 325.0288 15.72125391563537\n"
    /* the two-line form, no name: the verification set's 00005 */
    "1 00005U 58002B   00179.78495062  .00000023  00000-0  28098-4 0  4753\n"
    "2 00005  34.2682 348.7242 1859667 331.7664  19.3264 10.82419157413667\n";

static void lines(void)
{
    uint32_t cat, hz;
    int mode;
    char name[SAT_NAME];

    CHECK_EQ(sat_list_line("25544 145.800 FM ISS voice", 26, &cat, &hz, &mode, name), 1);
    CHECK_EQ(cat, 25544);
    CHECK_EQ(hz, 145800000);
    CHECK_EQ(mode, SAT_MODE_FM);
    CHECK_STR(name, "ISS voice");
    CHECK_EQ(sat_list_line("  44909\t435.640  usb\r", 22, &cat, &hz, &mode, name), 1);
    CHECK_EQ(hz, 435640000);
    CHECK_EQ(mode, SAT_MODE_USB);
    CHECK_STR(name, "");
    CHECK_EQ(sat_list_line("7530 145.9505 CW", 16, &cat, &hz, &mode, name), 1);
    CHECK_EQ(hz, 145950500);
    CHECK_EQ(mode, SAT_MODE_CW);
    CHECK_EQ(sat_list_line("1 436.795123 FM A very long satellite name", 42, &cat, &hz, &mode, name), 1);
    CHECK_EQ(hz, 436795123);
    CHECK_EQ((int)strlen(name), SAT_NAME - 1);
    CHECK_EQ(sat_list_line("# a comment", 11, &cat, &hz, &mode, name), 0);
    CHECK_EQ(sat_list_line("   ", 3, &cat, &hz, &mode, name), 0);
    CHECK_EQ(sat_list_line("25544 145.800 DV ISS", 20, &cat, &hz, &mode, name), -1);
    CHECK_EQ(sat_list_line("25544 145.8.0 FM", 16, &cat, &hz, &mode, name), -1);
    CHECK_EQ(sat_list_line("ISS 145.800 FM", 14, &cat, &hz, &mode, name), -1);
    CHECK_EQ(sat_list_line("25544", 5, &cat, &hz, &mode, name), -1);
    CHECK_EQ(sat_list_line("25544 0 FM", 10, &cat, &hz, &mode, name), -1);
    CHECK_STR(sat_list_mode_name(SAT_MODE_LSB), "LSB");
    CHECK_STR(sat_list_mode_name(99), "");
}

/* the uplink's words after the name */
static int up_of(const char *l, int mode, struct sat_up *u)
{
    return sat_list_up(l, (int)strlen(l), mode, u);
}

static void uplinks(void)
{
    static const char *const bad[] = {
        "27607 436.795 FM SO-50 up=", "27607 436.795 FM SO-50 up=145,85", "27607 436.795 FM SO-50 up=145.850 tone=6",
        "27607 436.795 FM SO-50 up=145.850 tone=300", "27607 436.795 FM SO-50 up=145.850 inv",
        "27607 436.795 FM SO-50 up=145.850 67.0", "27607 436.795 FM SO-50 up=145.850 up=145.900",
    };
    static struct sat_entry e;
    uint32_t cat, hz;
    int mode;
    char name[SAT_NAME];
    struct sat_up u;
    const char *l = "27607 436.795 FM SO-50 UP=145.850 tone=67.0 arm=74.4";

    CHECK_EQ(sat_list_line(l, (int)strlen(l), &cat, &hz, &mode, name), 1);
    CHECK_STR(name, "SO-50");
    CHECK_EQ(up_of(l, mode, &u), 1);
    CHECK_EQ(u.hz, 145850000);
    CHECK_EQ(u.tone, 670);
    CHECK_EQ(u.arm, 744);
    CHECK_EQ(u.half_hz, 0);
    CHECK_EQ(up_of("25544 145.800 FM ISS voice", SAT_MODE_FM, &u), 0);
    CHECK_EQ(u.hz, 0);
    CHECK_EQ(up_of("44909 435.640 USB RS-44 up=145.965 inv pass=60 # note", SAT_MODE_USB, &u), -1);   /* no notes at the end */
    CHECK_EQ(up_of("44909 435.640 USB RS-44 up=145.965 inv pass=60\r", SAT_MODE_USB, &u), 1);
    CHECK_EQ(u.half_hz, 30000);
    CHECK_EQ(u.inv, 1);
    CHECK_EQ(up_of("44909 435.640 USB up=145.965", SAT_MODE_USB, &u), 1);
    CHECK_EQ(u.half_hz, 10000);
    CHECK_EQ(up_of("44909 435.640 AM up=145.965", SAT_MODE_AM, &u), -1);
    CHECK_EQ(up_of("44909 435.640 USB up=145.965 tone=67.0", SAT_MODE_USB, &u), -1);
    for (int i = 0; i < (int)(sizeof bad / sizeof bad[0]); i++) {
        CHECK_EQ(up_of(bad[i], SAT_MODE_FM, &u), -1);
        CHECK_EQ(u.hz, 0);              /* left out whole */
        CHECK_EQ(sat_list_line(bad[i], (int)strlen(bad[i]), &cat, &hz, &mode, name), 1);       /* and still listened to */
    }
    /* where it hears us: up by as much as the dial went down, if it inverts */
    e.down_hz = 435640000;
    e.mode = SAT_MODE_USB;
    CHECK_EQ(sat_up_at(&e, 0, 0), 0);
    e.up = (struct sat_up){ .hz = 145965000, .half_hz = 30000, .inv = 1 };
    CHECK_EQ(sat_up_at(&e, 0, 0), 145965000);
    CHECK_EQ(sat_up_at(&e, 10000, 0), 145955000);
    CHECK_EQ(sat_up_at(&e, -10000, 150), 145975150);
    CHECK_EQ(sat_up_at(&e, 30000, 0), 145935000);
    CHECK_EQ(sat_up_at(&e, 30001, 0), 0);
    CHECK_EQ(sat_up_mode(&e), SAT_MODE_LSB);
    e.up.inv = 0;
    CHECK_EQ(sat_up_at(&e, 10000, 0), 145975000);
    CHECK_EQ(sat_up_mode(&e), SAT_MODE_USB);
    e.mode = SAT_MODE_CW;
    e.up.inv = 1;
    CHECK_EQ(sat_up_mode(&e), SAT_MODE_CW);
    e.mode = SAT_MODE_FM;
    e.up = (struct sat_up){ .hz = 145850000 };
    CHECK_EQ(sat_up_at(&e, 4000, 500), 145850000);      /* a channel */
    /* the Doppler: sent there, it arrives where it should, coming and going */
    for (int r = -7; r <= 7; r++) {
        int64_t sent = sat_uplink_hz(145850000, r), heard = sat_doppler_hz(sent, r);

        CHECK(heard >= 145850000 - 1 && heard <= 145850000 + 1);
        CHECK_EQ(r < 0 ? sent < 145850000 : r > 0 ? sent > 145850000 : sent == 145850000, 1);
        CHECK((sent > 145850000 ? sent - 145850000 : 145850000 - sent) + 8000 <= (int64_t)sat_up_room(&e));
    }
}

static struct sat_set set;

static void build(void)
{
    static const char sats[] =
        "# NORAD MHz mode name\n"
        "5 145.000 USB\n"
        "25544 145.800 FM\n"
        "99999 435.000 FM GONE\n"
        "what\n";

    /* no SATS.TXT: every good set, the name lines' names */
    CHECK_EQ(sat_list_build(&set, TLE, (int)strlen(TLE), 0, 0), 2);
    CHECK_EQ(set.tle_sets, 2);
    CHECK_EQ(set.tle_bad, 1);
    CHECK_STR(set.e[0].name, "ISS (ZARYA)");
    CHECK_EQ(set.e[0].down_hz, 0);
    CHECK_STR(set.e[1].name, "5");
    CHECK_EQ(set.e[1].tle.catalog, 5);

    /* SATS.TXT: its order, its downlinks; the missing and the bad counted */
    CHECK_EQ(sat_list_build(&set, TLE, (int)strlen(TLE), sats, (int)strlen(sats)), 2);
    CHECK_EQ(set.e[0].tle.catalog, 5);
    CHECK_EQ(set.e[0].mode, SAT_MODE_USB);
    CHECK_EQ(set.e[1].tle.catalog, 25544);
    CHECK_EQ(set.e[1].down_hz, 145800000);
    CHECK_STR(set.e[1].name, "ISS (ZARYA)");
    CHECK_EQ(set.sats_lines, 3);
    CHECK_EQ(set.sats_bad, 1);
    CHECK_EQ(set.missing, 1);
    CHECK_EQ(set.first_missing, 99999);
    CHECK_EQ(set.more, 0);

    /* one satellite, two downlinks: both rows, one element set */
    {
        static const char two[] = "25544 437.800 FM ISS rptr\n25544 145.800 FM ISS voice\n";

        CHECK_EQ(sat_list_build(&set, TLE, (int)strlen(TLE), two, (int)strlen(two)), 2);
        CHECK_STR(set.e[0].name, "ISS rptr");
        CHECK_EQ(set.e[0].down_hz, 437800000);
        CHECK_STR(set.e[1].name, "ISS voice");
        CHECK_EQ(set.e[1].tle.catalog, 25544);
        CHECK_EQ(set.missing, 0);
    }
    /* empty files */
    CHECK_EQ(sat_list_build(&set, "", 0, "", 0), 0);
    CHECK_EQ(set.tle_sets, 0);
    /* a line 2 with no line 1 before it, and a name with no lines */
    CHECK_EQ(sat_list_build(&set, TLE + 13 + 71, (int)strlen(TLE) - 13 - 71, 0, 0), 1);
}

static void many(void)
{
    static char tle[40 * 142 + 1], sats[40 * 24];
    int at = 0, st = 0;

    for (int i = 0; i < 40; i++) {
        char l1[80], l2[80];

        snprintf(l1, sizeof l1, "1 %05dU 98067A   08264.51782528 -.00002182  00000-0 -11606-4 0  292", 100 + i);
        snprintf(l2, sizeof l2, "2 %05d  51.6416 247.4627 0006703 130.5360 325.0288 15.7212539156353", 100 + i);
        at += snprintf(tle + at, sizeof tle - at, "%s%d\n%s%d\n", l1, sat_tle_checksum(l1, 68), l2,
                       sat_tle_checksum(l2, 68));
        st += snprintf(sats + st, sizeof sats - st, "%d 145.%03d FM\n", 100 + i, i);
    }
    CHECK_EQ(sat_list_build(&set, tle, at, 0, 0), SAT_MAX);
    CHECK_EQ(set.more, 1);
    CHECK_EQ(sat_list_build(&set, tle, at, sats, st), SAT_MAX);
    CHECK_EQ(set.more, 1);
    CHECK_EQ(set.e[SAT_MAX - 1].down_hz, 145000000u + (SAT_MAX - 1) * 1000u);
}

static void tune(void)
{
    struct sat_tune t;
    uint32_t radio = 145790000;

    /* the first step: tuned */
    sat_tune_start(&t);
    CHECK_EQ(sat_tune_step(&t, 145803404, radio, 0), 145803404);
    /* the radio not there yet (it reports the old one): nothing again */
    CHECK_EQ(sat_tune_step(&t, 145803400, radio, 0), 0);
    radio = 145803404;
    CHECK_EQ(sat_tune_step(&t, 145803398, radio, 0), 0);      /* 6 Hz: under the SSB step */
    CHECK_EQ(sat_tune_step(&t, 145803390, radio, 0), 145803390);
    radio = 145803390;
    /* the operator turns the dial 500 Hz up: kept, and followed */
    radio += 500;
    CHECK_EQ(sat_tune_step(&t, 145803380, radio, 0), 145803880);
    CHECK_EQ(t.offset, 500);
    radio = 145803880;
    CHECK_EQ(sat_tune_step(&t, 145803370, radio, 0), 145803870);
    radio = 145803870;
    /* the radio rounding ours by a hertz is not the operator */
    radio = 145803871;
    CHECK_EQ(sat_tune_step(&t, 145803370, radio, 0), 0);
    CHECK_EQ(t.offset, 500);

    /* the page's dial (sat_tune_turn): up the passband, followed, and held */
    sat_tune_start(&t);
    CHECK_EQ(sat_tune_step(&t, 435645000, 435645000, 0), 435645000);
    sat_tune_turn(&t, 5000);
    CHECK_EQ(sat_tune_step(&t, 435644990, 435645000, 0), 435649990);
    CHECK_EQ(sat_tune_step(&t, 435644980, 435645000, 0), 435649980);  /* the radio still on our last but one */
    CHECK_EQ(t.offset, 5000);
    sat_tune_turn(&t, -7000);
    CHECK_EQ(sat_tune_step(&t, 435644980, 435649980, 0), 435642980);
    CHECK_EQ(t.offset, -2000);
    sat_tune_turn(&t, 2000000000);
    CHECK_EQ(t.offset, SAT_TUNE_MAX);
    sat_tune_turn(&t, -2000000000);
    CHECK_EQ(t.offset, -SAT_TUNE_MAX);

    /* FM: on the 100 Hz, and 100 Hz steps */
    sat_tune_start(&t);
    CHECK_EQ(sat_tune_step(&t, 436805433, 436795000, 1), 436805400);
    radio = 436805400;
    CHECK_EQ(sat_tune_step(&t, 436805390, radio, 1), 0);
    CHECK_EQ(sat_tune_step(&t, 436805360, radio, 1), 0);      /* rounds to 436805400: there */
    CHECK_EQ(sat_tune_step(&t, 436805330, radio, 1), 436805300);  /* one step off */
    radio = 436805300;
    CHECK_EQ(sat_tune_step(&t, 436805240, radio, 1), 436805200);
    /* nothing known of the radio: from our last */
    sat_tune_start(&t);
    CHECK_EQ(sat_tune_step(&t, 145800000, 0, 0), 145800000);
    CHECK_EQ(sat_tune_step(&t, 145800005, 0, 0), 0);
    CHECK_EQ(sat_tune_step(&t, -5, 0, 0), 0);
}

/* ---- bad card files: never a crash, an overrun or a search that does not end */

static unsigned seed = 705;

static unsigned rnd(void)
{
    seed = seed * 1103515245u + 12345u;
    return seed >> 8;
}

/* what the page relies on in whatever was built */
static int sane(const struct sat_set *s)
{
    if (s->n < 0 || s->n > SAT_MAX)
        return 0;
    for (int i = 0; i < s->n; i++) {
        const struct sat_entry *e = &s->e[i];

        if (memchr(e->name, 0, SAT_NAME) == 0 || e->mode > SAT_MODE_AM)
            return 0;
        if (e->down_hz && e->mode == SAT_MODE_NONE)
            return 0;
    }
    return 1;
}

static void garbage(void)
{
    static char buf[6000], sats[3000];
    int bad = 0;

    /* random bytes, NULs and all, as either file or both */
    for (int it = 0; it < 400; it++) {
        int n = (int)(rnd() % sizeof buf), m = (int)(rnd() % sizeof sats);

        for (int i = 0; i < n; i++)
            buf[i] = (char)rnd();
        for (int i = 0; i < m; i++)
            sats[i] = (char)rnd();
        sat_list_build(&set, buf, n, sats, m);
        bad += !sane(&set);
        sat_list_build(&set, buf, n, 0, 0);
        bad += !sane(&set);
    }
    /* text-like garbage: digits, spaces, dots and line ends, so the
     * parsers get far into their fields */
    for (int it = 0; it < 400; it++) {
        static const char cs[] = "0123456789 .-+\n\r12FMUSB#";
        int n = (int)(rnd() % sizeof buf), m = (int)(rnd() % sizeof sats);

        for (int i = 0; i < n; i++)
            buf[i] = cs[rnd() % (sizeof cs - 1)];
        for (int i = 0; i < m; i++)
            sats[i] = cs[rnd() % (sizeof cs - 1)];
        sat_list_build(&set, buf, n, sats, m);
        bad += !sane(&set);
    }
    /* the good file with bytes changed, cut short, or one long line */
    for (int it = 0; it < 2000; it++) {
        int n = (int)strlen(TLE), cut = (int)(rnd() % (unsigned)(n + 1));

        memcpy(buf, TLE, (size_t)n);
        for (int k = (int)(rnd() % 4); k >= 0; k--)
            buf[rnd() % (unsigned)n] = (char)rnd();
        sat_list_build(&set, buf, cut, "25544 145.800 FM\n5 1 AM", 23);
        bad += !sane(&set);
    }
    memset(buf, 'x', sizeof buf);
    CHECK_EQ(sat_list_build(&set, buf, (int)sizeof buf, buf, (int)sizeof sats), 0);
    CHECK_EQ(set.sats_bad, 1);
    CHECK_EQ(bad, 0);
}

/* element sets whose checksums are good and whose numbers are anything
 * (an eccentricity of 0.99, half a revolution a day, retrograde, epochs
 * from 1957 to 2056, drag terms out of all reason): each is refused,
 * or gives no orbit, or its 24-hour pass search ends with a pass that is
 * a pass (AOS <= TCA <= LOS, no NaN), none, or an error */
static void odd_elements(void)
{
    struct sat_obs obs;
    int parsed = 0, orbits = 0, passes = 0, bad = 0;

    sat_obs_set(&obs, 40000000, -100000000, 100);       /* made up */
    for (int it = 0; it < 600; it++) {
        char l1[80], l2[80];
        struct sat_tle t;
        struct sat_orbit o;
        struct sat_pass ps;
        int64_t from;
        int r;

        snprintf(l1, sizeof l1, "1 %05uU 98067A   %02u%012.8f %c.%08u  00000-0 %c%05u-%u 0  999",
                 rnd() % 99999, rnd() % 100, (rnd() % 36700) / 100.0 + 0.001, rnd() % 2 ? '-' : ' ',
                 rnd() % 100000000, rnd() % 2 ? '-' : ' ', rnd() % 100000, rnd() % 10);
        snprintf(l2, sizeof l2, "2 00000 %8.4f %8.4f %07u %8.4f %8.4f %11.8f%5u", (rnd() % 18000) / 100.0,
                 (rnd() % 36000) / 100.0, rnd() % 10000000, (rnd() % 36000) / 100.0, (rnd() % 36000) / 100.0,
                 (rnd() % 2000000) / 100000.0, 1u);
        if (strlen(l1) != 68 || strlen(l2) != 68) {
            bad++;
            continue;
        }
        memcpy(l2 + 2, l1 + 2, 5);
        snprintf(l1 + 68, 2, "%d", sat_tle_checksum(l1, 68));
        snprintf(l2 + 68, 2, "%d", sat_tle_checksum(l2, 68));
        if (sat_tle_parse(l1, 69, l2, 69, 1, &t))
            continue;
        parsed++;
        if (sat_orbit_init(&o, &t, 0))
            continue;
        orbits++;
        from = sat_tle_epoch_ms(&t) + (int64_t)(rnd() % 40) * 86400000LL;
        r = sat_next_pass(&o, &obs, from, from + 86400000LL, 0.0, &ps);
        if (r == 1) {
            passes++;
            if (!(ps.aos_ms <= ps.tca_ms && ps.tca_ms <= ps.los_ms) || ps.max_el_deg != ps.max_el_deg ||
                ps.aos_az_deg != ps.aos_az_deg || ps.los_az_deg != ps.los_az_deg)
                bad++;
        } else if (r > 1) {
            bad++;
        }
    }
    printf("odd element sets: %d parsed, %d orbits, %d passes\n", parsed, orbits, passes);
    CHECK(parsed > 400);
    CHECK(orbits > 300);
    CHECK(passes > 50);
    CHECK_EQ(bad, 0);
}

int main(void)
{
    lines();
    uplinks();
    build();
    many();
    tune();
    garbage();
    odd_elements();
    return check_done("test_sat_list");
}
