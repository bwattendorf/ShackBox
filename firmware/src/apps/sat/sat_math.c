/* Double-precision maths: see sat_math.h */
#include <stdint.h>
#include "sat_math.h"

union dbits {
    double d;
    uint64_t u;
};

double sm_trunc(double x)
{
    if (x >= 4.6e18 || x <= -4.6e18)
        return x;                       /* past 2^62: already whole */
    return (double)(int64_t)x;
}

double sm_floor(double x)
{
    double t = sm_trunc(x);

    return t > x ? t - 1.0 : t;
}

double sm_round(double x)
{
    return x < 0.0 ? -sm_floor(-x + 0.5) : sm_floor(x + 0.5);
}

double sm_fmod(double x, double y)
{
    return x - sm_trunc(x / y) * y;
}

double sm_sqrt(double x)
{
    union dbits b;
    double y;

    if (!(x > 0.0))
        return 0.0;
#if defined(__arm__) && defined(__ARM_FP) && (__ARM_FP & 8)
    /* the VFP's own, correctly rounded (about 30 cycles on the A9, against
     * six divides below) */
    __asm__("vsqrt.f64 %P0, %P1" : "=w"(y) : "w"(x));
    (void)b;
#else
    /* the exponent halved: within a factor of 1.5 of the root */
    b.d = x;
    b.u = (b.u >> 1) + ((uint64_t)0x1FF8 << 48);
    y = b.d;
    for (int i = 0; i < 6; i++)
        y = 0.5 * (y + x / y);
#endif
    return y;
}

double sm_cbrt(double x)
{
    union dbits b;
    double a = sm_fabs(x), y;

    if (a == 0.0)
        return 0.0;
    /* the exponent divided by three */
    b.d = a;
    b.u = b.u / 3 + ((uint64_t)0x2A9F7893782DA1CEull);
    y = b.d;
    for (int i = 0; i < 8; i++)
        y = y - (y * y * y - a) / (3.0 * y * y);
    return x < 0.0 ? -y : y;
}

/* pi/2 in three parts, the first two with their low bits clear so that
 * k times them is exact for |k| < 2^20 (fdlibm's pio2_1, pio2_2, pio2_2t) */
#define PIO2_1  1.57079632673412561417e+00
#define PIO2_2  6.07710050630396597660e-11
#define PIO2_2T 2.02226624879595063154e-21

static double reduce(double x, int *quadrant)
{
    double k = sm_round(x * 0.63661977236758134308);   /* 2 / pi */

    *quadrant = (int)((int64_t)k & 3);
    return ((x - k * PIO2_1) - k * PIO2_2) - k * PIO2_2T;
}

/* the Taylor series on |r| <= pi/4 (the 19th term is under 1e-19) */
static double sin_poly(double r)
{
    double z = r * r;

    return r * (1.0 + z * (-1.0 / 6 + z * (1.0 / 120 + z * (-1.0 / 5040 + z * (1.0 / 362880
           + z * (-1.0 / 39916800 + z * (1.0 / 6227020800.0 + z * (-1.0 / 1307674368000.0
           + z * (1.0 / 355687428096000.0)))))))));
}

static double cos_poly(double r)
{
    double z = r * r;

    return 1.0 + z * (-0.5 + z * (1.0 / 24 + z * (-1.0 / 720 + z * (1.0 / 40320 + z * (-1.0 / 3628800
           + z * (1.0 / 479001600.0 + z * (-1.0 / 87178291200.0 + z * (1.0 / 20922789888000.0
           + z * (-1.0 / 6402373705728000.0)))))))));
}

double sm_sin(double x)
{
    int q;
    double r = reduce(x, &q);

    switch (q) {
    case 0:  return sin_poly(r);
    case 1:  return cos_poly(r);
    case 2:  return -sin_poly(r);
    default: return -cos_poly(r);
    }
}

double sm_cos(double x)
{
    int q;
    double r = reduce(x, &q);

    switch (q) {
    case 0:  return cos_poly(r);
    case 1:  return -sin_poly(r);
    case 2:  return -cos_poly(r);
    default: return sin_poly(r);
    }
}

/* atan for 0 <= t <= 1: halved twice (atan t = 2 atan(t / (1 + sqrt(1 + t^2)))),
 * so |t| <= tan(pi/16) < 0.2, then the series to t^27 */
static double atan01(double t)
{
    double z, s = 0.0;

    for (int i = 0; i < 2; i++)
        t = t / (1.0 + sm_sqrt(1.0 + t * t));
    z = t * t;
    for (int n = 13; n >= 0; n--)       /* sum of (-1)^n z^n / (2n + 1) */
        s = s * z + ((n & 1) ? -1.0 : 1.0) / (2 * n + 1);
    return 4.0 * t * s;
}

double sm_atan2(double y, double x)
{
    double ax = sm_fabs(x), ay = sm_fabs(y), a;

    if (ax == 0.0 && ay == 0.0)
        return 0.0;
    a = ay <= ax ? atan01(ay / ax) : SM_PI / 2 - atan01(ax / ay);
    if (x < 0.0)
        a = SM_PI - a;
    return y < 0.0 ? -a : a;
}

double sm_asin(double x)
{
    if (x >= 1.0)
        return SM_PI / 2;
    if (x <= -1.0)
        return -SM_PI / 2;
    return sm_atan2(x, sm_sqrt(1.0 - x * x));
}
