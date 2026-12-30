/* The satellite seen from the ground (sat_look.c): look angles, passes and
 * the Doppler shift. A C port of the ShackBox library's crates/sat
 * (observer.rs, pass.rs). TEME is turned to Earth-fixed by the GMST alone
 * (no polar motion, UT1 = UTC: well under a kilometre); the place is
 * geodetic on WGS-84 as the GPS gives it; no refraction.
 *
 * The observer's position is kept only in the caller's struct, never
 * logged. Doubles: the sat task (VFP) only. */
#ifndef SAT_LOOK_H
#define SAT_LOOK_H

#include <stdint.h>
#include "sat_sgp4.h"

struct sat_obs {
    double ecef[3];                     /* km */
    double sin_lat, cos_lat, sin_lon, cos_lon;
};

struct sat_view {
    double az_deg, el_deg;              /* azimuth from north through east; elevation */
    double range_km, rate_km_s;         /* range rate positive going away */
};

struct sat_pass {
    int64_t aos_ms, tca_ms, los_ms;
    double max_el_deg, aos_az_deg, tca_az_deg, los_az_deg;
    int in_progress;                    /* up at the start: aos_ms is the rise before */
    int open_end;                       /* up at the window's end: los_ms is the end */
};

#define SAT_C_KM_S 299792.458

/* degrees x 10^6 and metres, as the GPS gives them */
void sat_obs_set(struct sat_obs *o, int32_t lat_e6, int32_t lon_e6, int32_t height_m);
/* 0 or SAT_E_* */
int sat_view_at(const struct sat_orbit *s, const struct sat_obs *o, int64_t unix_ms, struct sat_view *out);
/* the next pass above @min_el_deg from @from_ms to @until_ms: 1 found,
 * 0 none, < 0: -SAT_E_* (no position, e.g. decayed). The search steps no
 * further than the line of sight can turn towards the horizon (|v| /
 * range), halves the crossings to 250 ms and finds the top by
 * golden-section search. */
int sat_next_pass(const struct sat_orbit *s, const struct sat_obs *o, int64_t from_ms, int64_t until_ms,
                  double min_el_deg, struct sat_pass *out);
/* the frequency heard (Hz, rounded) for @f_hz sent with range rate
 * @rate_km_s: f (1 - v / c); coming closer is heard higher */
int64_t sat_doppler_hz(int64_t f_hz, double rate_km_s);
/* where to send for the satellite to hear us on @f_hz */
int64_t sat_uplink_hz(int64_t f_hz, double rate_km_s);

#endif
