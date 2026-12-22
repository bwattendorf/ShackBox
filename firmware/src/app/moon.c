/* Where the moon is: see moon.h */
#include "moon.h"
#include "maiden.h"
#include "sun.h"

#define PI_Q30      3373259426LL
#define TWO_PI_Q30  6746518852LL
#define DEG_E6_Q30  18740330LL          /* pi / 180 x 2^30, for degrees x 10^6 / 10^6 */
#define CENTURY_S   3155760000LL        /* seconds in a Julian century */

static int mo_leap(int year)
{
    return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

/* @a (Q30) into -pi..pi */
static int64_t mo_wrap(int64_t a)
{
    a %= TWO_PI_Q30;
    if (a > PI_Q30)
        a -= TWO_PI_Q30;
    else if (a < -PI_Q30)
        a += TWO_PI_Q30;
    return a;
}

static void mo_sc(int64_t a, int64_t *s, int64_t *c)
{
    maiden_sin_cos(mo_wrap(a), s, c);
}

/* degrees x 10^6 into (-180, 180] */
static int32_t mo_wrap_lon(int64_t lon)
{
    lon %= 360000000;
    if (lon > 180000000)
        lon -= 360000000;
    else if (lon <= -180000000)
        lon += 360000000;
    return (int32_t)lon;
}

/* days from 1 January 2000 to @year-@month-@day (a date sun_day_of_year takes) */
static int32_t mo_days_2000(int year, int month, int day)
{
    int32_t n = 0;

    for (int y = 2000; y < year; y++)
        n += mo_leap(y) ? 366 : 365;
    return n + sun_day_of_year(year, month, day) - 1;
}

/* degrees x 10^6 (any size) to radians, Q30, -pi..pi */
static int64_t mo_rad(int64_t deg_e6)
{
    return mo_wrap(deg_e6 % 360000000 * DEG_E6_Q30 / 1000000);
}

/* a mean argument in degrees x 10^6: @base + @rate x T, T in Julian
 * centuries from J2000; @rate is degrees x 10^6 a century, @t seconds
 * from J2000. Split so neither product overflows 64 bits. */
static int64_t mean_arg(int64_t base_e6, int64_t rate_e6, int64_t t)
{
    int64_t adv = rate_e6 / CENTURY_S * t + rate_e6 % CENTURY_S * t / CENTURY_S;

    return (base_e6 + adv) % 360000000;
}

/* @amp_e6 x sin(@arg_e6 degrees), degrees x 10^6 */
static int64_t term(int64_t amp_e6, int64_t arg_e6)
{
    int64_t s, c;

    mo_sc(mo_rad(arg_e6), &s, &c);
    return amp_e6 * s >> 30;
}

int moon_sublunar(int year, int month, int day, int32_t sec, struct moon_pos *out)
{
    int64_t t, lp, d, m, mp, f, lam, beta, eps;
    int64_t sl, cl, sb, cb, se, ce, xe, ye, ze, xq, yq, zq, len, ra, dec, gmst;

    if (!sun_day_of_year(year, month, day) || sec < 0 || sec >= 86400)
        return -1;
    /* seconds from J2000.0 (1 January 2000, 12:00 UT); the minute or so of
     * UTC against the ephemeris time scale moves the moon under a degree. */
    t = (int64_t)mo_days_2000(year, month, day) * 86400 + sec - 43200;

    /* the mean arguments (Meeus 47.1-47.5), degrees x 10^6 */
    lp = mean_arg(218316448, 481267881234LL, t);   /* moon mean longitude */
    d  = mean_arg(297850192, 445267111403LL, t);   /* mean elongation */
    m  = mean_arg(357529109,  35999050291LL, t);   /* sun mean anomaly */
    mp = mean_arg(134963396, 477198867506LL, t);   /* moon mean anomaly */
    f  = mean_arg( 93272095, 483202017523LL, t);   /* argument of latitude */

    /* the main longitude terms (Meeus 47.A, coefficients in 10^-6 deg) */
    lam = lp;
    lam += term(6288774, mp);
    lam += term(1274027, 2 * d - mp);
    lam += term( 658314, 2 * d);
    lam += term( 213618, 2 * mp);
    lam += term(-185116, m);
    lam += term(-114332, 2 * f);
    lam += term(  58793, 2 * d - 2 * mp);
    lam += term(  57066, 2 * d - m - mp);
    lam += term(  53322, 2 * d + mp);
    lam += term(  45758, 2 * d - m);
    lam += term( -40923, m - mp);
    lam += term( -34720, d);
    lam += term( -30383, m + mp);
    lam += term(  15327, 2 * d - 2 * f);
    lam += term( -12528, mp + 2 * f);
    lam += term(  10980, mp - 2 * f);

    /* the main latitude terms (Meeus 47.B) */
    beta  = term(5128122, f);
    beta += term( 280602, mp + f);
    beta += term( 277693, mp - f);
    beta += term( 173237, 2 * d - f);
    beta += term(  55413, 2 * d - mp + f);
    beta += term(  46271, 2 * d - mp - f);
    beta += term(  32573, 2 * d + f);
    beta += term(  17198, 2 * mp + f);
    beta += term(   9266, 2 * d + mp - f);
    beta += term(   8822, 2 * mp - f);
    beta += term(   8216, 2 * d - m - f);
    beta += term(   4324, 2 * d - 2 * mp - f);

    /* the mean obliquity of the ecliptic (as sun.c), degrees x 10^6 */
    eps = 23439291 - 13004 * t / CENTURY_S;

    /* the moon's unit vector in ecliptic coordinates, then rotated to
     * equatorial by the obliquity */
    mo_sc(mo_rad(lam), &sl, &cl);
    mo_sc(mo_rad(beta), &sb, &cb);
    mo_sc(mo_rad(eps), &se, &ce);
    xe = cb * cl >> 30;
    ye = cb * sl >> 30;
    ze = sb;
    xq = xe;
    yq = (ye * ce >> 30) - (ze * se >> 30);
    zq = (ye * se >> 30) + (ze * ce >> 30);

    /* declination = asin(zq) = the angle of (|(xq, yq)|, zq) */
    maiden_to_axis(xq < 0 ? -xq : xq, yq, &len);
    dec = maiden_to_axis(len, zq, 0);
    out->lat_e6 = (int32_t)(dec * 1000000 / DEG_E6_Q30);

    /* right ascension = atan2(yq, xq), kept in -pi..pi */
    ra = maiden_to_axis(xq < 0 ? -xq : xq, yq, 0);
    if (xq < 0)
        ra = yq >= 0 ? PI_Q30 - ra : -PI_Q30 - ra;

    /* Greenwich mean sidereal time (Meeus 12.4, the main terms), degrees
     * x 10^6: the sublunar longitude is the right ascension less it */
    gmst = (280460618 + 360985647LL * t / 86400) % 360000000;
    out->lon_e6 = mo_wrap_lon(ra * 1000000 / DEG_E6_Q30 - gmst);
    return 0;
}
