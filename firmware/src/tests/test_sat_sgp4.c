/* sat_math.c, sat_sgp4.c and sat_look.c: the double maths against the
 * host's libm, element-set parsing, the SGP4 verification cases of
 * Vallado et al. 2006 (AIAA 2006-6753: tests/data/sat/SGP4-VER.TLE and
 * the states its reference code printed, tcppver.out), passes against an
 * independent computation (tests/data/sat/passes_ref.txt, made by the
 * ShackBox library's crates/sat/tests/ref_passes.py), Doppler, decay. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host.h"
#include "../apps/sat/sat_math.c"
#include "../app/civil.c"
#include "../apps/sat/sat_sgp4.c"
#include "../apps/sat/sat_look.c"

static const char ISS1[] = "1 25544U 98067A   08264.51782528 -.00002182  00000-0 -11606-4 0  2927";
static const char ISS2[] = "2 25544  51.6416 247.4627 0006703 130.5360 325.0288 15.72125391563537";

static FILE *open_data(const char *name)
{
    static const char *const dirs[] = { "../../tests/data/sat/", "tests/data/sat/", "../tests/data/sat/" };
    char path[256];

    for (unsigned i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
        FILE *f;

        snprintf(path, sizeof path, "%s%s", dirs[i], name);
        if ((f = fopen(path, "r")))
            return f;
    }
    printf("test_sat_sgp4: %s not found\n", name);
    return 0;
}

static void maths(void)
{
    double worst_s = 0, worst_a = 0, worst_r = 0, worst_c = 0;
    unsigned seed = 12345;

    for (int i = 0; i < 200000; i++) {
        double x, y, e;

        seed = seed * 1103515245u + 12345u;
        x = ((double)seed / 4294967296.0 - 0.5) * 2e4;     /* -1e4 .. 1e4 rad */
        e = fabs(sm_sin(x) - sin(x)) + fabs(sm_cos(x) - cos(x));
        worst_s = e > worst_s ? e : worst_s;
        seed = seed * 1103515245u + 12345u;
        y = ((double)seed / 4294967296.0 - 0.5) * 10.0;
        e = fabs(sm_atan2(y, x / 1000.0) - atan2(y, x / 1000.0));
        worst_a = e > worst_a ? e : worst_a;
        e = fabs(sm_sqrt(fabs(x)) - sqrt(fabs(x))) / (sqrt(fabs(x)) + 1e-300);
        worst_r = e > worst_r ? e : worst_r;
        e = fabs(sm_cbrt(x) - cbrt(x)) / (fabs(cbrt(x)) + 1e-300);
        worst_c = e > worst_c ? e : worst_c;
    }
    printf("sat_math against libm: sin+cos %.1e, atan2 %.1e, sqrt %.1e rel, cbrt %.1e rel\n", worst_s, worst_a,
           worst_r, worst_c);
    CHECK(worst_s < 1e-12);             /* x up to 1e4: the reduction's error grows with x */
    CHECK(worst_a < 5e-15);
    CHECK(worst_r < 5e-16);
    CHECK(worst_c < 5e-16);
    CHECK(sm_fmod(-7.5, 2.0) == -1.5 && sm_fmod(7.5, 2.0) == 1.5);
    CHECK(sm_floor(-0.5) == -1.0 && sm_floor(2.0) == 2.0 && sm_round(-2.5) == -3.0);
    CHECK(fabs(sm_asin(1.0) - M_PI / 2) < 1e-15 && fabs(sm_asin(0.5) - asin(0.5)) < 1e-15);
    CHECK(sm_atan2(0, 0) == 0.0 && fabs(sm_atan2(0, -1) - M_PI) < 1e-15);
}

