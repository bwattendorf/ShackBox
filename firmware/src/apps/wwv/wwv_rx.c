/* WWV.BIN's work: see wwv_rx.h */
#include "wwv_rx.h"

#define BLK 256                         /* samples pushed to the decoder at a time */
#define KEEP (WWV_RING / 2)             /* fallen behind: this much kept */

static int16_t ring[WWV_RING];
static volatile uint32_t ring_w;        /* samples written (the radio task's) */
static uint32_t ring_r;                 /* samples read (the gui task's) */
static struct wwv_rx_status st;         /* written by the gui task (the pump), read for display */

void wwv_rx_sample(int16_t s)
{
    if (!st.running)
        return;
    ring[ring_w % WWV_RING] = s;
    __asm__ volatile("" ::: "memory");  /* the sample in place before the count */
    ring_w++;
}

static void forget(void)
{
    ring_r = ring_w;                    /* from now: nothing heard before */
    st.have = 0;
    st.live = 0;
    st.ref_ms = 0;
    st.last_ms = 0;
    st.frames = 0;
    st.pushed = 0;
    st.lost = 0;
    st.state = 0;
}

int wwv_rx_start(int rate_hz)
{
    st.rate = rate_hz;
    st.bad = sbx_wwv_rx_start(rate_hz) != 0;
    st.running = !st.bad;
    forget();
    return st.bad ? -1 : 0;
}

void wwv_rx_stop(void)
{
    sbx_wwv_rx_stop();
    st.running = 0;
    st.state = 0;
}

void wwv_rx_reset(void)
{
    if (!st.running)
        return;
    sbx_wwv_rx_start(st.rate);           /* forget everything decoded so far */
    forget();
}

void wwv_rx_pump(uint32_t now_ms)
{
    static int16_t blk[BLK];
    struct sbx_wwv_time t;
    uint32_t w;
    int n = 0;

    if (!st.running)
        return;
    w = ring_w;
    if (w - ring_r > WWV_RING - BLK * 2) {      /* fallen behind: the oldest gone */
        st.lost += w - ring_r - KEEP;
        ring_r = w - KEEP;
    }
    while (ring_r != w) {
        blk[n++] = ring[ring_r++ % WWV_RING];
        st.pushed++;
        if (n == BLK) {
            sbx_wwv_rx_push(blk, n);
            n = 0;
        }
    }
    if (n)
        sbx_wwv_rx_push(blk, n);
    while (sbx_wwv_take(&t) == 1) {
        st.last = t;
        st.have = 1;
        st.last_ms = now_ms;
        if (t.agree >= 2) {             /* trusted: hold the top-of-minute instant */
            st.live = 1;
            st.ref_ms = now_ms - (t.since_ref_ms < now_ms ? t.since_ref_ms : now_ms);
        }
    }
    st.state = sbx_wwv_rx_state();
    st.frames = (uint32_t)sbx_wwv_frames();
}

void wwv_rx_status(struct wwv_rx_status *out)
{
    *out = st;
}
