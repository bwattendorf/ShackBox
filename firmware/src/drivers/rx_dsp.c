/* The SHARC's receive options' words: see rx_dsp.h */
#include "rx_dsp.h"

volatile int rx_dsp_deemph50 = -1;
volatile uint32_t rx_dsp_nb;
volatile uint32_t rx_dsp_nr;
volatile uint32_t rx_dsp_tpf;
volatile uint32_t rx_dsp_mon;
volatile uint32_t rx_dsp_notch, rx_dsp_peak, rx_dsp_tone;

uint32_t rx_dsp_deemph_word(int us50)
{
    return RX_DSP_WORD << 24 | RX_DSP_DEEMPH << 16 | (us50 ? 1u : 0u);
}

static uint32_t clip(int v, int lo, int hi)
{
    return (uint32_t)(v < lo ? lo : v > hi ? hi : v);
}

/* stock's bytes, as its screen shows them (docs/ic705/DSP.md): LEVEL
 * 50..53 % were 80 83 85 88, the % x 255 / 100 rounded up; WIDTH 48..53
 * were 7A 7C 7F 81 84 86, close to the width x 255 / 100 rounded down */
uint32_t rx_dsp_nb_word(int level_pct, int width, int depth)
{
    uint32_t ll = (clip(level_pct, 0, 100) * 255u + 99u) / 100u;
    uint32_t ww = clip(width, 0, 100) * 255u / 100u;
    uint32_t dd = clip(depth, 1, 10) - 1u;

    return RX_DSP_NB_WORD << 24 | dd << 16 | ww << 8 | ll;
}

uint32_t rx_dsp_nr_word(int level)
{
    return RX_DSP_NR_WORD << 24 | clip(level, 0, 15);
}

uint32_t rx_dsp_tpf_word(int on, int shift_hz)
{
    return RX_DSP_WORD << 24 | RX_DSP_TPF << 16 | (on ? 0x8000u : 0u) | clip(shift_hz, 0, 0xFFF);
}

uint32_t rx_dsp_mon_word(int on, int level_pct)
{
    return RX_DSP_WORD << 24 | RX_DSP_MON << 16 | (on ? 0x8000u : 0u) | clip(level_pct, 0, 100);
}

uint32_t rx_dsp_notch_word(int on, int hz, int width)
{
    return RX_DSP_WORD << 24 | RX_DSP_NOTCH << 16 | (on ? 0x8000u : 0u) |
           (width >= 0 && width <= 2 ? (uint32_t)width : 1u) << 12 | clip(hz, 100, 3500);
}

uint32_t rx_dsp_peak_word(int on, int width)
{
    return RX_DSP_WORD << 24 | RX_DSP_PEAK << 16 | (on ? 0x8000u : 0u) |
           (width >= 0 && width <= 2 ? (uint32_t)width : 1u) << 12;
}

uint32_t rx_dsp_tone_word(int bass, int treble)
{
    return RX_DSP_WORD << 24 | RX_DSP_TONE << 16 | (clip(bass, -5, 5) & 0xFFu) << 8 | (clip(treble, -5, 5) & 0xFFu);
}

int rx_dsp_words(const struct rx_dsp *want, struct rx_dsp *sent, int resend, uint32_t *out)
{
    int n = 0;

    if (want->deemph50 >= 0 && (resend || want->deemph50 != sent->deemph50)) {
        out[n++] = rx_dsp_deemph_word(want->deemph50);
        sent->deemph50 = want->deemph50;
    }
    if (want->nb && (resend || want->nb != sent->nb)) {
        out[n++] = want->nb;
        sent->nb = want->nb;
    }
    if (want->nr && (resend || want->nr != sent->nr)) {
        out[n++] = want->nr;
        sent->nr = want->nr;
    }
    if (want->tpf && (resend || want->tpf != sent->tpf)) {
        out[n++] = want->tpf;
        sent->tpf = want->tpf;
    }
    if (want->mon && (resend || want->mon != sent->mon)) {
        out[n++] = want->mon;
        sent->mon = want->mon;
    }
    if (want->notch && (resend || want->notch != sent->notch)) {
        out[n++] = want->notch;
        sent->notch = want->notch;
    }
    if (want->peak && (resend || want->peak != sent->peak)) {
        out[n++] = want->peak;
        sent->peak = want->peak;
    }
    if (want->tone && (resend || want->tone != sent->tone)) {
        out[n++] = want->tone;
        sent->tone = want->tone;
    }
    return n;
}
