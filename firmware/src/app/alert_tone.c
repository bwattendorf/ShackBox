/* The call alert's beep: see alert_tone.h */
#include "alert_tone.h"

#define NOTE 800                        /* 100 ms: 80 of sound, 20 of silence */
#define SOUND 640
#define RISE 40                         /* 5 ms at either end: no click */
#define GAP  320                        /* between the two pairs */
#define KEY_N  280                      /* the key's: 35 ms of 1500 Hz */
#define OVER_N 960                      /* the over's: 120 ms of 1000 Hz */

/* the short ones: samples, the phase's step a sample (0: envelope's) */
static const struct {
    int n;
    uint32_t step;
} shorts[] = {
    [ALERT_TONE_KEY] = { KEY_N, 0x30000000u },
    [ALERT_TONE_OVER] = { OVER_N, 0x20000000u },
    [ALERT_TONE_PIC] = { SOUND, 0x2A000000u },          /* 80 ms of 1313 Hz */
    [ALERT_TONE_WHOLE] = { 2 * NOTE, 0 },               /* the call's first two notes */
    [ALERT_TONE_PARTS] = { 1440, 0x12000000u },         /* 180 ms of 563 Hz */
};

void alert_tone_start(struct alert_tone *t)
{
    alert_tone_start_kind(t, ALERT_TONE_CALL, 5);
}

void alert_tone_start_kind(struct alert_tone *t, int kind, int level)
{
    t->at = 0;
    t->phase = 0;
    t->kind = kind;
    t->peak = ALERT_TONE_PEAK * (level < 1 ? 1 : level > 5 ? 5 : level) / 5;
}

/* one note of @n samples: sample @i's envelope */
static int one(int i, int n)
{
    return i < RISE ? i : n - i < RISE ? n - i : RISE;
}

int alert_tone_on(const struct alert_tone *t)
{
    return t->at >= 0 && t->at < ALERT_TONE_N;
}

/* sample @i's envelope 0 .. RISE, and the note's phase step into *@step */
static int envelope(int i, uint32_t *step)
{
    int k;

    if (i >= 2 * NOTE) {
        i -= 2 * NOTE + GAP;
        if (i < 0)
            return 0;
    }
    k = i % NOTE;
    *step = i < NOTE ? 0x20000000u : 0x2A000000u;       /* 1000 and 1313 Hz of 8000 */
    if (k >= SOUND)
        return 0;
    return k < RISE ? k : SOUND - k < RISE ? SOUND - k : RISE;
}

void alert_tone_add(struct alert_tone *t, int16_t *pcm, int n)
{
    for (int i = 0; i < n && alert_tone_on(t); i++, t->at++) {
        uint32_t step = 0;
        int x, v, e;

        if (t->kind == ALERT_TONE_CALL) {
            e = envelope(t->at, &step);
        } else {
            int len = shorts[t->kind].n;

            if (t->at >= len) {         /* the short ones: over here */
                t->at = ALERT_TONE_N;
                return;
            }
            step = shorts[t->kind].step;
            e = step ? one(t->at, len) : envelope(t->at, &step);
        }

        if (!e) {
            t->phase = 0;
            continue;
        }
        t->phase += step;
        x = (int32_t)t->phase >> 16;                    /* -32768 .. 32767: a turn */
        x = (x * (32768 - (x < 0 ? -x : x))) >> 13;     /* a sine by a parabola, +-32768 */
        v = pcm[i] + (int)((int64_t)x * e * t->peak / (32768 * RISE));
        pcm[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
}
