/* A PTT line as drivers/radio.c reads it, made into presses: no hardware
 * here, so the host test (tests/test_tx_start.c) walks every start.
 *
 * What a line reads when the radio starts is not a press (Bruce,
 * 2026-12-26: Transmit is remembered, so a PTT held, wedged or shorted at
 * the start would key by itself). ptt_line_poll gives the line's first
 * settled state like any other; tx_guard, told of it first (tx_guard_ptt),
 * refuses one held since the start until it was let go. */
#ifndef PTT_LINE_H
#define PTT_LINE_H

#include <stdint.h>

struct ptt_line {
    int started;                        /* polled once */
    int level;                          /* as last read */
    int stable;                         /* as settled; -1 not yet since the start */
    uint32_t since;                     /* @level reads so since */
};
#define PTT_LINE_INIT { 0, 0, -1, 0 }

/* @v read at @now: 1 pressed, 0 let go, once it has read the same for
 * @settle (@now's units), the first settled state since the start too; -1
 * nothing new. ptt_line_known: is @stable known yet? */
static inline int ptt_line_poll(struct ptt_line *p, int v, uint32_t now, uint32_t settle)
{
    v = v != 0;
    if (!p->started || v != p->level) {
        p->started = 1;
        p->level = v;
        p->since = now;
    } else if (v != p->stable && now - p->since >= settle) {
        p->stable = v;
        return v;
    }
    return -1;
}

static inline int ptt_line_known(const struct ptt_line *p)
{
    return p->stable >= 0;
}

/* A line that comes and goes with its device (a Bluetooth headset's PTT):
 * @live, the device is up; pressed only once it was seen let go
 * PTT_FRESH_POLLS polls in a row since it came up. @open: the count, 0 at
 * the start, the caller's. Else 0. */
#define PTT_FRESH_POLLS 3

static inline int ptt_line_fresh(uint8_t *open, int live, int v)
{
    if (!live)
        *open = 0;
    else if (*open < PTT_FRESH_POLLS)
        *open = v ? 0 : *open + 1;
    else
        return v != 0;
    return 0;
}

#endif
