/* Where the moon is (moon.c), for the world map: the sublunar point (the
 * place the moon is overhead) from the UTC date and time. Integer maths
 * only (maiden.c's CORDIC), no libm, no FPU, like sun.c.
 *
 * The moon's geocentric ecliptic longitude and latitude use the main
 * periodic terms of Meeus' Astronomical Algorithms, chapter 47 (the
 * ELP-2000/82 series, whose formulae are published; the series itself is
 * a work of the Bureau des Longitudes, used here as a formula, nothing
 * copied byte for byte): the first dozen or so longitude terms and a
 * handful of latitude terms, enough for a few hundredths of a degree,
 * finer than the map's degree a pixel. They are turned to a right
 * ascension and declination with the mean obliquity, and to the
 * sublunar point with Greenwich mean sidereal time (Meeus 12.4). No
 * nutation, no parallax, no topocentric correction (the observer's own
 * place moves the moon up to about a degree against the stars, but the
 * sublunar point is geocentric by definition). */
#ifndef MOON_H
#define MOON_H

#include <stdint.h>

struct moon_pos {
    int32_t lat_e6, lon_e6;             /* the sublunar point, degrees x 10^6, north and east positive */
};

/* the sublunar point at @sec (seconds of the UTC day, 0..86399) on the
 * UTC date @year-@month-@day (years 2000..2099): 0, or -1 for a date or
 * time not taken */
int moon_sublunar(int year, int month, int day, int32_t sec, struct moon_pos *out);

#endif
