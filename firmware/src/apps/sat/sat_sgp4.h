/* Satellite orbits (sat_sgp4.c): two-line element sets and the SGP4/SDP4
 * propagator. A C port of the ShackBox library's crates/sat (sgp4.rs,
 * deep.rs, tle.rs, time.rs), itself written from the published equations:
 * Hoots and Roehrich, "Models for Propagation of NORAD Element Sets",
 * Spacetrack Report No. 3 (1980), with the changes of Vallado, Crawford,
 * Hujsak and Kelso, "Revisiting Spacetrack Report #3", AIAA 2006-6753
 * (one model with the deep-space terms for periods of 225 min and more,
 * the Lyddane choice, the integrator restarted from the epoch, the
 * improved sidereal time, WGS-72). Checked against that paper's
 * verification cases in tests/test_sat_sgp4.c.
 *
 * Doubles, sat_math.c's functions, no libm. Built hard-float (VFP) for the
 * sat task (sat_trk.c), which says portTASK_USES_FLOATING_POINT; no double
 * crosses into softfp code by value except between these files. */
#ifndef SAT_SGP4_H
#define SAT_SGP4_H

#include <stdint.h>

/* --- dates --- */
/* days from 1970-01-01 to a Gregorian date */
int64_t sat_days_from_civil(int y, int m, int d);
/* the Greenwich mean sidereal time (IAU 1982), radians 0..2 pi, at a
 * Julian date (UT1 = UTC here) or at Unix milliseconds */
double sat_gmst_jd(double jd);
double sat_gmst_ms(int64_t unix_ms);

/* --- element sets --- */
struct sat_tle {
    uint32_t catalog;                   /* NORAD number, Alpha-5 decoded */
    int epoch_year;                     /* 57..99: 1957..1999, 00..56: 2000.. */
    double epoch_day;                   /* day of the year, 1.0 = 1 January 00:00 UTC */
    double ndot, nddot, bstar;
    double incl_deg, raan_deg, ecc, argp_deg, ma_deg;
    double mean_motion;                 /* rev/day */
    uint32_t rev;
};

#define SAT_TLE_FORMAT   -2             /* not a TLE line (shorter than 69, no "1 " / "2 ") */
#define SAT_TLE_CHECKSUM -3
#define SAT_TLE_FIELD    -4
#define SAT_TLE_MISMATCH -5             /* the lines are of two satellites */
#define SAT_TLE_ELEMENTS -6             /* eccentricity, mean motion or inclination impossible */

/* the checksum digit of a line's first 68 columns */
int sat_tle_checksum(const char *line, int n);
/* lines of @n1 and @n2 characters (a CR or LF at the end is fine; past
 * column 69 ignored): 0 or SAT_TLE_*. @check_sum 0 only for test files. */
int sat_tle_parse(const char *l1, int n1, const char *l2, int n2, int check_sum, struct sat_tle *out);
int64_t sat_tle_epoch_ms(const struct sat_tle *t);
double sat_tle_minutes(const struct sat_tle *t, int64_t unix_ms);  /* from the epoch */
double sat_tle_period_min(const struct sat_tle *t);
/* how old at @now_ms: fresh to 7 days, old to 30, stale after; future: the
 * epoch more than a day ahead (a wrong clock or file) */
enum { SAT_AGE_FRESH, SAT_AGE_OLD, SAT_AGE_STALE, SAT_AGE_FUTURE };
int sat_tle_age(const struct sat_tle *t, int64_t now_ms);

/* --- the model --- */
/* errors (Vallado et al.'s codes): no position */
#define SAT_E_ECC     1                 /* mean eccentricity out of range */
#define SAT_E_MOTION  2                 /* mean motion <= 0 */
#define SAT_E_PECC    3                 /* perturbed eccentricity out of range */
#define SAT_E_SEMILAT 4                 /* semi-latus rectum < 0 */
#define SAT_E_DECAYED 6                 /* inside the Earth */

struct sat_deep_body {
    double e2, e3, i2, i3, l2, l3, l4, gh2, gh3, gh4, h2, h3;
};

struct sat_orbit {
    struct sat_tle tle;
    double ecco, inclo, nodeo, argpo, mo, no, bstar;
    int isimp, deep, irez, afspc;
    double aycof, con41, cc1, cc4, cc5, d2, d3, d4, delmo, eta, argpdot, omgcof, sinmao;
    double t2cof, t3cof, t4cof, t5cof, x1mth2, x7thm1, mdot, nodedot, xlcof, xmcof, nodecf;
    /* deep space */
    struct sat_deep_body sun, moon;
    double zmos, zmol, gsto, dedt, didt, dmdt, dnodt, domdt;
    double d2201, d2211, d3210, d3222, d4410, d4422, d5220, d5232, d5421, d5433;
    double del1, del2, del3, xfact, xlamo;
};

/* the model for @t: 0, or an SAT_E_* code if the epoch itself fails.
 * @afspc: the operational code's older sidereal time (tests only). */
int sat_orbit_init(struct sat_orbit *o, const struct sat_tle *t, int afspc);
/* TEME position (km) and velocity (km/s) @tsince minutes from the epoch:
 * 0 or SAT_E_* */
int sat_orbit_prop(const struct sat_orbit *o, double tsince, double r[3], double v[3]);
int sat_orbit_at(const struct sat_orbit *o, int64_t unix_ms, double r[3], double v[3]);

#endif
