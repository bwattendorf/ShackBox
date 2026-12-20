/* The METER and SWR pages' arithmetic: see meters.h */
#include "lib.h"
#include "meters.h"

static int clamp(int p)
{
    return p < 0 ? 0 : p > METERS_FULL ? METERS_FULL : p;
}

/* S1..S9 over 0..550, then +20 at 750, +40 900, +60 1000 (ui/meter.c) */
int meters_s_pos(int db)
{
    if (db == METERS_S_NONE)
        return -1;
    if (db <= -48)
        return 0;
    if (db <= 0)
        return (db + 48) * 550 / 48;
    if (db <= 20)
        return 550 + db * 10;
    if (db <= 40)
        return 750 + (db - 20) * 150 / 20;
    return clamp(900 + (db - 40) * 100 / 20);
}

int meters_po_pos(int mw)
{
    return mw < 0 ? -1 : clamp(mw / 10);
}

/* stock's SWR scale [FW 0x20302D80], as ui/meter.c draws it: 1.5 at a
 * fifth, 2 at a third, 3 at half, 5 at 0.8, infinity at the end */
int meters_swr_pos(int g)
{
    static const int gs[10] = { 0, 204, 341, 438, 511, 613, 682, 837, 925, 1023 };
    static const int pos[10] = { 0, 200, 333, 433, 500, 658, 805, 948, 1000, 1000 };
    int i;

    if (g < 0)
        return -1;
    if (g >= 1023)
        return METERS_FULL;
    for (i = 0; i < 8 && g > gs[i + 1]; i++)
        ;
    return pos[i] + (pos[i + 1] - pos[i]) * (g - gs[i]) / (gs[i + 1] - gs[i]);
}

int meters_pct_pos(int pct)
{
    return pct < 0 ? -1 : clamp(pct * 10);
}

int meters_vd_pos(int mv)
{
    return mv < 0 ? -1 : clamp((mv - 5000) / 10);
}

int meters_amp_pos(int ma)
{
    return ma < 0 ? -1 : clamp(ma / 4);
}

/* radio_smeter_db: -54 S0 .. 0 S9, 6 dB an S unit, then dB over S9 */
const char *meters_s_text(char *out, int size, int db)
{
    if (db == METERS_S_NONE)
        format(out, size, "--");
    else if (db <= 0)
        format(out, size, "S%d", db <= -54 ? 0 : (db + 54) / 6);
    else
        format(out, size, "S9+%d", db);
    return out;
}

const char *meters_milli_text(char *out, int size, int milli, int decimals, const char *unit)
{
    if (milli < 0) {
        format(out, size, "--");
    } else if (decimals == 1) {
        milli = (milli + 50) / 100;     /* tenths, rounded */
        format(out, size, "%d.%d %s", milli / 10, milli % 10, unit);
    } else {
        milli = (milli + 5) / 10;       /* hundredths */
        format(out, size, "%d.%02d %s", milli / 100, milli % 100, unit);
    }
    return out;
}

const char *meters_swr_text(char *out, int size, int swr_x10)
{
    if (swr_x10 < 0)
        format(out, size, "--");
    else if (swr_x10 >= 100)
        format(out, size, ">9.9");      /* radio_tx_swr_x10: 999 a total reflection */
    else
        format(out, size, "%d.%d", swr_x10 / 10, swr_x10 % 10);
    return out;
}

const char *meters_pct_text(char *out, int size, int pct)
{
    if (pct < 0)
        format(out, size, "--");
    else
        format(out, size, "%d%%", pct);
    return out;
}

void meters_peak_reset(struct meters_peak *p)
{
    p->pos = -1;
    p->at = 0;
}

int meters_peak_feed(struct meters_peak *p, int pos, uint32_t now_ms)
{
    uint32_t since;
    int shown;

    if (pos >= 0 && (p->pos < 0 || pos >= p->pos)) {
        p->pos = pos;
        p->at = now_ms;
        return pos;
    }
    if (p->pos < 0)
        return -1;
    since = now_ms - p->at;
    shown = p->pos;
    if (since > METERS_HOLD_MS) {
        uint32_t fall = (since - METERS_HOLD_MS) / METERS_FALL_MS;

        shown = fall >= (uint32_t)p->pos ? 0 : p->pos - (int)fall;
    }
    if (shown <= (pos < 0 ? 0 : pos)) {   /* down to the reading: it is the peak again */
        p->pos = pos;
        p->at = now_ms;
        return pos;
    }
    return shown;
}

enum meters_last meters_last(int on, uint32_t hz, int forl, int gamma)
{
    if (on)
        return METERS_LAST_LIVE;
    if (!hz)
        return METERS_LAST_NONE;
    if (gamma < 0)
        return METERS_LAST_NOCAL;
    if (forl <= METERS_FORL_MIN)
        return METERS_LAST_LOW;
    return METERS_LAST_OK;
}

int meters_graph_x(uint32_t hz, uint32_t lo, uint32_t hi, int w)
{
    uint32_t span = (hi - lo) / 1000;   /* kHz: the product fits 32 bits */

    if (hi <= lo || hz < lo || hz > hi || w <= 0 || !span)
        return -1;
    return (int)((hz - lo) / 1000 * (uint32_t)w / span);
}

void meters_stat_reset(struct meters_stat *s)
{
    s->n = 0;
    s->min = s->max = -1;
    s->sum = 0;
}

void meters_stat_feed(struct meters_stat *s, int v)
{
    if (v < 0)
        return;
    if (!s->n || v < s->min)
        s->min = v;
    if (!s->n || v > s->max)
        s->max = v;
    s->sum += v;
    s->n++;
}

int meters_stat_avg(const struct meters_stat *s)
{
    if (s->n <= 0)
        return -1;
    return (int)((s->sum + s->n / 2) / s->n);
}
