/* Beacon settings blocks for ShackBox (shackbox-modes,
 * crates/aprs/src/beacon.rs and crates/shackbox-ffi/src/beacon_if.rs):
 * a fixed APRS position for when there is no GPS fix, SmartBeaconing
 * tuning with documented ranges, and the WSPR transmit interval and
 * offset. Integers and pointers only. Setters refuse (return -1) out of
 * range, never clamp; *_to_bytes serialize into a caller buffer for the
 * settings file; *_from_bytes load one back and are forgiving (a short or
 * corrupt buffer defaults safely). Positions are in millionths of a degree
 * (e6), north and east positive. */
#ifndef SHACKBOX_BEACON_H
#define SHACKBOX_BEACON_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Serialized block lengths (buffer sizes for *_to_bytes). The SmartBeacon
 * block may write two more bytes than the minimum when turn_slope fits. */
#define SBX_BEACON_FIXED_BYTES 9
#define SBX_BEACON_SB_BYTES 13
#define SBX_BEACON_WSPR_BYTES 4

/* --- Fixed APRS position (used only when there is no GPS fix) --- */

/* Set from a latitude and longitude in e6 microdegrees. 0 ok; -1 if
 * latitude is outside -90..90 or longitude outside -180..180 degrees. */
int sbx_beacon_fixed_set_latlon(int32_t lat_e6, int32_t lon_e6);

/* Set from a NUL-terminated 4- or 6-character Maidenhead locator (any
 * case), placed at the centre of the square. 0 ok; -1 if null or not a
 * valid locator. */
int sbx_beacon_fixed_set_grid(const char *grid);

/* Clear the fixed position (disabled). */
void sbx_beacon_fixed_disable(void);

/* 1 if a fixed position is set and enabled, else 0. */
int sbx_beacon_fixed_enabled(void);

/* The fixed latitude/longitude in e6 microdegrees (0 when disabled). */
int32_t sbx_beacon_fixed_lat_e6(void);
int32_t sbx_beacon_fixed_lon_e6(void);

/* Serialize; returns bytes written (<= SBX_BEACON_FIXED_BYTES) or -1. */
int sbx_beacon_fixed_to_bytes(uint8_t *out, int cap);

/* Load from a settings buffer (forgiving: short/out-of-range -> disabled). */
void sbx_beacon_fixed_from_bytes(const uint8_t *buf, int len);

/* --- SmartBeaconing tuning ---
 * low_speed  1..50 km/h   (below this, the slow rate)
 * high_speed >low_speed, <=400 km/h (at/above this, the fast rate)
 * slow_rate  60..7200 s   fast_rate 5..600 s and <= slow_rate
 * turn_angle 5..90 deg    turn_slope 10..1000   turn_time 5..255 s
 * Default: a car (5/90 km/h, 1800/60 s, 28 deg, slope 255, 15 s). */
int sbx_beacon_sb_set(int low_speed, int high_speed, int slow_rate, int fast_rate,
                      int turn_angle, int turn_slope, int turn_time);

int sbx_beacon_sb_low_speed(void);
int sbx_beacon_sb_high_speed(void);
int sbx_beacon_sb_slow_rate(void);
int sbx_beacon_sb_fast_rate(void);
int sbx_beacon_sb_turn_angle(void);
int sbx_beacon_sb_turn_slope(void);
int sbx_beacon_sb_turn_time(void);

/* Serialize; returns bytes written (<= SBX_BEACON_SB_BYTES) or -1. */
int sbx_beacon_sb_to_bytes(uint8_t *out, int cap);

/* Load (forgiving: short/out-of-range -> the car default). */
void sbx_beacon_sb_from_bytes(const uint8_t *buf, int len);

/* --- WSPR transmit ---
 * interval_min: minutes between transmissions; 0 = manual only, otherwise
 *   even (slots start on even minutes) and at most 120.
 * offset_hz: audio tone offset within the 200 Hz WSPR sub-band, 0..200.
 * Default: every 10 minutes, offset 100 (centre). */
int sbx_beacon_wspr_set(int interval_min, int offset_hz);

int sbx_beacon_wspr_interval_min(void);
int sbx_beacon_wspr_offset_hz(void);

/* Serialize; returns bytes written (<= SBX_BEACON_WSPR_BYTES) or -1. */
int sbx_beacon_wspr_to_bytes(uint8_t *out, int cap);

/* Load (forgiving: short/out-of-range -> every 10 minutes, centre). */
void sbx_beacon_wspr_from_bytes(const uint8_t *buf, int len);

#ifdef __cplusplus
}
#endif
#endif
