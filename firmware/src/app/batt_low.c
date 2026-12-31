/* The low battery's thresholds: see batt_low.h */
#include "batt_low.h"

enum batt_event batt_low_step(struct batt_low *b, int mv, int transmitting)
{
    if (!b || b->off)
        return BATT_NONE;               /* switching off already */
    if (transmitting)
        return BATT_NONE;               /* the sag under the PA's load: not counted */
    if (mv < BATT_SANE_MV) {            /* none, or not a reading: the counts start again */
        b->low_n = b->off_n = 0;
        return BATT_NONE;
    }
    b->off_n = mv <= BATT_OFF_MV ? b->off_n + 1 : 0;
    if (b->off_n >= BATT_SECONDS) {
        b->off = 1;
        return BATT_OFF;
    }
    if (mv <= BATT_LOW_MV) {
        if (b->low_n < BATT_SECONDS)
            b->low_n++;
        if (b->low_n >= BATT_SECONDS && !b->warned) {
            b->warned = 1;
            return BATT_WARN;
        }
        return BATT_NONE;
    }
    b->low_n = 0;
    if (b->warned && mv >= BATT_CLEAR_MV) {
        b->warned = 0;
        return BATT_CLEAR;
    }
    return BATT_NONE;
}

int batt_note_step(struct batt_note *b, int percent, int fed, int transmitting)
{
    if (percent > 20)
        b->warned = 0;
    if (percent < 0 || percent > 15 || fed) {
        b->n = 0;
        return 0;
    }
    if (transmitting) {
        b->n = 0;
        return 0;
    }
    if (b->n < BATT_NOTE_N)
        b->n++;
    if (b->n < BATT_NOTE_N)
        return 0;
    if (percent <= 5 && b->warned != 5)
        return b->warned = 5;
    if (percent > 5 && !b->warned)
        return b->warned = 15;
    return 0;
}
