/* Is the frequency clear, asked of the radio: see chan_clear.h */
#include "chan_clear.h"
#include "fm_sql.h"
#include "passband.h"
#include "radio.h"
#include "rx_look.h"

#define MID_HZ 1500                     /* ARDOP's and XARA's middle */

void chan_clear_step(struct chan_listen *l, uint32_t ms, int call)
{
    struct radio_look k;
    struct chan_read r = {
        .ms = ms, .hz = radio.hz, .mode = radio.mode, .level = -1, .there_ms = -1, .call = call,
        .on = radio.rx && !radio_tx.on && radio_want_tx <= 0,
        .settle_ms = radio.mode == RADIO_FM || RADIO_MODE_DV(radio.mode) ? CHAN_SETTLE_FM : CHAN_SETTLE_SSB,
    };

    r.set = radio_passband;             /* what else makes it another receiver */
    r.set = r.set * 31 + (uint32_t)radio.filter;
    r.set = r.set * 31 + (uint32_t)radio.preamp;
    r.set = r.set * 31 + (uint32_t)radio.agc;
    r.set = r.set * 31 + (uint32_t)radio.rf_gain;
    if (radio_look_get(&k)) {
        r.n = k.n;
        if (k.hz == r.hz && k.mode == r.mode && k.locked && k.smeter >= 0) {
            r.level = k.smeter;
            r.there_ms = k.there_ms;
            r.loud = radio_smeter_db(k.smeter) >= (r.hz < CHAN_LOUD_VHF_HZ ? CHAN_LOUD_HF_DB : CHAN_LOUD_VHF_DB);
            r.quiet = r.mode == RADIO_FM && k.quiet >= fm_sql_threshold(FM_BUSY_SQL);
        }
    }
    chan_listen_step(l, &r);
}

void chan_clear_sound(struct chan_listen *l, struct chan_tone *t, uint32_t ms, const int16_t *s, int n, int bw)
{
    int lo, hi, found;

    if (!chan_listen_settled(l)) {
        chan_tone_reset(t);             /* not one sample from before */
        return;
    }
    if (!passband_edges(radio_passband, &lo, &hi))
        return;
    while (n > 0) {
        int k = n < CHAN_TONE_FFT / 2 ? n : CHAN_TONE_FFT / 2;

        found = chan_tone_put(t, s, k, lo, hi, MID_HZ, bw);
        if (found > 0)
            chan_listen_shape(l, ms, 1);
        s += k;
        n -= k;
    }
}
