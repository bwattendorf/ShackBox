/* The call alert's beep, 8 kHz (alert_tone.c): two notes, twice, under half
 * a second, for the speaker only. The voc task mixes it into the voice it
 * plays, or plays it alone (voc_cmd.c). Pure, no OS: host tested
 * (tests/test_alert_tone.c). */
#ifndef ALERT_TONE_H
#define ALERT_TONE_H

#include <stdint.h>

#define ALERT_TONE_PEAK 5000            /* beside a voice's peaks of some 10000 */
#define ALERT_TONE_N    3520            /* its samples: 440 ms */

struct alert_tone {
    int at;                             /* the next sample, 0 .. ALERT_TONE_N; that: over */
    uint32_t phase;
};

void alert_tone_start(struct alert_tone *t);
int alert_tone_on(const struct alert_tone *t);
/* the next @n samples of it added to @pcm, held within 16 bits; past its
 * end @pcm is left as it is */
void alert_tone_add(struct alert_tone *t, int16_t *pcm, int n);

#endif
