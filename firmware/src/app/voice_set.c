/* SET > Voice Modes' saved receive settings: see voice_set.h */
#include "passband.h"
#include "radio.h"
#include "voice_set.h"

volatile int voice_set_req = -1;

int voice_set_filter(const struct settings *s, int mode)
{
    int v;

    if (mode < 0 || mode >= VOICE_FILTER_MODES)
        return -1;
    v = s->vs_filter[mode];
    return v >= 1 && v <= VOICE_FILTERS_MAX ? v - 1 : -1;
}

int voice_set_agc(const struct settings *s, int mode)
{
    int v;

    if (mode < 0 || mode >= VOICE_AGC_MODES)
        return -1;
    v = s->vs_agc[mode];
    return v >= RADIO_AGC_FAST + 1 && v <= RADIO_AGC_SLOW + 1 ? v - 1 : -1;
}

int voice_set_start_funcs(const struct settings *s)
{
    if (s->vs_funcs_start == VOICE_START_OFF)
        return 0;
    return s->vs_funcs & VOICE_FUNC_ALL;
}

int voice_set_track(struct settings *s, const struct voice_now *n)
{
    int changed = 0, f;

    if (n->mode >= 0 && n->mode < VOICE_FILTER_MODES && n->filter >= 0 && n->filter < VOICE_FILTERS_MAX &&
        s->vs_filter[n->mode] != n->filter + 1) {
        s->vs_filter[n->mode] = (uint8_t)(n->filter + 1);
        changed = 1;
    }
    if (n->agc_ok && n->mode >= 0 && n->mode < VOICE_AGC_MODES && n->agc >= RADIO_AGC_FAST &&
        n->agc <= RADIO_AGC_SLOW && s->vs_agc[n->mode] != n->agc + 1) {
        s->vs_agc[n->mode] = (uint8_t)(n->agc + 1);
        changed = 1;
    }
    f = (n->nb ? VOICE_FUNC_NB : 0) | (n->nr ? VOICE_FUNC_NR : 0) | (n->notch ? VOICE_FUNC_NOTCH : 0);
    if ((s->vs_funcs & VOICE_FUNC_ALL) != f || (s->vs_funcs & ~VOICE_FUNC_ALL)) {
        s->vs_funcs = (uint8_t)f;
        changed = 1;
    }
    return changed;
}

int voice_set_take(struct settings *s, int req, int *mode)
{
    int kind = req >> 16, m = req >> 8 & 0xFF, v = req & 0xFF;

    *mode = -1;
    if (req < 0)
        return 0;
    switch (kind) {
    case VOICE_REQ_AGC:
        if (m >= VOICE_AGC_MODES || v > RADIO_AGC_SLOW)
            return 0;
        s->vs_agc[m] = (uint8_t)(v + 1);
        *mode = m;
        return 1;
    case VOICE_REQ_FILTER:
        if (m >= VOICE_FILTER_MODES || v >= VOICE_FILTERS_MAX)
            return 0;
        s->vs_filter[m] = (uint8_t)(v + 1);
        *mode = m;
        return 1;
    case VOICE_REQ_START:
        s->vs_funcs_start = v == VOICE_START_OFF ? VOICE_START_OFF : 0;
        return 1;
    case VOICE_REQ_WFM_MONO:
        s->vs_wfm_mono = v == VOICE_WFM_MONO ? VOICE_WFM_MONO : 0;
        return 1;
    case VOICE_REQ_TBW:
        if (v > PASSBAND_TBW_NAR)
            return 0;
        s->vs_ssb_tbw = (uint8_t)(v + 1);
        return 1;
    case VOICE_REQ_DEEMPH:
        if (v > VOICE_DEEMPH_50)
            return 0;
        s->vs_wfm_deemph = (uint8_t)v;
        return 1;
    case VOICE_REQ_NB_LEVEL:
    case VOICE_REQ_NB_WIDTH:
        if (v > 100)
            return 0;
        if (kind == VOICE_REQ_NB_LEVEL)
            s->vs_nb_level = (uint8_t)(v + 1);
        else
            s->vs_nb_width = (uint8_t)(v + 1);
        return 1;
    case VOICE_REQ_NB_DEPTH:
        if (v < 1 || v > 10)
            return 0;
        s->vs_nb_depth = (uint8_t)v;
        return 1;
    case VOICE_REQ_NR_LEVEL:
        if (v > 15)
            return 0;
        s->vs_nr_level = (uint8_t)(v + 1);
        return 1;
    case VOICE_REQ_MONITOR:
        if (v > 1)
            return 0;
        s->vs_monitor = (uint8_t)v;
        return 1;
    default:
        return 0;
    }
}

