/* NCDXF/IARU International Beacon Project schedule for ShackBox
 * (shackbox-modes, crates/ncdxf and crates/shackbox-ffi/src/ncdxf_if.rs).
 *
 * Eighteen beacons share five HF bands (20, 17, 15, 12 and 10 m). Every
 * three minutes each beacon transmits once on each band: 14.100 MHz for
 * ten seconds, then 18.110, 21.150, 24.930 and 28.200 MHz, each ten
 * seconds later. So at any instant one beacon is on each of the five
 * bands, and the set steps round a 180-second cycle aligned to the top of
 * the UTC hour (slot 0 at mm:ss 00:00, 03:00, ...).
 *
 * These calls say which beacon is on each band at a UTC time, the
 * great-circle distance and bearing to each from a Maidenhead grid, and a
 * "which did I hear" table that carries the operator's per-band levels.
 * From the published NCDXF/IARU timetable (ncdxf.org/beacon; see
 * docs/PROVENANCE.md), not from any program's code. Stateless, no network,
 * no transmit. Integers and pointers only; call from any one task. Tested
 * on the PC only. */
#ifndef SHACKBOX_NCDXF_H
#define SHACKBOX_NCDXF_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Errors (negative). */
#define SBX_NCDXF_BAD_GRID (-1) /* a locator could not be read */
#define SBX_NCDXF_BAD_ARG  (-2) /* null/short buffer or bad index */

/* One "which did I hear" row. All integers; distance km, bearing degrees. */
struct sbx_ncdxf_heard {
    uint32_t band;        /* band index 0..4 (20,17,15,12,10 m) */
    uint32_t beacon;      /* beacon index 0..17 */
    int32_t  level;       /* the operator's reported level, carried through */
    uint32_t dist_km;     /* great-circle distance to the beacon */
    uint32_t bearing_deg; /* initial bearing to the beacon, 0..359 */
};

/* Table sizes. */
int sbx_ncdxf_beacon_count(void); /* 18 */
int sbx_ncdxf_band_count(void);   /* 5 */

/* Band i's label ("20m".."10m") as a C string, or "" out of range. */
const char *sbx_ncdxf_band_name(int i);
/* Band i's beacon transmit frequency, kHz (0 out of range). */
uint32_t sbx_ncdxf_band_khz(int i);

/* Beacon i's callsign / location as a C string, or "" out of range. */
const char *sbx_ncdxf_call(int i);
const char *sbx_ncdxf_qth(int i);
/* Beacon i's position, millionths of a degree (0 out of range). */
int32_t sbx_ncdxf_lat_e6(int i);
int32_t sbx_ncdxf_lon_e6(int i);

/* The cycle slot 0..17 at utc_secs (Unix seconds, UTC). */
int sbx_ncdxf_slot(uint32_t utc_secs);
/* Seconds 0..9 since the current beacons began their turn. */
int sbx_ncdxf_secs_into_slot(uint32_t utc_secs);
/* The beacon index 0..17 transmitting on band (0..4) at utc_secs, or
 * SBX_NCDXF_BAD_ARG for a bad band index. */
int sbx_ncdxf_on_band(uint32_t utc_secs, int band);
/* Fill out[0..band_count) with the beacon index on each band at utc_secs,
 * in band order. Returns the count written (5) or SBX_NCDXF_BAD_ARG for a
 * null/short buffer. */
int sbx_ncdxf_on_now(uint32_t utc_secs, uint32_t *out, int cap);

/* Distance (km) and initial bearing (degrees) to beacon `beacon` from a
 * position in micro-degrees, written to *dist_km and *bearing_deg. 0 ok,
 * SBX_NCDXF_BAD_ARG for a bad beacon index or a null output. */
int sbx_ncdxf_range_bearing_e6(int32_t lat_e6, int32_t lon_e6, int beacon,
                               uint32_t *dist_km, uint32_t *bearing_deg);
/* As above but from a NUL-terminated Maidenhead locator; adds
 * SBX_NCDXF_BAD_GRID for a bad locator. */
int sbx_ncdxf_range_bearing_grid(const char *grid, int beacon,
                                 uint32_t *dist_km, uint32_t *bearing_deg);

/* Fill out[0..band_count) with the "which did I hear" table at utc_secs
 * from lat_e6/lon_e6: one row per band with the beacon that was on it, the
 * matching levels[band], and the path to it. levels and out must each have
 * at least band_count entries. Returns the count written (5) or
 * SBX_NCDXF_BAD_ARG for a null/short buffer. */
int sbx_ncdxf_heard(uint32_t utc_secs, int32_t lat_e6, int32_t lon_e6,
                    const int32_t *levels, int n_levels,
                    struct sbx_ncdxf_heard *out, int cap);

#ifdef __cplusplus
}
#endif

#endif /* SHACKBOX_NCDXF_H */
