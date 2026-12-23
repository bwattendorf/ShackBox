/*
 * A busy wait on a hardware condition with a time limit, that a task
 * switch cannot turn into a false timeout.
 *
 * The old waits read the clock after the condition: while (!cond) if
 * (ticks() - t0 > limit) return 0. A task of higher priority that runs
 * between the two (the gui task's lcd_on() at start: a 50 ms busy wait and
 * the sub-CPU's reset) leaves the clock past the limit when the waiting
 * task comes back, and the wait says "timed out" though the condition had
 * long come true. That stopped the FPGA's load from the radio's flash
 * ("RSPI transfer timed out", the DSP not started) on 2 of 7 starts on the
 * radio, 2026-12-23 (issue #91). Here, when the time is up, the condition
 * is looked at once more: only a condition still false is a timeout.
 *
 * SPIN_UNTIL(cond, limit, now): 1 if @cond came true, 0 if @limit (in the
 * clock's units) passed with it still false. @now reads the clock (an
 * expression, read again each time). @cond is read as often as the loop
 * runs, and once more at the end.
 */
#ifndef SPIN_WAIT_H
#define SPIN_WAIT_H

#include <stdint.h>

#define SPIN_UNTIL(cond, limit, now) __extension__({                    \
        uint32_t spin_t0_ = (now), spin_lim_ = (limit);                 \
        int spin_ok_ = 1;                                               \
        while (!(cond)) {                                               \
            if ((uint32_t)((now) - spin_t0_) > spin_lim_) {             \
                spin_ok_ = !!(cond);    /* the last look decides */     \
                break;                                                  \
            }                                                           \
        }                                                               \
        spin_ok_;                                                       \
    })

#endif
