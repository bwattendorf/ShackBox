/* TEMPLATE.BIN's work, with no screen and no radio in it, so that the PC
 * can test it (tests/test_template.c): how loud the receive audio is.
 * Replace this with your own. */
#ifndef LEVEL_H
#define LEVEL_H

#include <stdint.h>

#define LEVEL_BLOCK 1600                /* samples a reading: 100 ms at 16 kHz */
#define LEVEL_NONE  (-1000)             /* nothing heard yet */

/* the radio's task: one sample. It must be quick: no waiting, no screen */
void level_sample(int16_t s);
/* any task: the last block's level, dB under full scale (0 the loudest,
 * -96 silence); LEVEL_NONE before the first */
int level_db(void);
/* samples taken since the start */
uint32_t level_samples(void);
void level_reset(void);

#endif
