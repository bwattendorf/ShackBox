/* fox_log.c, fox hunting's sums: a reading a second and the track's wrap,
 * the local map, the best guess on made-up hunts (a transmitter at a
 * known place, its strength falling as the inverse square of the distance
 * plus noise), bearings crossing (parallel, behind and too far: none),
 * readings without a GPS position, the colours, the scope's level, and the
 * card's lines written and read back. */
#include <math.h>
#include <stdio.h>
#include "host.h"
#include "../app/maiden.c"
#include "../apps/fox/fox_log.c"

static struct fox_log lg;

static uint32_t seed = 12345;

/* -@a .. +@a, the same every run */
static int noise(int a)
{
    seed = seed * 1103515245u + 12345u;
    return (int)(seed >> 16) % (2 * a + 1) - a;
}

static int near(int64_t got, int64_t want, int64_t tol)
{
    return got >= want - tol && got <= want + tol;
}

static void test_rate(void)
{
    int n = 0;

    fox_log_init(&lg);
    CHECK_EQ(fox_log_due(&lg, 1000), 0);            /* not running */
    fox_log_run(&lg, 1, 1000);
    CHECK_EQ(fox_log_due(&lg, 1000), 1);            /* the first at once */
    CHECK_EQ(fox_log_due(&lg, 1500), 0);
    CHECK_EQ(fox_log_due(&lg, 1999), 0);
    CHECK_EQ(fox_log_due(&lg, 2000), 1);
    CHECK_EQ(fox_log_due(&lg, 2000), 0);            /* once each */
    /* the GUI's loop at an uneven 7 ms for a minute: 60 readings, not 59 or 61 */
    fox_log_init(&lg);
    fox_log_run(&lg, 1, 5000);
    for (uint32_t t = 5000; t < 65000; t += 7)
        n += fox_log_due(&lg, t);
    CHECK_EQ(n, 60);
    /* a long stall (the card, a popup): one reading, then a second on; not made up */
    fox_log_init(&lg);
    fox_log_run(&lg, 1, 0);
    CHECK_EQ(fox_log_due(&lg, 0), 1);
    CHECK_EQ(fox_log_due(&lg, 9300), 1);
    CHECK_EQ(fox_log_due(&lg, 9400), 0);
    CHECK_EQ(fox_log_due(&lg, 10299), 0);
    CHECK_EQ(fox_log_due(&lg, 10300), 1);
    /* PAUSE: none; RUN again: at once */
    fox_log_run(&lg, 0, 11000);
    CHECK_EQ(fox_log_due(&lg, 12000), 0);
    fox_log_run(&lg, 1, 20000);
    CHECK_EQ(fox_log_due(&lg, 20000), 1);
    /* the clock wrapping (49 days of ms) */
    fox_log_init(&lg);
    fox_log_run(&lg, 1, 0xFFFFFF00u);
    CHECK_EQ(fox_log_due(&lg, 0xFFFFFF00u), 1);
    CHECK_EQ(fox_log_due(&lg, 0x000002E7u), 0);     /* 999 ms later */
    CHECK_EQ(fox_log_due(&lg, 0x000002E8u), 1);     /* 1000 ms */
}

