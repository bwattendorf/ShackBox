/* SET > Voice Modes, the radio task's side: see voice_radio.h */
#include "dig_cfg.h"
#include "mic_eq.h"
#include "passband.h"
#include "radio.h"
#include "radio_region.h"
#include "rx_dsp.h"
#include "rx_filter.h"
#include "settings.h"
#include "tx_guard.h"
#include "voice_radio.h"
#include "voice_set.h"

/* WFM's mono and SSB's TBW as kept; 1 if the TBW changed (its 22 word
 * must go to the DSP again: radio_want_passband) */
static int extras(const struct settings *s)
{
    int tbw = voice_set_tbw(s), changed = tbw != radio_ssb_tbw;

    radio_wfm_mono = voice_set_wfm_mono(s);     /* the 66 word, on its next poll (radio_key_poll) */
    radio_ssb_tbw = tbw;                        /* SSB's 22 word's low byte (filter_words) */
    return changed;
}

/* The SHARC's receive options (drivers/rx_dsp.h) as kept: the radio task
 * sends each when it changes: the NB's settings (stock's 24 word), NR's
 * level (stock's 46 word), RTTY's TPF, the transmit monitor, and WFM's
 * de-emphasis, whose AUTO goes by the region (75 us for the US plan, and
 * while the region is not known yet, as the DSP program starts; 50 us
 * for every other plan). */
static void rx_dsp_options(const struct settings *s)
{
    const struct radio_region *r = radio_region_get();
    int us = r->state == 0 || radio_region_us();

    rx_dsp_deemph50 = voice_set_deemph50(s, us);
    rx_dsp_nb = rx_dsp_nb_word(voice_set_nb_level(s), voice_set_nb_width(s), voice_set_nb_depth(s));
    rx_dsp_nr = rx_dsp_nr_word(voice_set_nr_level(s));
    /* MULTI > TPF in RTTY (radio_ui.c: OFF until MULTI's values are saved),
       its second peak at the RTTY page's shift */
    rx_dsp_tpf = rx_dsp_tpf_word(s->multi_saved && s->tpf == 1, dig_cfg_rtty_shift_hz(s));
    /* the transmit monitor: SET > Voice Modes' MON, MULTI > MONITOR's level */
    rx_dsp_mon = rx_dsp_mon_word(voice_set_monitor(s), voice_set_monitor_level(s));
    rx_filter_want(s);                          /* the FILTERS page's notch, CW peak, bass and treble */
}

void voice_radio_keep(const struct settings *s)
{
    for (int m = 0; m < RADIO_MODES; m++)
        radio_mode_keep(m, voice_set_filter(s, m), voice_set_agc(s, m));
    extras(s);                                  /* before the first radio_set: its words carry them */
    rx_dsp_options(s);
    /* the transmit microphone EQ (mic_eq.h, job 13): the saved preset,
       Flat if the byte is damaged; the voc task builds it. Audio only,
       never keys. */
    mic_eq_set(s->mic_eq, 0);
}

void voice_radio_funcs(const struct settings *s)
{
    int f = voice_set_start_funcs(s);

    radio_funcs(!!(f & VOICE_FUNC_NB), !!(f & VOICE_FUNC_NR), !!(f & VOICE_FUNC_NOTCH));
}

/* settings_update's: these bytes alone, in the settings as they are now: a
 * whole copy taken before could put back what another task has just saved */
struct take { int req, mode, took; };

static int put_take(struct settings *s, void *arg)
{
    struct take *t = arg;

    return t->took = voice_set_take(s, t->req, &t->mode);
}

/* not while a code plug channel is being set or left, or its leaving was
 * refused: the settings are one's already and the radio the other's still
 * (cp_tune.c), so the filter it is on is not what they keep. Asked again in
 * settings_update's one step: the GUI task may leave the channel between
 * the look and here */
static int put_track(struct settings *s, void *arg)
{
    return tx_guard_cp_settled() && voice_set_track(s, (const struct voice_now *)arg);
}

void voice_radio_poll(void)
{
    struct settings s;
    struct take t = { voice_set_req, -1, 0 };

    settings_get(&s);
    rx_dsp_options(&s);
    if (t.req >= 0) {
        int mode;

        voice_set_req = -1;
        settings_update(put_take, &t);
        if (t.took)
            settings_get(&s);
        else                            /* the settings held (a copy loaded): in force all the same, not saved */
            t.took = voice_set_take(&s, t.req, &t.mode);
        mode = t.mode;
        if (t.took) {
            if (extras(&s))
                radio_want_passband = 1;        /* radio_poll: SSB's words again (TBW) */
            if (mode >= 0) {
                int f = voice_set_filter(&s, mode), a = voice_set_agc(&s, mode);

                radio_mode_keep(mode, f, a);
                if (mode == radio.mode && radio.rx) {
                    if (f >= 0 && f != radio.filter)
                    {
                        radio_filter(f);
                        radio_cp_hand = 1;      /* FM's width: a code plug channel's until the next pick */
                    }
                    if (a >= 0 && a != radio.agc)
                        radio_agc(a);
                }
            }
        }
    }
    /* what the radio is on now, chosen however (the screen, CI-V, here):
     * kept, once no change is waiting for radio_poll. A filter that is not
     * the one its mode keeps is on its way out: another task put that one
     * back while the radio tuned (a code plug channel left) */
    if (radio.rx && radio.hz && radio_want_filter < 0 && radio_filter_before < 0 &&
        radio_want_agc < 0 && radio_want_nb < 0 && radio_want_nr < 0 && radio_want_notch < 0 &&
        tx_guard_cp_settled() && radio.filter == radio_mode_filter(radio.mode)) {
        struct voice_now n = {
            .mode = radio.mode, .filter = radio.filter, .agc = radio.agc,
            .agc_ok = radio_func_ok(RADIO_FUNC_AGC, radio.mode),
            .nb = radio.nb, .nr = radio.nr, .notch = radio.notch,
        };

        if (voice_set_track(&s, &n))
            settings_update(put_track, &n);
    }
}
