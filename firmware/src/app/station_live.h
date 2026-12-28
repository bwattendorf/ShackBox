/* The station page's live line (wifi/web.c, GET /station/live): where the
 * radio is, its S-meter and the band scope's last sweep, as one frame after
 * another on an open connection. Pure: host tested.
 *
 * A frame, little endian, STATION_FRAME bytes:
 *   0 "SBX" 2      4 the frequency, Hz        8, 12 the sweep's edges, Hz
 *  16 the sweeps' count (low 16 bits)        18 the mode, RADIO_*
 *  19 bit 0 transmitting, 1 the S-meter is one, 2 a source of power, 3 charging
 *  20 the S-meter, dB over S9 (signed)       21 the battery, %; 255 not known
 *  22 how many bins
 *  24 Po, mW                                 26 SWR x 10, 0 not known (both 0 receiving)
 *  27 the PA's temperature: 0 not read, 1 fine, 2 power reduced, 3 too hot to transmit
 *  28 the supply, mV    30 the PA's current, mA    32 out of the battery, mA
 *  34 RF POWER, %       35 the most allowed now, %    36 ALC, %
 *  37 1: SET > Function > Transmit is ON      38, 39 0
 *  40 the bins, 0..255 */
#ifndef STATION_LIVE_H
#define STATION_LIVE_H

#include <stdint.h>

#define STATION_BINS  475               /* SCOPE_BINS */
#define STATION_HEAD  40
#define STATION_FRAME (STATION_HEAD + STATION_BINS)

struct station_now {
    uint32_t hz, centre;                /* centre 0: the frequency */
    int span_khz;                       /* 0: no scope, the bins sent as 0 */
    uint32_t sweeps;
    int mode, tx, power, charging, battery;     /* battery -1: not known */
    int smeter, smeter_ok;              /* dB over S9 */
    int po_mw, swr_x10, temp, vd_mv, id_ma, batt_ma, rf_pct, max_pct, alc_pct, tx_on;
};

/* the frame into @out (STATION_FRAME bytes) */
void station_frame(const struct station_now *n, const uint8_t *bins, uint8_t *out);
/* a mode the page may set, by its name ("USB"): RADIO_*, -1 none */
int station_mode(const char *name);
/* a span the page may set: 1 */
int station_span_ok(int khz);

/* station_radio.c: the radio as it is; 1 while it transmits or is about to
 * (tuning would move a signal on the air) */
void station_now(struct station_now *n, uint32_t sweeps);
int station_on_air(void);

#endif