static void test_wrap(void)
{
    struct fox_pt p = { 0 };

    fox_log_init(&lg);
    CHECK_EQ(fox_log_kept(&lg), 0);
    CHECK(fox_log_get(&lg, 0) == 0);
    p.fix = 1;
    for (uint32_t i = 0; i < FOX_PTS + 100; i++) {
        p.lat = (int32_t)i;
        p.db = (int8_t)(i % 100 - 50);
        CHECK_EQ(fox_log_add(&lg, &p, 1000 + i * 1000)->lat, (int32_t)i);
    }
    CHECK_EQ(lg.n, FOX_PTS + 100);
    CHECK_EQ(fox_log_kept(&lg), FOX_PTS);
    CHECK_EQ(fox_log_get(&lg, 0)->lat, 100);        /* the oldest kept */
    CHECK_EQ(fox_log_get(&lg, FOX_PTS - 1)->lat, FOX_PTS + 99);
    CHECK(fox_log_get(&lg, FOX_PTS) == 0);
    CHECK_EQ(fox_log_get(&lg, 0)->t_ms, 100000u);   /* from the first reading's time */
    {
        int lo, hi;

        CHECK_EQ(fox_log_range(&lg, &lo, &hi), 1);
        CHECK_EQ(lo, -50);
        CHECK_EQ(hi, 49);
    }
    /* the bearings: the oldest makes room */
    for (int i = 0; i < FOX_MARKS + 3; i++)
        fox_log_mark(&lg, 0, 0, i * 10 - 20, 0, 0, 0);
    CHECK_EQ(fox_log_marks(&lg), FOX_MARKS);
    CHECK_EQ(fox_log_get_mark(&lg, 0)->deg, 10);
    CHECK_EQ(fox_log_get_mark(&lg, FOX_MARKS - 1)->deg, (FOX_MARKS + 2) * 10 - 20);
    CHECK(fox_log_get_mark(&lg, FOX_MARKS) == 0);
    CHECK_EQ(fox_log_mark(&lg, 0, 0, -20, 0, 0, 0)->deg, 340);
    CHECK_EQ(fox_log_mark(&lg, 0, 0, 725, 0, 0, 0)->deg, 5);
}

static void test_view(void)
{
    struct fox_view v;
    int32_t e, n, lat, lon;

    fox_view_init(&v, 41714000, -72727000);
    fox_view_xy(&v, 41714000 + 8993, -72727000, &e, &n);     /* 1 km north */
    CHECK(near(n, 1000, 1) && e == 0);
    fox_view_xy(&v, 41714000, -72727000 + 12000, &e, &n);    /* 0.012 deg east at 41.7 N */
    CHECK(near(e, (int64_t)(0.012 * 111195.0 * cos(41.714 * M_PI / 180)), 1) && n == 0);
    fox_view_pos(&v, -2500, 1300, &lat, &lon);
    fox_view_xy(&v, lat, lon, &e, &n);
    CHECK(near(e, -2500, 1) && near(n, 1300, 1));
    /* at 60 N a degree of longitude is half */
    fox_view_init(&v, 60000000, 10000000);
    CHECK(near(v.k_lon, 111195 * 1000 / 2, 50));
    /* across the date line: the short way */
    fox_view_init(&v, 0, 179999000);
    fox_view_xy(&v, 0, -179999000, &e, &n);
    CHECK(near(e, 222, 1));
    fox_view_pos(&v, 222, 0, &lat, &lon);
    CHECK(near(lon, -179999000, 10));
    /* distances and bearings */
    CHECK_EQ(fox_bearing(0, 1000), 0);
    CHECK_EQ(fox_bearing(1000, 0), 90);
    CHECK_EQ(fox_bearing(0, -1000), 180);
    CHECK_EQ(fox_bearing(-1000, 0), 270);
    CHECK_EQ(fox_bearing(1000, 1000), 45);
    CHECK_EQ(fox_bearing(-1000, 1000), 315);
    CHECK_EQ(fox_bearing(1000, -1732), 150);
    CHECK_EQ(fox_bearing(-1, 100000), 0);           /* 359.9994: rounds to north, not 360 */
    CHECK(near(fox_dist(3000, -4000), 5000, 1));
    CHECK(near(fox_dist(-1000, 1000), 1414, 1));
    CHECK_EQ(fox_dist(0, 0), 0);
    for (int d = 0; d < 360; d += 15) {
        int32_t a, b;

        fox_dir(d, &a, &b);
        CHECK_EQ(fox_bearing(a, b), d);             /* a direction and back */
        CHECK(near((int64_t)a * a + (int64_t)b * b, 1LL << 30, 1 << 18));
    }
}

/* a made-up transmitter at (@se, @sn) m from @lat0, @lon0: the S-meter's
 * dB at (@e, @n), 1 W-ish into a whip: S9+40 at 10 m, the inverse square
 * (20 dB a decade), +-@noise dB, cut to the meter's -54..+60 */
