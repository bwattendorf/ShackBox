/* The sky plot's geometry (sat_sky.c): a satellite's azimuth and elevation
 * to a point on MENU > DIGITAL > SAT's polar plot. North up, east right
 * (the sky seen from below, as a map: the usual satellite sky plot), the
 * zenith in the middle and the horizon on the ring of radius @r; the
 * distance from the middle goes with 90 - elevation. Below the horizon is
 * drawn on it, above 90 at the zenith; any azimuth is taken modulo 360.
 * Integers and a table only (the LVGL task draws with it, sat_ui.c);
 * tests/test_sat_sky.c checks it. */
#ifndef SAT_SKY_H
#define SAT_SKY_H

#define SAT_SKY_R_MAX 2000              /* a larger radius is taken as this (32-bit sums) */

/* sin(@deg) x 10000, any whole degree */
int sat_sky_sin(int deg);
/* @az, @el (degrees) to the plot centred at @cx, @cy (y down, as on the
 * screen), horizon radius @r */
void sat_sky_xy(int cx, int cy, int r, int az, int el, int *x, int *y);

#endif
