/* The receiver's side of app/chan_clear.c for the tests that stand in for
 * radio.c: the S-meter's last reading, dated as drivers/rx_look.h does, and
 * the receive filter (300..2700 Hz). A test calls chan_air_ms() every 10 ms
 * with its S-meter's field (src/dsp/status.c: 5.18 units a dB); included
 * once, after radio.h. */
#ifndef CHAN_AIR_H
#define CHAN_AIR_H

#include "rx_look.h"

uint32_t radio_passband = 0x2002986Cu;
static struct radio_look chan_air;
static int chan_air_dead;               /* no readings */
static int chan_air_s9 = 600;           /* the field at S9 */

int radio_look_get(struct radio_look *out)
{
    *out = chan_air;
    return chan_air.n != 0;
}

int radio_smeter_db(int m)
{
    return (m - chan_air_s9) * 10 / 52;
}

/* @ms since the last; the field @level; transmitting or retuned: there
 * from now */
static inline void chan_air_ms(int ms, int level)
{
    if (radio_tx.on || chan_air.hz != radio.hz || chan_air.mode != radio.mode)
        chan_air.there_ms = 0;
    else
        chan_air.there_ms += ms;
    chan_air.hz = radio.hz;
    chan_air.mode = radio.mode;
    chan_air.locked = 1;
    chan_air.quiet = radio.mode == RADIO_FM ? radio.quiet : -1;
    chan_air.smeter = level;
    if (!chan_air_dead)
        chan_air.n++;
}

#endif