static int field(int32_t e, int32_t n, int32_t se, int32_t sn, int nz)
{
    double d = hypot((double)e - se, (double)n - sn);
    int db = (int)lround(40.0 - 20.0 * log10((d < 10 ? 10 : d) / 10.0)) + noise(nz);

    return db < -54 ? -54 : db > 60 ? 60 : db;
}

static void walk_to(struct fox_view *v, int32_t e, int32_t n, int32_t se, int32_t sn, int nz)
{
    struct fox_pt p = { 0 };

    p.fix = 1;
    fox_view_pos(v, e, n, &p.lat, &p.lon);
    p.db = (int8_t)field(e, n, se, sn, nz);
    p.scope = FOX_NO_LEVEL;
    fox_log_add(&lg, &p, lg.n * 1000);
}

/* the guess's distance from the transmitter, m */
static uint32_t miss(struct fox_view *v, const struct fox_guess *g, int32_t se, int32_t sn)
{
    int32_t e, n;

    fox_view_xy(v, g->lat, g->lon, &e, &n);
    return fox_dist(e - se, n - sn);
}

static void test_guess(void)
{
    struct fox_view v;
    struct fox_guess g;
    uint32_t worst = 0;

    fox_view_init(&v, 41714000, -72727000);
    /* fewer than FOX_TOP_MIN with a position: no guess */
    fox_log_init(&lg);
    fox_guess(&lg, &g);
    CHECK_EQ(g.ok, 0);
    walk_to(&v, 0, 0, 300, 400, 0);
    walk_to(&v, 10, 0, 300, 400, 0);
    fox_guess(&lg, &g);
    CHECK_EQ(g.ok, 0);
    CHECK_EQ(g.used, 2);
    /* readings with no position count for nothing */
    {
        struct fox_pt p = { 0 };

        p.db = 60;
        for (int i = 0; i < 20; i++)
            fox_log_add(&lg, &p, 0);
        CHECK_EQ(lg.no_fix, 20);
        fox_guess(&lg, &g);
        CHECK_EQ(g.ok, 0);
        CHECK(g.best_db < 60);
    }
    /* a search grid (lines 100 m apart, a reading every 10 m) over 1.2 km
     * square, the transmitter somewhere inside: the guess within 60 m, for
     * ten places and noise of +-3 dB (the S-meter's steps, the body, the
     * ground) */
    for (int k = 0; k < 10; k++) {
        int32_t se = noise(400), sn = noise(400);

        fox_log_init(&lg);
        for (int line = 0; line <= 12; line++)
            for (int s = 0; s <= 120; s++) {
                int32_t n = -600 + line * 100, e = line & 1 ? 600 - s * 10 : -600 + s * 10;

                walk_to(&v, e, n, se, sn, 3);
            }
        CHECK(lg.n > FOX_PTS);                      /* the map's track wrapped: the guess has the run's best */
        fox_guess(&lg, &g);
        CHECK_EQ(g.ok, 1);
        CHECK_EQ(g.used, FOX_TOP);
        if (miss(&v, &g, se, sn) > worst)
            worst = miss(&v, &g, se, sn);
        CHECK(g.spread_m < 150);
    }
    CHECK(worst <= 60);
    printf("test_fox_log: grid search, worst guess %u m from the transmitter\n", (unsigned)worst);
    /* the limit, honestly: a road that passes 200 m from it and never goes
     * round: the guess is on the road, about 200 m off, not at the
     * transmitter (the method cannot see past where it has been) */
    fox_log_init(&lg);
    for (int s = 0; s <= 300; s++)
        walk_to(&v, -1500 + s * 10, 0, 0, 200, 2);
    fox_guess(&lg, &g);
    CHECK_EQ(g.ok, 1);
    {
        int32_t e, n;

        fox_view_xy(&v, g.lat, g.lon, &e, &n);
        CHECK(near(n, 0, 2));                       /* on the road */
        CHECK(near(e, 0, 60));                      /* abeam of it */
        CHECK(near(miss(&v, &g, 0, 200), 200, 70));
    }
    /* the strongest reading and where */
    CHECK(g.best_db >= 11 && g.best_db <= 17);         /* 14 dB at 200 m, +-2 */
}