int voice_set_next_agc(int a)
{
    return a >= RADIO_AGC_FAST && a < RADIO_AGC_SLOW ? a + 1 : RADIO_AGC_FAST;
}

int voice_set_next_filter(int mode, int f, int count, int (*ok)(int mode, int f))
{
    if (count <= 0)
        return -1;
    if (count > VOICE_FILTERS_MAX)
        count = VOICE_FILTERS_MAX;
    for (int i = 1; i <= count; i++) {
        int g = ((f < 0 || f >= count ? -1 : f) + i) % count;     /* from the first if @f is none */

        if (ok(mode, g))
            return g;
    }
    return -1;
}

int voice_set_wfm_mono(const struct settings *s)
{
    return s->vs_wfm_mono == VOICE_WFM_MONO;
}

int voice_set_tbw(const struct settings *s)
{
    int v = s->vs_ssb_tbw;

    return v >= PASSBAND_TBW_WIDE + 1 && v <= PASSBAND_TBW_NAR + 1 ? v - 1 : PASSBAND_TBW_MID;
}

int voice_set_next_tbw(int tbw)
{
    if (tbw < PASSBAND_TBW_WIDE || tbw > PASSBAND_TBW_NAR)
        tbw = PASSBAND_TBW_MID;
    return tbw == PASSBAND_TBW_NAR ? PASSBAND_TBW_WIDE : tbw + 1;
}

int voice_set_deemph(const struct settings *s)
{
    int v = s->vs_wfm_deemph;

    return v == VOICE_DEEMPH_75 || v == VOICE_DEEMPH_50 ? v : VOICE_DEEMPH_AUTO;
}

int voice_set_deemph50(const struct settings *s, int region_us)
{
    int d = voice_set_deemph(s);

    if (d == VOICE_DEEMPH_AUTO)
        return !region_us;
    return d == VOICE_DEEMPH_50;
}

int voice_set_next_deemph(int d)
{
    return d == VOICE_DEEMPH_AUTO ? VOICE_DEEMPH_75 : d == VOICE_DEEMPH_75 ? VOICE_DEEMPH_50 : VOICE_DEEMPH_AUTO;
}

static int pct_of(int b, int def)
{
    return b >= 1 && b <= 101 ? b - 1 : def;
}

int voice_set_nb_level(const struct settings *s)
{
    return pct_of(s->vs_nb_level, VOICE_NB_LEVEL_DEF);
}

int voice_set_nb_width(const struct settings *s)
{
    return pct_of(s->vs_nb_width, VOICE_NB_WIDTH_DEF);
}

int voice_set_nb_depth(const struct settings *s)
{
    int d = s->vs_nb_depth;

    return d >= 1 && d <= 10 ? d : VOICE_NB_DEPTH_DEF;
}

int voice_set_next_nb_pct(int v)
{
    return v >= 100 ? 0 : v / 10 * 10 + 10;
}

int voice_set_next_nb_depth(int d)
{
    return d >= 10 || d < 1 ? 1 : d + 1;
}

int voice_set_nr_level(const struct settings *s)
{
    int l = s->vs_nr_level;

    return l >= 1 && l <= 16 ? l - 1 : VOICE_NR_LEVEL_DEF;
}

int voice_set_next_nr_level(int l)
{
    return l >= 15 || l < 0 ? 0 : l + 1;
}

int voice_set_monitor(const struct settings *s)
{
    return s->vs_monitor == 1;
}

int voice_set_monitor_level(const struct settings *s)
{
    if (!s->multi_saved)
        return 50;
    return s->monitor > 100 ? 100 : s->monitor;
}

int voice_set_dpmr_chan(const struct settings *s)
{
    return s->dpmr_chan >= 1 && s->dpmr_chan <= VOICE_DPMR_CHANS ? s->dpmr_chan : 0;
}

void voice_set_dpmr(struct settings *s, int voice_on, int invert, int chan)
{
    s->dpmr_voice_off = voice_on ? 0 : 1;
    s->dpmr_invert = invert ? 1 : 0;
    s->dpmr_chan = (uint8_t)(chan >= 1 && chan <= VOICE_DPMR_CHANS ? chan : 0);
}
