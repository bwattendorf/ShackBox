/* SmartBeaconing stand-in for the simulator (shackbox_smartbeacon.h).
 *
 * The real logic is shackbox-modes' (crates/aprs/src/smartbeacon.rs), which
 * the simulator does not link. app/aprs_tx.c calls sbx_sb_update/reset to
 * decide when a moving station should send its next APRS position, so this
 * gives the APRS page a believable "a beacon is due" timing without the
 * library. Nothing here keys or transmits; the simulator never goes on the
 * air. This is only a sim stand-in: it is not the SmartBeaconing algorithm.
 */
#include "shackbox_smartbeacon.h"

static int sb_slow_speed = 5;           /* km/h; below this, the slow rate */
static int sb_fast_rate = 60;           /* s between beacons when moving */
static int sb_slow_rate = 1800;         /* s between beacons when stopped */
static uint32_t sb_last;                /* when the last was sent */
static int sb_have_last;                /* a beacon has been sent since reset */

int sbx_sb_set_params(int fast_speed, int fast_rate_s, int slow_speed, int slow_rate_s,
                      int min_turn_time_s, int min_turn_angle, int turn_slope)
{
    (void)fast_speed;
    (void)min_turn_time_s;
    (void)min_turn_angle;
    (void)turn_slope;
    if (fast_rate_s > 0)
        sb_fast_rate = fast_rate_s;
    if (slow_rate_s > 0)
        sb_slow_rate = slow_rate_s;
    if (slow_speed >= 0)
        sb_slow_speed = slow_speed;
    return 0;
}

int sbx_sb_update(uint32_t now_s, int speed_kmh_x10, int heading_deg)
{
    int rate;

    (void)heading_deg;
    rate = (speed_kmh_x10 >= sb_slow_speed * 10) ? sb_fast_rate : sb_slow_rate;
    if (!sb_have_last || (int32_t)(now_s - sb_last) >= rate) {
        sb_last = now_s;
        sb_have_last = 1;
        return 1;
    }
    return 0;
}

void sbx_sb_reset(void)
{
    sb_have_last = 0;
    sb_last = 0;
}