static void test_cross(void)
{
    int32_t e, n;
    struct fox_view v;
    struct fox_cross c;

    /* from the origin north-east, from 2 km east north-west: they meet at (1000, 1000) */
    CHECK_EQ(fox_rays_cross(0, 0, 45, 2000, 0, 315, &e, &n), 1);
    CHECK(near(e, 1000, 3) && near(n, 1000, 3));
    /* the same, the other way round */
    CHECK_EQ(fox_rays_cross(2000, 0, 315, 0, 0, 45, &e, &n), 1);
    CHECK(near(e, 1000, 3) && near(n, 1000, 3));
    /* north and east from two places: (0, 500) */
    CHECK_EQ(fox_rays_cross(-700, 500, 90, 0, -300, 0, &e, &n), 1);
    CHECK(near(e, 0, 2) && near(n, 500, 2));
    /* parallel, and within 2 degrees of it: none */
    CHECK_EQ(fox_rays_cross(0, 0, 30, 1000, 0, 30, &e, &n), 0);
    CHECK_EQ(fox_rays_cross(0, 0, 30, 1000, 0, 31, &e, &n), 0);
    CHECK_EQ(fox_rays_cross(0, 0, 0, 0, 1000, 180, &e, &n), 0);   /* head on, one line */
    CHECK_EQ(fox_rays_cross(0, 0, 0, 1000, 0, 180, &e, &n), 0);   /* opposite ways */
    /* the lines cross, but behind one of them: none */
    CHECK_EQ(fox_rays_cross(0, 0, 225, 2000, 0, 315, &e, &n), 0);
    CHECK_EQ(fox_rays_cross(0, 0, 45, 2000, 0, 135, &e, &n), 0);
    /* farther than FOX_CROSS_MAX: none */
    CHECK_EQ(fox_rays_cross(0, 0, 0, 3000, 0, 357, &e, &n), 0);   /* 3 degrees, 3 km apart: 57 km */
    CHECK_EQ(fox_rays_cross(0, 0, 0, 1000, 0, 357, &e, &n), 1);   /* 1 km apart: 19 km */
    CHECK(near(n, 19081, 200));

    /* the marks: three bearings at a transmitter 1.5 km north-east, each 2 degrees out */
    fox_view_init(&v, 41714000, -72727000);
    fox_log_init(&lg);
    fox_cross(&lg, &c);
    CHECK_EQ(c.pairs, 0);
    {
        static const int32_t at[3][2] = { { 0, 0 }, { 1500, -500 }, { -200, 1800 } };
        int32_t se = 1100, sn = 1000;

        for (int i = 0; i < 3; i++) {
            int32_t lat, lon;
            int d = fox_bearing(se - at[i][0], sn - at[i][1]) + (i == 1 ? -2 : 2);

            fox_view_pos(&v, at[i][0], at[i][1], &lat, &lon);
            fox_log_mark(&lg, lat, lon, d, 0, 0, 0);
            fox_cross(&lg, &c);
            CHECK_EQ(c.pairs, i == 0 ? 0 : i == 1 ? 1 : 3);
        }
        fox_view_xy(&v, c.lat, c.lon, &e, &n);
        CHECK(fox_dist(e - se, n - sn) < 100);     /* 2 degrees at 1.5 km: 79 m */
    }
    /* two parallel marks: no crossing to show */
    fox_log_init(&lg);
    fox_log_mark(&lg, 41714000, -72727000, 90, 0, 0, 0);
    fox_log_mark(&lg, 41715000, -72727000, 90, 0, 0, 0);
    fox_cross(&lg, &c);
    CHECK_EQ(c.pairs, 0);
}

