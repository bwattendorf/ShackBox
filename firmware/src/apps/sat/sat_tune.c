/* TRACK's tuning: see sat_tune.h */
#include <string.h>
#include "sat_tune.h"

void sat_tune_start(struct sat_tune *t)
{
    memset(t, 0, sizeof *t);
}

static int32_t held(int64_t hz)
{
    return (int32_t)(hz > SAT_TUNE_MAX ? SAT_TUNE_MAX : hz < -SAT_TUNE_MAX ? -SAT_TUNE_MAX : hz);
}

void sat_tune_turn(struct sat_tune *t, int32_t hz)
{
    t->offset = held((int64_t)t->offset + hz);
}

static int ours(const struct sat_tune *t, uint32_t hz)
{
    for (int i = 0; i < SAT_TUNE_KEEP; i++) {
        int64_t d = (int64_t)hz - t->asked[i];

        if (t->asked[i] && d >= -SAT_TUNE_NEAR && d <= SAT_TUNE_NEAR)
            return 1;
    }
    return 0;
}

uint32_t sat_tune_step(struct sat_tune *t, int64_t want_hz, uint32_t radio_hz, int fm)
{
    int64_t target, d, step = fm ? SAT_TUNE_FM_STEP : SAT_TUNE_SSB_STEP;

    /* moved, and not to one of ours: the operator's dial */
    if (radio_hz && t->asked[0] && radio_hz != t->seen && !ours(t, radio_hz))
        t->offset += (int32_t)((int64_t)radio_hz - t->asked[0]);
    if (radio_hz)
        t->seen = radio_hz;
    target = want_hz + t->offset;
    if (fm)                             /* on the 100 Hz: the display steadier */
        target = (target + step / 2) / step * step;
    if (target <= 0 || target > 0xFFFFFFFFll)
        return 0;
    d = target - (int64_t)(t->asked[0] ? t->asked[0] : radio_hz);  /* the radio may lag ours */
    if (t->asked[0] && d > -step && d < step)
        return 0;
    memmove(&t->asked[1], &t->asked[0], (SAT_TUNE_KEEP - 1) * sizeof t->asked[0]);
    t->asked[0] = (uint32_t)target;
    return (uint32_t)target;
}
