/* SmartBeaconing for ShackBox (shackbox-modes, crates/aprs/src/smartbeacon.rs
 * and crates/shackbox-ffi/src/sb_if.rs): when a moving station should send
 * its next APRS position. Integers only. */
#ifndef SHACKBOX_SMARTBEACON_H
#define SHACKBOX_SMARTBEACON_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* speeds km/h, times seconds, angles degrees; 0 or -1. Default: a car
 * (90 km/h every 60 s, 5 km/h every 30 min, 15 s, 28 degrees, slope 255) */
int sbx_sb_set_params(int fast_speed, int fast_rate_s, int slow_speed, int slow_rate_s,
                       int min_turn_time_s, int min_turn_angle, int turn_slope);

/* A GPS fix; returns 1 to send a position now (recorded as sent), else 0 */
int  sbx_sb_update(uint32_t now_s, int speed_kmh_x10, int heading_deg);
void sbx_sb_reset(void);

#ifdef __cplusplus
}
#endif
#endif