static void test_colour_scope(void)
{
    uint8_t line[475];

    CHECK_EQ(fox_colour(-54, -54, 40), 0);
    CHECK_EQ(fox_colour(40, -54, 40), FOX_COLOURS - 1);
    CHECK_EQ(fox_colour(100, -54, 40), FOX_COLOURS - 1);
    CHECK_EQ(fox_colour(-60, -54, 40), 0);
    CHECK_EQ(fox_colour(5, 5, 5), FOX_COLOURS - 1); /* one level: the top colour */
    for (int d = -54, last = 0; d <= 40; d++) {     /* stronger: never a weaker colour */
        CHECK(fox_colour(d, -54, 40) >= last);
        last = fox_colour(d, -54, 40);
    }
    memset(line, 20, sizeof line);
    line[237] = 255;                                /* the middle: 60 dB */
    line[240] = 128;
    /* a 100 kHz window from 145.45 MHz, tuned to its middle */
    CHECK_EQ(fox_scope_level(line, 475, 145450000, 100000, 145500000), 60);
    CHECK_EQ(fox_scope_level(line, 475, 145450000, 100000, 145500000 + 211 * 3), 30);  /* bin 240 */
    CHECK_EQ(fox_scope_level(line, 475, 145450000, 100000, 145460000), 20 * 60 / 255);
    CHECK_EQ(fox_scope_level(line, 475, 145450000, 100000, 145449999), FOX_NO_LEVEL);
    CHECK_EQ(fox_scope_level(line, 475, 145450000, 100000, 145550000), FOX_NO_LEVEL);
    CHECK_EQ(fox_scope_level(line, 475, 145450000, 0, 145500000), FOX_NO_LEVEL);
    CHECK_EQ(fox_scope_level(0, 475, 145450000, 100000, 145500000), FOX_NO_LEVEL);
    CHECK(fox_scope_level(line, 475, 145450000, 100000, 145450000) >= 0);   /* the edge bins */
    CHECK(fox_scope_level(line, 475, 145450000, 100000, 145549999) >= 0);
}

