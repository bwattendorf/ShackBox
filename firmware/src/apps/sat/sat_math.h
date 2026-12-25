/* Double-precision maths for the satellite tracker (sat_math.c): the
 * firmware has no libm, and SGP4 needs doubles (a float's 24 bits lose
 * kilometres in the mean anomaly within days). Written here: Cody-Waite
 * reduction by pi/2 in three parts and Taylor series to the 17th/18th
 * power on |x| <= pi/4 for sin and cos; atan by halving the angle twice
 * and its series; square and cube roots by Newton's method from a guess
 * made from the exponent. About one unit in the last place, checked
 * against the host's libm in tests/test_sat_sgp4.c. Pure C, no state: the
 * same results on the ARM (VFP, sat task) and the PC. */
#ifndef SAT_MATH_H
#define SAT_MATH_H

#define SM_PI     3.14159265358979323846
#define SM_TWO_PI 6.28318530717958647692

static inline double sm_fabs(double x)
{
    return x < 0.0 ? -x : x;
}

double sm_sqrt(double x);           /* 0 for x <= 0 */
double sm_cbrt(double x);           /* any sign */
double sm_sin(double x);            /* |x| < 1e9 */
double sm_cos(double x);
double sm_atan2(double y, double x);    /* -pi .. pi; 0 for 0, 0 */
double sm_asin(double x);           /* x clamped to -1 .. 1 */
double sm_trunc(double x);          /* toward zero, |x| < 2^62 */
double sm_floor(double x);
double sm_round(double x);          /* half away from zero */
double sm_fmod(double x, double y); /* x - trunc(x / y) y, as C's fmod; y > 0 */

#endif
