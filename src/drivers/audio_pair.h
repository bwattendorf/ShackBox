/* The receive audio's words from the DSP, as ShackBox's decoders want them
 * (ShackBox; upstream's WFM stereo, va3bpf/Open705 8898a61).
 *
 * The DSP sends the receive audio at 16 kHz as 1A words (scope_rx.h
 * SCOPE_TAG_AUDIO). In WFM stereo each 1A is the left channel and a 17
 * word (SCOPE_TAG_AUDIO_R) after it the right. The web page takes them as
 * they are (web.c, a pair each); FT8, WSPR, APRS, the recorder, USB audio
 * and the rest want one mono sample per 1A, at 16 kHz, whatever the mode:
 *
 *   - a 1A followed by its 17: one sample, (L + R) / 2;
 *   - a 1A with no 17 (mono, every mode but WFM stereo): the 1A as it
 *     is, handed on when the next 1A comes (a sample, 62.5 us, late);
 *   - a 17 with no 1A before it (lost words): nothing. A right channel
 *     is never a sample of its own, which would double the rate.
 *
 * audio_pair_left() and audio_pair_right() return 1 with the mono sample
 * in *out when there is one. The radio task's alone: no locking. */
#ifndef AUDIO_PAIR_H
#define AUDIO_PAIR_H

#include <stdint.h>

struct audio_pair {
    int16_t left;                       /* the last 1A's */
    int held;                           /* it waits for its 17 */
};

int audio_pair_left(struct audio_pair *p, int16_t s, int16_t *out);
int audio_pair_right(struct audio_pair *p, int16_t r, int16_t *out);

#endif