static void test_csv(void)
{
    char t[FOX_LINE];
    struct fox_pt p = { 0 }, q;
    struct fox_mark m = { 0 }, r;
    int n;

    p.date = (uint16_t)((2026 - 1980) << 9 | 12 << 5 | 16);
    p.sod = 14 * 3600 + 46 * 60 + 55;
    p.t_ms = 12345;
    p.fix = 1;
    p.lat = 41714000;
    p.lon = -72727005;
    p.db = -12;
    p.scope = 34;
    p.rf = 255;
    n = fox_csv_pt(t, &p);
    CHECK_STR(t, "S,2026-12-16T14:46:55Z,12.3,41.714000,-72.727005,-12,34,0,255,\r\n");
    CHECK_EQ(n, (int)strlen(t));
    CHECK_EQ(fox_csv_parse(t, &q, &r), 'S');
    p.t_ms = 12300;                                 /* kept to a tenth */
    CHECK(!memcmp(&p, &q, sizeof p));
    /* no position, no UTC, no scope level, ATT on */
    p.fix = 0;
    p.lat = p.lon = 0;
    p.date = 0;
    p.sod = 0;
    p.scope = FOX_NO_LEVEL;
    p.att = 1;
    p.rf = 96;
    p.db = -54;
    fox_csv_pt(t, &p);
    CHECK_STR(t, "S,,12.3,,,-54,,1,96,\r\n");
    CHECK_EQ(fox_csv_parse(t, &q, &r), 'S');
    CHECK(!memcmp(&p, &q, sizeof p));
    /* south and west, under a degree */
    p.fix = 1;
    p.lat = -500;
    p.lon = -999999;
    fox_csv_pt(t, &p);
    CHECK_STR(t, "S,,12.3,-0.000500,-0.999999,-54,,1,96,\r\n");
    CHECK_EQ(fox_csv_parse(t, &q, &r), 'S');
    CHECK(!memcmp(&p, &q, sizeof p));
    /* a bearing */
    m.date = (uint16_t)((2026 - 1980) << 9 | 1 << 5 | 2);
    m.sod = 3 * 3600 + 4 * 60 + 5;
    m.t_ms = 27000;
    m.lat = 41714100;
    m.lon = 2000;
    m.deg = 135;
    fox_csv_mark(t, &m);
    CHECK_STR(t, "B,2026-01-02T03:04:05Z,27.0,41.714100,0.002000,,,,,135\r\n");
    CHECK_EQ(fox_csv_parse(t, &q, &r), 'B');
    CHECK(!memcmp(&m, &r, sizeof m));
    /* not ours */
    CHECK_EQ(fox_csv_parse(FOX_CSV_HEAD, &q, &r), 0);
    CHECK_EQ(fox_csv_parse("", &q, &r), 0);
    CHECK_EQ(fox_csv_parse("S,,12.3,,,-54,,1,96", &q, &r), 0);             /* a field short */
    CHECK_EQ(fox_csv_parse("S,,12.3,,,-54,,1,96,,", &q, &r), 0);           /* one too many */
    CHECK_EQ(fox_csv_parse("S,,12.3,41.0,,-54,,1,96,", &q, &r), 0);        /* lat without lon */
    CHECK_EQ(fox_csv_parse("S,,12.3,,,-55,,1,96,", &q, &r), 0);            /* under S0 */
    CHECK_EQ(fox_csv_parse("S,,12.3,91.0,0.0,0,,1,96,", &q, &r), 0);       /* no such latitude */
    CHECK_EQ(fox_csv_parse("S,2026-13-16T14:46:55Z,1.0,,,0,,0,1,", &q, &r), 0);
    CHECK_EQ(fox_csv_parse("B,,1.0,,,,,,,135", &q, &r), 0);                /* a bearing from nowhere */
    CHECK_EQ(fox_csv_parse("B,,1.0,1.0,1.0,,,,,360", &q, &r), 0);
    CHECK_EQ(fox_csv_parse("X,,1.0,,,0,,0,1,", &q, &r), 0);
    CHECK_EQ(fox_csv_parse("S,,1.0,,,4x,,0,1,", &q, &r), 0);
    CHECK_EQ(fox_csv_parse("S,,99999999999.0,,,4,,0,1,", &q, &r), 0);
}

/* fox_dist and fox_bearing with every sign of east and north: the distance
 * is the same whichever quadrant, the bearing is right, and no undefined
 * left shift of a negative value (the SAN=1 build catches it, which the
 * TEST_SRC_fox_log sanitizers now turn on for this test). */
static void test_signs(void)
{
    static const int v[] = { -1000, -3, 0, 7, 1000 };
    uint32_t d0 = fox_dist(3000, 4000);         /* 3-4-5: 5000 m */

    CHECK(near(d0, 5000, 2));
    CHECK_EQ(fox_dist(0, 0), 0);
    CHECK_EQ(fox_bearing(0, 0), 0);
    for (unsigned i = 0; i < sizeof v / sizeof v[0]; i++)
        for (unsigned j = 0; j < sizeof v / sizeof v[0]; j++) {
            int e = v[i], n = v[j];

            /* distance does not depend on the quadrant */
            CHECK_EQ(fox_dist(e, n), fox_dist(-e, n));
            CHECK_EQ(fox_dist(e, n), fox_dist(e, -n));
            /* the bearing stays in 0..359 */
            CHECK(fox_bearing(e, n) >= 0 && fox_bearing(e, n) < 360);
        }
    CHECK_EQ(fox_bearing(0, 100), 0);           /* due north */
    CHECK(near(fox_bearing(100, 0), 90, 1));    /* due east */
    CHECK(near(fox_bearing(0, -100), 180, 1));  /* due south */
    CHECK(near(fox_bearing(-100, 0), 270, 1));  /* due west */
}

int main(void)
{
    test_rate();
    test_wrap();
    test_view();
    test_guess();
    test_cross();
    test_colour_scope();
    test_csv();
    test_signs();
    return check_done("test_fox_log");
}
