/* The sky plot's geometry: see sat_sky.h */
#include <stdint.h>
#include "sat_sky.h"

/* sin of 0..90 degrees x 10000 */
static const int16_t sin_t[91] = {
    0, 175, 349, 523, 698, 872, 1045, 1219, 1392, 1564, 1736, 1908, 2079, 2250, 2419, 2588, 2756, 2924,
    3090, 3256, 3420, 3584, 3746, 3907, 4067, 4226, 4384, 4540, 4695, 4848, 5000, 5150, 5299, 5446, 5592,
    5736, 5878, 6018, 6157, 6293, 6428, 6561, 6691, 6820, 6947, 7071, 7193, 7314, 7431, 7547, 7660, 7771,
    7880, 7986, 8090, 8192, 8290, 8387, 8480, 8572, 8660, 8746, 8829, 8910, 8988, 9063, 9135, 9205, 9272,
    9336, 9397, 9455, 9511, 9563, 9613, 9659, 9703, 9744, 9781, 9816, 9848, 9877, 9903, 9925, 9945, 9962,
    9976, 9986, 9994, 9998, 10000,
};

int sat_sky_sin(int d)
{
    d %= 360;
    if (d < 0)
        d += 360;
    if (d <= 90)
        return sin_t[d];
    if (d <= 180)
        return sin_t[180 - d];
    if (d <= 270)
        return -sin_t[d - 180];
    return -sin_t[360 - d];
}

/* n / d to the nearest, halves away from zero; d > 0 */
static int div_round(int n, int d)
{
    return n >= 0 ? (n + d / 2) / d : -((-n + d / 2) / d);
}

void sat_sky_xy(int cx, int cy, int r, int az, int el, int *x, int *y)
{
    int d;

    if (el < 0)
        el = 0;
    if (el > 90)
        el = 90;
    if (r < 0)
        r = 0;
    if (r > SAT_SKY_R_MAX)
        r = SAT_SKY_R_MAX;
    az %= 360;                          /* so az + 90 cannot overflow */
    d = r * (90 - el);                  /* the distance from the middle, x 90 */
    *x = cx + div_round(d * sat_sky_sin(az), 90 * 10000);
    *y = cy - div_round(d * sat_sky_sin(az + 90), 90 * 10000);
}
