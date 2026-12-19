/* How busy our SHARC program's 48 kHz loop is (src/dsp/main.c load_avg and
 * load_max), as it answers DB000026 and DB000027, put in words for the
 * console's "dsp load". The decoding alone, the same on the radio and in
 * the tests (src/tests/test_dsp_load.c). */
#ifndef DSP_LOAD_H
#define DSP_LOAD_H

#include <stdint.h>

/* The core's cycles in a 48 kHz frame: 245.76 MHz (docs/ic705/DSP.md,
 * DB000067 [HW]) */
#define DSP_LOAD_FRAME 5120u
/* How long one frame may take before the audio runs dry: the loop writes
 * its outputs 7/8 of a 256-frame ring ahead of its input (src/dsp/board.h,
 * main.c wr), 224 frames */
#define DSP_LOAD_LEAD (224u * DSP_LOAD_FRAME)
/* The answers' 24-bit field: a count this big or bigger */
#define DSP_LOAD_TOP 0xFFFFFFu

enum { DSP_LOAD_AVG, DSP_LOAD_MAX };

/* The debug word that asks for @which (DSP_LOAD_AVG: DB000026, the busy
 * cycles a frame on average over the last 1600 frames; DSP_LOAD_MAX:
 * DB000027, the most one frame took since DB0001F0) */
uint32_t dsp_load_ask(int which);

/* @w a word from the DSP: @which's count if it is that answer (0x46xxxxxx,
 * 0x47xxxxxx), else -1 */
long dsp_load_answer(uint32_t w, int which);

/* @cycles as the nearest whole percent of a frame */
uint32_t dsp_load_percent(uint32_t cycles);

/* The line for the console, in @out (@max bytes, NUL-ended, cut if
 * longer): @avg and @most as dsp_load_answer() gave them (-1: no answer) */
void dsp_load_text(long avg, long most, char *out, int max);

#endif
