/* The call alert's beep: see alert_tone.h */
#include "alert_tone.h"

#define NOTE 800                        /* 100 ms: 80 of sound, 20 of silence */
#define SOUND 640
#define RISE 40                         /* 5 ms at either end: no click */
#define GAP  320                        /* between the two pairs */

void alert_tone_start(struct alert_tone *t)
{
    t->at = 0;
    t->phase = 0;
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
        int e = envelope(t->at, &step), x, v;

        if (!e) {
            t->phase = 0;
            continue;
        }
        t->phase += step;
        x = (int32_t)t->phase >> 16;                    /* -32768 .. 32767: a turn */
        x = (x * (32768 - (x < 0 ? -x : x))) >> 13;     /* a sine by a parabola, +-32768 */
        v = pcm[i] + (int)((int64_t)x * e * ALERT_TONE_PEAK / (32768 * RISE));
        pcm[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
}