static void tles(void)
{
    struct sat_tle t;
    char bad[80];

    CHECK_EQ(sat_tle_parse(ISS1, (int)strlen(ISS1), ISS2, (int)strlen(ISS2), 1, &t), 0);
    CHECK_EQ(t.catalog, 25544);
    CHECK_EQ(t.epoch_year, 2008);
    CHECK(fabs(t.epoch_day - 264.51782528) < 1e-12);
    CHECK(fabs(t.bstar + 0.11606e-4) < 1e-15 && fabs(t.ecc - 0.0006703) < 1e-15);
    CHECK(fabs(t.mean_motion - 15.72125391) < 1e-12);
    CHECK_EQ(t.rev, 56353);
    CHECK_EQ(sat_tle_epoch_ms(&t) / 1000, 1221913540);
    /* the checksum: a changed digit, and a minus made a plus */
    CHECK_EQ(sat_tle_checksum(ISS1, 69), 7);
    strcpy(bad, ISS2);
    bad[20] = '8';
    CHECK_EQ(sat_tle_parse(ISS1, 69, bad, 69, 1, &t), SAT_TLE_CHECKSUM);
    strcpy(bad, ISS1);
    bad[33] = '+';
    CHECK_EQ(sat_tle_parse(bad, 69, ISS2, 69, 1, &t), SAT_TLE_CHECKSUM);
    CHECK_EQ(sat_tle_parse(bad, 69, ISS2, 69, 0, &t), 0);
    CHECK_EQ(sat_tle_parse(ISS1, 60, ISS2, 69, 1, &t), SAT_TLE_FORMAT);
    CHECK_EQ(sat_tle_parse(ISS2, 69, ISS1, 69, 1, &t), SAT_TLE_FORMAT);
    /* a CR LF at the end is fine */
    snprintf(bad, sizeof bad, "%s\r\n", ISS1);
    CHECK_EQ(sat_tle_parse(bad, (int)strlen(bad), ISS2, 69, 1, &t), 0);
    /* Alpha-5: A0001 is 100001 */
    {
        char a1[80], a2[80];

        strcpy(a1, ISS1);
        strcpy(a2, ISS2);
        memcpy(a1 + 2, "A0001", 5);
        memcpy(a2 + 2, "A0001", 5);
        a1[68] = (char)('0' + sat_tle_checksum(a1, 69));
        a2[68] = (char)('0' + sat_tle_checksum(a2, 69));
        CHECK_EQ(sat_tle_parse(a1, 69, a2, 69, 1, &t), 0);
        CHECK_EQ(t.catalog, 100001);
        memcpy(a2 + 2, "A0002", 5);
        a2[68] = (char)('0' + sat_tle_checksum(a2, 69));
        CHECK_EQ(sat_tle_parse(a1, 69, a2, 69, 1, &t), SAT_TLE_MISMATCH);
    }
    /* age */
    sat_tle_parse(ISS1, 69, ISS2, 69, 1, &t);
    {
        int64_t e = sat_tle_epoch_ms(&t), day = 86400000;

        CHECK_EQ(sat_tle_age(&t, e), SAT_AGE_FRESH);
        CHECK_EQ(sat_tle_age(&t, e + 8 * day), SAT_AGE_OLD);
        CHECK_EQ(sat_tle_age(&t, e + 31 * day), SAT_AGE_STALE);
        CHECK_EQ(sat_tle_age(&t, e - 2 * day), SAT_AGE_FUTURE);
    }
}

/* the verification cases: as the library's tests/verify.rs */
#define MAXROWS 128
static double rows[MAXROWS][7];

