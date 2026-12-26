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

/* A line that comes and goes with a link (a Bluetooth headset's PTT):
 * pressed only once it was seen let go since that link came up, so a button
 * held while the headset connects, or connects again, is no press and no
 * touch. @live: the headset is connected; @link: another number at each
 * connect. The headset tells its button's presses and releases, not how it
 * stands: a button held through the connect may be told as a press a moment
 * after it. So for @settle (@now's units) after the connect nothing counts,
 * and then the line must read let go PTT_FRESH_POLLS times in a row. Else 0. */
#define PTT_FRESH_POLLS 3
#define PTT_LINK_SETTLE_MS 2000

struct ptt_link {
    int live;
    uint32_t link, since;
    int open;                           /* polls let go in a row, PTT_FRESH_POLLS at most */
};

static inline int ptt_line_fresh(struct ptt_link *p, int live, uint32_t link, int v, uint32_t now, uint32_t settle)
{
    if (!live || !p->live || link != p->link) {
        p->live = live != 0;
        p->link = link;
        p->since = now;
        p->open = 0;
        return 0;
    }
    if (p->open >= PTT_FRESH_POLLS)
        return v != 0;
    if (v || now - p->since < settle)
        p->open = 0;
    else
        p->open++;
    return 0;
}

#endif
