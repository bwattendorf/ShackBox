/* Where a key-up transmits: see txfreq.h. No hardware here; radio.c keys. */
#include <stdint.h>
#include "txfreq.h"
#include "radio.h"
#include "settings.h"
#include "tx_guard.h"

static volatile int dtx_on, split_on;
static volatile uint32_t split_hz;

void txfreq_set_dtx(int on)
{
    dtx_on = on != 0;
}

int txfreq_dtx(void)
{
    return dtx_on;
}

void txfreq_set_split(int on)
{
    split_on = on != 0;
}

int txfreq_split(void)
{
    return split_on;
}

int txfreq_set_split_hz(uint32_t hz)
{
    if (hz == 0 || hz > TXF_SPLIT_HZ_MAX)
        return -1;
    split_hz = hz;
    return 0;
}

uint32_t txfreq_split_hz(void)
{
    return split_hz;
}

/* @a and @b in one allocation of the region's plan */
static int same_band(uint32_t a, uint32_t b)
{
    int i = tx_guard_band_of(a, a);

    return i >= 0 && i == tx_guard_band_of(b, b);
}

void txfreq_split_from(uint32_t shown)
{
    if (!split_hz || !same_band(shown, split_hz))
        txfreq_set_split_hz(shown);
}

int txfreq_src_ok(int src)
{
    switch (src) {
    case TXG_SRC_MIC: case TXG_SRC_BT: case TXG_SRC_ASKED: case TXG_SRC_KEY:
    case TXG_SRC_VOX:                   /* VOX (#118): the operator's speech, as the mic PTT */
    case TXG_SRC_WEB: case TXG_SRC_CW: case TXG_SRC_VMEM: case TXG_SRC_DTMF: case TXG_SRC_DVMEM:
    case TXG_SRC_RTTY: case TXG_SRC_PSK: case TXG_SRC_HELL: case TXG_SRC_FELD: case TXG_SRC_OLIVIA:
    case TXG_SRC_SSTV: case TXG_SRC_FT8: case TXG_SRC_FT4: case TXG_SRC_JT65: case TXG_SRC_USBAUDIO:
    case TXG_SRC_JS8:                   /* JS8's frames: the operator's message, as FT8's */
        return 1;
    default:                            /* unattended, or not known: on the frequency shown */
        return 0;
    }
}

static const char *const why_text[TXF_N] = {
    [TXF_OK] = "ok",
    [TXF_WRAP] = "dTX/SPLIT: TX frequency out of range",
    [TXF_SPLIT_UNSET] = "SPLIT: no TX frequency set",
    [TXF_SPLIT_BAND] = "SPLIT: TX frequency in another band",
};

const char *txfreq_why_text(int why)
{
    return why >= 0 && why < TXF_N ? why_text[why] : "?";
}

int txfreq_plan(int src, int mode, uint32_t shown, uint32_t base, int dtx, uint32_t *tx)
{
    uint32_t hz = base;
    int sp = split_on, dt = dtx_on;

    *tx = base;
    if (!txfreq_src_ok(src) || mode == RADIO_WFM)
        return TXF_OK;
    if (sp) {
        uint32_t s = split_hz;

        if (!s)
            return TXF_SPLIT_UNSET;
        if (!same_band(shown, s))       /* no cross-band split */
            return TXF_SPLIT_BAND;
        hz = s;
    }
    if (dt) {
        if (dtx > TXF_DTX_MAX)
            dtx = TXF_DTX_MAX;
        if (dtx < -TXF_DTX_MAX)
            dtx = -TXF_DTX_MAX;
        if (dtx < 0 && hz < (uint32_t)-dtx)
            return TXF_WRAP;
        if (dtx > 0 && hz > 0xFFFFFFFFu - (uint32_t)dtx)
            return TXF_WRAP;
        hz = (uint32_t)((int64_t)hz + dtx);
    }
    *tx = hz;
    return TXF_OK;
}

void txfreq_load(const struct settings *s)
{
    uint32_t hz = s->split_hz;

    dtx_on = s->dtx_on == TXF_SAVED_ON;
    split_on = s->split_on == TXF_SAVED_ON;
    split_hz = hz && hz <= TXF_SPLIT_HZ_MAX ? hz : 0;
}

void txfreq_store(struct settings *s)
{
    s->dtx_on = dtx_on ? TXF_SAVED_ON : 0;
    s->split_on = split_on ? TXF_SAVED_ON : 0;
    s->split_hz = split_hz;
}

void txfreq_init(void)
{
    dtx_on = split_on = 0;
    split_hz = 0;
}