static void verification(int afspc, double *worst_r, double *worst_v, int *points, int print)
{
    FILE *ft = open_data("SGP4-VER.TLE"), *fo = open_data("tcppver.out");
    char l1[256], l2[256], line[512];
    long pos_next = -1;
    double prev_last[7] = { 0 };

    *worst_r = *worst_v = 0;
    *points = 0;
    CHECK(ft && fo);
    if (!ft || !fo)
        return;
    for (;;) {
        struct sat_tle t;
        struct sat_orbit o;
        int n = 0, init, stale, cat;
        double start, stop, step, wr = 0, wv = 0;

        do {
            if (!fgets(l1, sizeof l1, ft))
                goto done;
        } while (l1[0] != '1');
        if (!fgets(l2, sizeof l2, ft))
            break;
        CHECK(sscanf(l2 + 69, "%lf %lf %lf", &start, &stop, &step) == 3);
        CHECK_EQ(sat_tle_parse(l1, (int)strlen(l1), l2, (int)strlen(l2), 0, &t), 0);
        /* its block in the out file */
        if (pos_next >= 0)
            fseek(fo, pos_next, SEEK_SET);
        if (!fgets(line, sizeof line, fo) || !strstr(line, "xx"))
            break;
        cat = atoi(line);
        CHECK_EQ((uint32_t)cat, t.catalog);
        for (;;) {
            long here = ftell(fo);

            if (!fgets(line, sizeof line, fo) || strstr(line, "xx")) {
                pos_next = here;
                break;
            }
            if (n < MAXROWS && sscanf(line, "%lf %lf %lf %lf %lf %lf %lf", &rows[n][0], &rows[n][1], &rows[n][2],
                                      &rows[n][3], &rows[n][4], &rows[n][5], &rows[n][6]) == 7)
                n++;
        }
        /* a refused case repeats the previous case's last state */
        stale = n == 1 && !memcmp(&rows[0][1], &prev_last[1], 6 * sizeof(double));
        if (n)
            memcpy(prev_last, rows[n - 1], sizeof prev_last);
        if (stale)
            n = 0;
        init = sat_orbit_init(&o, &t, afspc);
        if (init)
            CHECK(n == 0);
        for (int i = 0; i < n && !init; i++) {
            double r[3], v[3], dr, dv;
            int e = sat_orbit_prop(&o, rows[i][0], r, v);

            CHECK_EQ(e, 0);
            dr = sqrt((r[0] - rows[i][1]) * (r[0] - rows[i][1]) + (r[1] - rows[i][2]) * (r[1] - rows[i][2]) +
                      (r[2] - rows[i][3]) * (r[2] - rows[i][3]));
            dv = sqrt((v[0] - rows[i][4]) * (v[0] - rows[i][4]) + (v[1] - rows[i][5]) * (v[1] - rows[i][5]) +
                      (v[2] - rows[i][6]) * (v[2] - rows[i][6]));
            wr = dr > wr ? dr : wr;
            wv = dv > wv ? dv : wv;
            (*points)++;
        }
        /* the reference stopped early: we must fail at a later step too */
        if (!init && n && step > 0 && rows[n - 1][0] + step <= stop + 1e-9 && fabs(rows[n - 1][0] - stop) > 1e-6) {
            double r[3], v[3];
            int failed = 0;

            for (double tt = rows[n - 1][0] + step; tt <= stop + 1e-9 && !failed; tt += step)
                failed = sat_orbit_prop(&o, tt, r, v);
            CHECK(failed);
            if (print)
                printf("  %6d stops: error %d\n", cat, failed);
        }
        if (print)
            printf("  %6d %s %3d points  max |dr| %.2e km  max |dv| %.2e km/s%s\n", cat,
                   init ? "----" : o.deep ? "SDP4" : "SGP4", n, wr, wv, init ? "  refused at epoch" : "");
        *worst_r = wr > *worst_r ? wr : *worst_r;
        *worst_v = wv > *worst_v ? wv : *worst_v;
    }
done:
    fclose(ft);
    fclose(fo);
}

static void passes(void)
{
    FILE *f = open_data("passes_ref.txt");
    static const struct { const char *name; int32_t lat, lon, h; } places[] = {
        { "hartford", 41714000, -72727000, 50 }, { "sydney", -33870000, 151210000, 30 },
        { "tromso", 69650000, 18960000, 10 },
    };
    struct sat_tle t;
    struct sat_orbit o;
    char line[256];
    int64_t worst_edge = 0, worst_tca = 0;
    double worst_el = 0;
    int compared = 0;

    CHECK(f != 0);
    if (!f)
        return;
    sat_tle_parse(ISS1, 69, ISS2, 69, 1, &t);
    CHECK_EQ(sat_orbit_init(&o, &t, 0), 0);
    for (unsigned p = 0; p < 3; p++) {
        struct sat_obs obs;
        int64_t from = 1221912000000LL, end = from + 36LL * 3600000;   /* 2008-09-20 12:00 UTC, 36 h */
        struct sat_pass ps;

        sat_obs_set(&obs, places[p].lat, places[p].lon, places[p].h);
        rewind(f);
        while (fgets(line, sizeof line, f)) {
            char name[32];
            long long aos, tca, los;
            double el, aaz, laz;

            if (line[0] == '#' || sscanf(line, "%31s %lld %lld %lld %lf %lf %lf", name, &aos, &tca, &los, &el, &aaz,
                                         &laz) != 7 || strcmp(name, places[p].name))
                continue;
            CHECK_EQ(sat_next_pass(&o, &obs, from, end, 0.0, &ps), 1);
            CHECK(!ps.in_progress && !ps.open_end);
            worst_edge = llabs(ps.aos_ms - aos) > worst_edge ? llabs(ps.aos_ms - aos) : worst_edge;
            worst_edge = llabs(ps.los_ms - los) > worst_edge ? llabs(ps.los_ms - los) : worst_edge;
            worst_tca = llabs(ps.tca_ms - tca) > worst_tca ? llabs(ps.tca_ms - tca) : worst_tca;
            worst_el = fabs(ps.max_el_deg - el) > worst_el ? fabs(ps.max_el_deg - el) : worst_el;
            compared++;
            from = ps.los_ms + 1000;
        }
        /* nothing more in the window than the reference has */
        CHECK(sat_next_pass(&o, &obs, from, end, 0.0, &ps) == 0 || ps.open_end);
    }
    fclose(f);
    printf("passes against the reference: %d compared, AOS/LOS within %lld ms, TCA %lld ms, max el %.4f deg\n",
           compared, (long long)worst_edge, (long long)worst_tca, worst_el);
    CHECK(compared >= 20);
    CHECK(worst_edge <= 300);
    CHECK(worst_tca <= 1000);
    CHECK(worst_el <= 0.005);
}

