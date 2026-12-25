/* The screen simulator's SmartBeaconing stand-in (docs/SIMULATOR.md): a
 * stand-in for crates/aprs/src/smartbeacon.rs (shackbox_smartbeacon.h,
 * sbx_sb_*), so the APRS page's transmit side (app/aprs_tx.c) links in the
 * simulator. The real decision maths are in the crate and tested there
 * (src/tests/test_aprs_tx.c drives them through its own stand-in).
 *
 * Nothing transmits in the simulator, so a beacon is never "due" here:
 * sbx_sb_update always answers 0. That matches the simulator's rule that
 * the transmit path stays idle; the APRS page still draws and its receive
 * side still works. sbx_sb_reset and sbx_sb_set_params only have to exist
 * and behave, so the page's calls are harmless. */
#include "shackbox_smartbeacon.h"

int sbx_sb_set_params(int fast_speed, int fast_rate_s, int slow_speed, int slow_rate_s,
                      int min_turn_time_s, int min_turn_angle, int turn_slope)
{
    (void)fast_speed;
    (void)fast_rate_s;
    (void)slow_speed;
    (void)slow_rate_s;
    (void)min_turn_time_s;
    (void)min_turn_angle;
    (void)turn_slope;
    return 0;
}

int sbx_sb_update(uint32_t now_s, int speed_kmh_x10, int heading_deg)
{
    (void)now_s;
    (void)speed_kmh_x10;
    (void)heading_deg;
    return 0; /* never due: the simulator never transmits */
}

void sbx_sb_reset(void)
{
}
