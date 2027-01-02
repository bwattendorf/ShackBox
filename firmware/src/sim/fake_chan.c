/* app/chan_clear.c for the simulator: its radio gives no dated S-meter
 * readings (fake_radio.c radio_look_get), so what listens before a call
 * (drivers/chan_listen.c, the real one) hears a channel with nobody on it,
 * and a call goes out after its listening time as on a quiet band. */
#include "chan_clear.h"
#include "radio.h"

void chan_clear_step(struct chan_listen *l, uint32_t ms, int call)
{
    static uint32_t n;
    struct chan_read r = {
        .ms = ms, .n = ++n, .hz = radio.hz, .mode = radio.mode, .level = 100, .there_ms = 60000, .call = call,
        .on = radio.rx && !radio_tx.on, .settle_ms = CHAN_SETTLE_SSB,
    };

    chan_listen_step(l, &r);
}

void chan_clear_sound(struct chan_listen *l, struct chan_tone *t, uint32_t ms, const int16_t *s, int n, int bw)
{
    (void)l, (void)t, (void)ms, (void)s, (void)n, (void)bw;
}
