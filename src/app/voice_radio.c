/* SET > Voice Modes, the radio task's side: see voice_radio.h */
#include "radio.h"
#include "settings.h"
#include "voice_radio.h"
#include "voice_set.h"

void voice_radio_keep(const struct settings *s)
{
    for (int m = 0; m < RADIO_MODES; m++)
        radio_mode_keep(m, voice_set_filter(s, m), voice_set_agc(s, m));
}

void voice_radio_funcs(const struct settings *s)
{
    int f = voice_set_start_funcs(s);

    radio_funcs(!!(f & VOICE_FUNC_NB), !!(f & VOICE_FUNC_NR), !!(f & VOICE_FUNC_NOTCH));
}

void voice_radio_poll(void)
{
    struct settings s;
    int req = voice_set_req, mode;

    settings_get(&s);
    if (req >= 0) {
        voice_set_req = -1;
        if (voice_set_take(&s, req, &mode)) {
            settings_set(&s);
            if (mode >= 0) {
                int f = voice_set_filter(&s, mode), a = voice_set_agc(&s, mode);

                radio_mode_keep(mode, f, a);
                if (mode == radio.mode && radio.rx) {
                    if (f >= 0 && f != radio.filter)
                        radio_filter(f);
                    if (a >= 0 && a != radio.agc)
                        radio_agc(a);
                }
            }
        }
    }
    /* what the radio is on now, chosen however (the screen, CI-V, here):
     * kept, once no change is waiting for radio_poll */
    if (radio.rx && radio.hz && radio_want_filter < 0 && radio_want_agc < 0 && radio_want_nb < 0 &&
        radio_want_nr < 0 && radio_want_notch < 0) {
        struct voice_now n = {
            .mode = radio.mode, .filter = radio.filter, .agc = radio.agc,
            .agc_ok = radio_func_ok(RADIO_FUNC_AGC, radio.mode),
            .nb = radio.nb, .nr = radio.nr, .notch = radio.notch,
        };

        if (voice_set_track(&s, &n))
            settings_set(&s);
    }
}
