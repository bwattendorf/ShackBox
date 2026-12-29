/* The FILTER page's settings: see rx_filter.h */
#include "radio.h"
#include "rx_dsp.h"
#include "rx_filter.h"
#include "settings.h"

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static int width_of(int code)
{
    return code == 1 ? RXF_NAR : code == 2 ? RXF_WIDE : RXF_MID;
}

static int code_of(int width)
{
    return width == RXF_NAR ? 1 : width == RXF_WIDE ? 2 : 0;
}

static int tone_of(int nibble)
{
    return nibble >= 1 && nibble <= 11 ? nibble - 6 : 0;
}

void rx_filter_get(const struct settings *s, struct rx_filter *f)
{
    int fl = s->rxf_flags & 0xC0 ? 0 : s->rxf_flags, hz = s->rxf_notch * RXF_HZ_STEP;

    f->notch = !!(fl & RXF_F_NOTCH);
    f->notch_w = width_of((fl & RXF_F_NWIDTH) >> 1);
    f->notch_hz = hz >= RXF_HZ_MIN && hz <= RXF_HZ_MAX ? hz : RXF_HZ_DEF;
    f->peak = !!(fl & RXF_F_PEAK);
    f->peak_w = width_of((fl & RXF_F_PWIDTH) >> 4);
    f->bass = tone_of(s->rxf_tone >> 4);
    f->treble = tone_of(s->rxf_tone & 15);
}

void rx_filter_put(struct settings *s, const struct rx_filter *f)
{
    s->rxf_notch = (uint8_t)(clamp(f->notch_hz, RXF_HZ_MIN, RXF_HZ_MAX) / RXF_HZ_STEP);
    s->rxf_flags = (uint8_t)((f->notch ? RXF_F_NOTCH : 0) | code_of(f->notch_w) << 1 |
                             (f->peak ? RXF_F_PEAK : 0) | code_of(f->peak_w) << 4);
    s->rxf_tone = (uint8_t)((clamp(f->bass, -RXF_TONE_MAX, RXF_TONE_MAX) + 6) << 4 |
                            (clamp(f->treble, -RXF_TONE_MAX, RXF_TONE_MAX) + 6));
}

int rx_filter_next_width(int w)
{
    return w == RXF_MID ? RXF_NAR : w == RXF_NAR ? RXF_WIDE : RXF_MID;
}

int rx_filter_peak_ok(int mode)
{
    return mode == RADIO_CW || mode == RADIO_CWR;
}

int rx_filter_notch_ok(int mode)
{
    return mode == RADIO_LSB || mode == RADIO_USB || mode == RADIO_AM || rx_filter_peak_ok(mode);
}

void rx_filter_want(const struct settings *s)
{
    struct rx_filter f;

    rx_filter_get(s, &f);
    rx_dsp_notch = rx_dsp_notch_word(f.notch, f.notch_hz, f.notch_w);
    rx_dsp_peak = rx_dsp_peak_word(f.peak, f.peak_w);
    rx_dsp_tone = rx_dsp_tone_word(f.bass, f.treble);
}
