/* The station page's live line: see station_live.h */
#include "lib.h"
#include "radio.h"
#include "station_live.h"

static void put32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        p[i] = (uint8_t)(v >> 8 * i);
}

/* @v held to 0..@max */
static uint32_t held(int v, int max)
{
    return (uint32_t)(v < 0 ? 0 : v > max ? max : v);
}

static void put16(uint8_t *p, int v)
{
    uint32_t u = held(v, 0xFFFF);

    p[0] = (uint8_t)u;
    p[1] = (uint8_t)(u >> 8);
}

void station_frame(const struct station_now *n, const uint8_t *bins, uint8_t *out)
{
    uint32_t c = n->centre ? n->centre : n->hz, half = (uint32_t)(n->span_khz > 0 ? n->span_khz : 0) * 500;
    int s = n->smeter < -128 ? -128 : n->smeter > 127 ? 127 : n->smeter;

    memcpy(out, "SBX\2", 4);
    put32(out + 4, n->hz);
    put32(out + 8, c > half ? c - half : 0);
    put32(out + 12, c + half);
    out[16] = (uint8_t)n->sweeps;
    out[17] = (uint8_t)(n->sweeps >> 8);
    out[18] = (uint8_t)n->mode;
    out[19] = (uint8_t)((!!n->tx) | (!!n->smeter_ok) << 1 | (!!n->power) << 2 | (!!n->charging) << 3);
    out[20] = (uint8_t)(int8_t)(n->smeter_ok ? s : 0);
    out[21] = n->battery < 0 || n->battery > 100 ? 255 : (uint8_t)n->battery;
    out[22] = (uint8_t)STATION_BINS;
    out[23] = (uint8_t)(STATION_BINS >> 8);
    put16(out + 24, n->tx ? n->po_mw : 0);
    out[26] = (uint8_t)held(n->tx ? n->swr_x10 : 0, 255);
    out[27] = (uint8_t)held(n->temp, 3);
    put16(out + 28, n->vd_mv);
    put16(out + 30, n->tx ? n->id_ma : 0);
    put16(out + 32, n->batt_ma);
    out[34] = (uint8_t)held(n->rf_pct, 100);
    out[35] = (uint8_t)held(n->max_pct, 100);
    out[36] = (uint8_t)held(n->tx ? n->alc_pct : 0, 100);
    out[37] = !!n->tx_on;
    out[38] = out[39] = 0;
    if (half)
        memcpy(out + STATION_HEAD, bins, STATION_BINS);
    else
        memset(out + STATION_HEAD, 0, STATION_BINS);
}

int station_mode(const char *name)
{
    static const struct { const char *name; int mode; } m[] = {
        { "LSB", RADIO_LSB }, { "USB", RADIO_USB }, { "CW", RADIO_CW }, { "AM", RADIO_AM }, { "FM", RADIO_FM },
    };

    for (unsigned i = 0; i < sizeof m / sizeof m[0]; i++)
        if (!strcmp(name, m[i].name))
            return m[i].mode;
    return -1;
}

int station_span_ok(int khz)
{
    static const int spans[] = { 5, 10, 20, 50, 100, 200, 500, 1000 };     /* radio_ui.c's */

    for (unsigned i = 0; i < sizeof spans / sizeof spans[0]; i++)
        if (khz == spans[i])
            return 1;
    return 0;
}
