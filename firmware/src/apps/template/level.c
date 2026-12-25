/* How loud the receive audio is: see level.h */
#include "level.h"

static uint32_t sum, n;                 /* the block under way: the radio's task alone */
static volatile uint32_t total;
static volatile int shown = LEVEL_NONE;

/* 10 log10(@power / 32768^2), whole dB, no floating point: 3.01 dB a
 * halving, then the part of one from the bits left */
static int db(uint32_t power)
{
    static const uint8_t part[8] = { 0, 5, 10, 14, 18, 21, 24, 27 };    /* 10 log10(1 + i/8), tenths */
    int top = 31;

    if (!power)
        return -96;
    while (!(power >> top))
        top--;
    return (301 * (top - 30) / 10 + part[top >= 3 ? power >> (top - 3) & 7 : power << (3 - top) & 7] - 5) / 10;
}

void level_sample(int16_t s)
{
    /* the block's mean square, each square divided first so that the sum fits */
    sum += (uint32_t)((int32_t)s * s) / LEVEL_BLOCK;
    total++;
    if (++n < LEVEL_BLOCK)
        return;
    shown = db(sum);
    sum = n = 0;
}

int level_db(void)
{
    return shown;
}

uint32_t level_samples(void)
{
    return total;
}

void level_reset(void)
{
    sum = n = 0;
    total = 0;
    shown = LEVEL_NONE;
}