static void doppler_and_decay(void)
{
    struct sat_tle t;
    struct sat_orbit o;
    struct sat_obs obs;
    struct sat_pass ps;
    struct sat_view w;
    int64_t from = 1221912000000LL;

    CHECK_EQ(sat_doppler_hz(145800000, -7.0), 145803404);   /* coming closer: higher */
    CHECK_EQ(sat_doppler_hz(145800000, 7.0), 145796596);
    CHECK_EQ(sat_doppler_hz(436795000, 0.0), 436795000);
    sat_tle_parse(ISS1, 69, ISS2, 69, 1, &t);
    sat_orbit_init(&o, &t, 0);
    sat_obs_set(&obs, 41714000, -72727000, 50);
    do {
        CHECK_EQ(sat_next_pass(&o, &obs, from, from + 86400000, 0.0, &ps), 1);
        from = ps.los_ms + 1000;
    } while (ps.max_el_deg < 30.0);
    sat_view_at(&o, &obs, ps.aos_ms, &w);
    CHECK(sat_doppler_hz(145800000, w.rate_km_s) - 145800000 > 2500);
    sat_view_at(&o, &obs, ps.tca_ms, &w);
    CHECK(llabs(sat_doppler_hz(145800000, w.rate_km_s) - 145800000) < 200);
    sat_view_at(&o, &obs, ps.los_ms, &w);
    CHECK(sat_doppler_hz(145800000, w.rate_km_s) - 145800000 < -2500);

    /* a satellite that decays: the verification set's 28872 (error 6) */
    {
        FILE *f = open_data("SGP4-VER.TLE");
        char d1[256] = "", d2[256] = "";
        double r[3], v[3];
        int e = 0;

        while (f && fgets(d1, sizeof d1, f))
            if (!strncmp(d1, "1 28872", 7) && fgets(d2, sizeof d2, f))
                break;
        if (f)
            fclose(f);
        CHECK_EQ(sat_tle_parse(d1, (int)strlen(d1), d2, (int)strlen(d2), 0, &t), 0);
        CHECK_EQ(sat_orbit_init(&o, &t, 0), 0);
        for (double m = 0; m < 120 && !e; m += 1)
            e = sat_orbit_prop(&o, m, r, v);
        CHECK_EQ(e, SAT_E_DECAYED);
        /* after it has come down, the pass search says so rather than looping */
        CHECK(sat_next_pass(&o, &obs, sat_tle_epoch_ms(&t) + 3600000, sat_tle_epoch_ms(&t) + 86400000, 0.0, &ps) ==
              -SAT_E_DECAYED);
    }
}

int main(void)
{
    double wr, wv;
    int n;

    maths();
    tles();
    printf("SGP4 verification (Vallado et al. 2006), improved mode:\n");
    verification(0, &wr, &wv, &n, 1);
    printf("all: %d states, worst position error %.3e km, worst velocity error %.3e km/s\n", n, wr, wv);
    CHECK(n > 600);
    CHECK(wr < 1e-3);
    CHECK(wv < 1e-6);
    verification(1, &wr, &wv, &n, 0);
    printf("afspc mode against the same file: worst %.3e km\n", wr);
    CHECK(wr < 1.0);
    passes();
    doppler_and_decay();
    return check_done("test_sat_sgp4");
}
