/* What the MULTI popup's places set (radio_ui.c), one line each: its
 * settings field and whether the radio uses it yet. A place that is not
 * live shows "not yet" and does not change: nothing reads its setting.
 * TPF and MONITOR are live: RTTY's twin peak filter (dsp/tpf.c) and the
 * transmit monitor's level (dsp/mon.c), read by voice_radio.c and
 * voice_set.c. tools/test_multi_live.py checks each line against
 * the code: a live place's field is read outside the menu, a place that is
 * not live has no reader. */
#ifndef MULTI_PLACE_H
#define MULTI_PLACE_H

/* X(place, settings field, live) */
#define MULTI_PLACES(X)                 \
    X(M_RF_POWER,   rf_power,  1)       \
    X(M_MIC_GAIN,   mic_gain,  1)       \
    X(M_COMP,       comp,      1)       \
    X(M_MONITOR,    monitor,   1)       \
    X(M_KEY_SPEED,  key_wpm,   1)       \
    X(M_CW_PITCH,   cw_pitch,  1)       \
    X(M_TPF,        tpf,       1)       \
    X(M_BKIN_DELAY, key_delay, 1)       \
    X(M_TONE,       tone_ctcss, 1)

#define MULTI_PLACE_ENUM(p, f, l) p,
enum { M_NONE, MULTI_PLACES(MULTI_PLACE_ENUM) M_PLACES };
#undef MULTI_PLACE_ENUM

/* 1 if the radio uses @place's setting; M_NONE and unknown places 0 */
static inline int multi_place_live(int place)
{
#define MULTI_PLACE_LIVE(p, f, l) if (place == (p)) return (l);
    MULTI_PLACES(MULTI_PLACE_LIVE)
#undef MULTI_PLACE_LIVE
    return 0;
}

#endif
