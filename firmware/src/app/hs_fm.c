/* The hotspot's FM side: see hs_fm.h */
#include "lib.h"
#include "hs_relay.h"
#include "hs_fm.h"

int hs_fm_why(const struct hs_fm_in *in)
{
    if (!in->on)
        return HFM_OFF;
    if (!in->link)
        return HFM_LINK_OFF;
    if (in->rf_auto)
        return HFM_AUTO;
    if (!in->set_hz)
        return HFM_NO_FREQ;
    if (!in->fm)
        return HFM_NOT_FM;
    if (in->hz != in->set_hz)
        return HFM_OFF_FREQ;
    if (in->tx_hz != in->hz)
        return HFM_DUPLEX;
    if (!in->tone_sql)
        return HFM_NO_TONE;
    if (in->voip)
        return HFM_VOIP;
    if (in->keyed)
        return HFM_KEYED;
    return HFM_OK;
}

const char *hs_fm_why_text(int why)
{
    static const char *const t[HFM_N] = {
        [HFM_OK] = "ready", [HFM_OFF] = "off", [HFM_LINK_OFF] = "LINK is off", [HFM_AUTO] = "set RF MODE to FIXED",
        [HFM_NOT_FM] = "the radio is not in FM", [HFM_NO_FREQ] = "no FREQ (SETUP, first page)",
        [HFM_OFF_FREQ] = "the radio is not on FREQ", [HFM_DUPLEX] = "a shift or split is on: simplex only",
        [HFM_NO_TONE] = "set the tone squelch (TSQL or DTCS)", [HFM_VOIP] = "AllStarLink or EchoLink is on",
        [HFM_KEYED] = "transmitting",
    };

    return why >= 0 && why < HFM_N ? t[why] : "?";
}

void hs_fm_init(struct hs_fm *h)
{
    memset(h, 0, sizeof *h);
}

void hs_fm_sample(struct hs_fm *h, int16_t s)
{
    uint32_t w = h->wr;

    h->x[w % HS_FM_RING] = s;
    __asm__ volatile("" ::: "memory");  /* the sample before the index */
    h->wr = w + 1;
}

/* 16 kHz: a 4th-order Butterworth high-pass at 300 Hz (the CTCSS tone or DCS
 * code: 52 dB down at 67 Hz, 7 dB at 254.1), a 6th-order low-pass at 3.4 kHz
 * (25 dB down at 4.6 kHz, which lands on 3.4 at 8 kHz) */
static const float bq[5][5] = {
    { 0.898920135f, -1.797840270f, 0.898920135f, -1.791587697f, 0.804092844f },
    { 0.953639875f, -1.907279751f, 0.953639875f, -1.900646566f, 0.913912936f },
    { 0.197643338f, 0.395286677f, 0.197643338f, -0.240759987f, 0.031333341f },
    { 0.227117964f, 0.454235928f, 0.227117964f, -0.276664614f, 0.185136469f },
    { 0.306213281f, 0.612426561f, 0.306213281f, -0.373014876f, 0.597867999f },
};

static float filter(struct hs_fm *h, float x)
{
    for (int i = 0; i < 5; i++) {
        const float *c = bq[i];
        float y = c[0] * x + h->z[i][0];

        h->z[i][0] = c[1] * x - c[3] * y + h->z[i][1];
        h->z[i][1] = c[2] * x - c[4] * y;
        x = y;
    }
    return x;
}

static void over(struct hs_fm *h, int state, hs_fm_put_fn put, void *arg)
{
    put(arg, HSE_END, 0, 0, 0, 0, 0);
    h->state = (uint8_t)state;
}

void hs_fm_run(struct hs_fm *h, int ok, int open, uint32_t now_ms, hs_fm_put_fn put, void *arg)
{
    if (!ok) {
        if (h->state == HFS_TALK)
            over(h, HFS_IDLE, put, arg);
        h->state = HFS_IDLE;
        h->from = h->wr;
        return;
    }
    if (open)
        h->open_ms = now_ms;
    switch (h->state) {
    case HFS_IDLE:
        if (open) {
            h->state = HFS_OPENING;
            h->begin_ms = now_ms;
        }
        return;
    case HFS_OPENING:
        if (!open) {
            h->state = HFS_IDLE;
            return;
        }
        if (now_ms - h->begin_ms < HS_FM_OPEN_MS)
            return;
        h->rd = h->wr - h->from < HS_FM_PRE ? h->from : h->wr - HS_FM_PRE;
        h->n = 0;
        memset(h->z, 0, sizeof h->z);
        h->begin_ms = h->sound_ms = now_ms;
        h->calls++;
        h->state = HFS_TALK;
        put(arg, HSE_BEGIN, HS_CALL_FM, 0, 0, 0, 0);
        break;
    case HFS_LONG:                      /* too long: nothing until the handheld lets go */
        if (!open && now_ms - h->open_ms >= HS_FM_HANG_MS)
            h->state = HFS_IDLE;
        return;
    }
    if (h->wr - h->rd > HS_FM_RING - 320) {     /* this task was held up: the oldest are gone */
        uint32_t to = h->wr - HS_FM_PRE;

        h->lost += to - h->rd;
        h->rd = to;
    }
    /* two frames a pass at most: the start's store is worked off, and the
       other work of the task gets its turn */
    for (int k = 0; k < 2 && h->wr - h->rd >= 2; ) {
        float y;
        int v;

        filter(h, open ? (float)h->x[h->rd % HS_FM_RING] : 0);  /* (closed: no squelch tail) */
        y = filter(h, open ? (float)h->x[(h->rd + 1) % HS_FM_RING] : 0);
        h->rd += 2;
        v = (int)y;
        h->f[h->n++] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        if (h->n < HS_FM_N)
            continue;
        h->n = 0;
        h->frames++;
        h->sound_ms = now_ms;
        put(arg, HSE_FRAME, HSC_PCM, 0, 0, (const uint8_t *)h->f, (int)sizeof h->f);
        k++;
    }
    if (now_ms - h->begin_ms >= HS_FM_TALK_MS) {
        h->too_long++;
        over(h, HFS_LONG, put, arg);
    } else if (now_ms - h->open_ms >= HS_FM_HANG_MS || now_ms - h->sound_ms >= HS_FM_DRY_MS) {
        over(h, HFS_IDLE, put, arg);
    }
}
