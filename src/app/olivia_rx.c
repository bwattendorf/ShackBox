/* Olivia receive: see olivia_rx.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "log.h"
#include "olivia_rx.h"
#include "shackbox_audio.h"
#include "shackbox_olivia.h"
#include "shackbox_rxmode.h"

#undef LOG_TAG
#define LOG_TAG "olivia"

#define FEED_MAX 4000u                  /* samples a step at most (a quarter second): the page stays quick */

const struct olivia_mode olivia_modes[OLIVIA_MODES] = {
    { 8, 250 }, { 8, 500 }, { 16, 500 }, { 32, 1000 }, { 4, 250 }, { 16, 1000 },
};

static volatile int want, want_mode, want_centre;
static volatile uint32_t want_gen;      /* each olivia_rx_on with a change */
static int held;                        /* the task's: the work area ours */
static uint32_t run_gen;                /* the task's: the receiver started for this */
static char text[OLIVIA_TEXT_N];        /* a ring, under the critical section */
static uint32_t text_w, seq;
static struct olivia_rx_status st;

void olivia_rx_on(int on, int mode_i, int centre_hz)
{
    if (mode_i < 0 || mode_i >= OLIVIA_MODES)
        mode_i = 0;
    taskENTER_CRITICAL();
    if (on && (!want || mode_i != want_mode || centre_hz != want_centre))
        want_gen++;
    want_mode = mode_i;
    want_centre = centre_hz;
    want = !!on;
    taskEXIT_CRITICAL();
}

uint32_t olivia_rx_text(char *out, int size, uint32_t since)
{
    uint32_t n, s;

    taskENTER_CRITICAL();
    s = seq;
    if (s != since && size > 0) {
        n = text_w < OLIVIA_TEXT_N ? text_w : OLIVIA_TEXT_N;
        if (n > (uint32_t)size - 1)
            n = (uint32_t)size - 1;
        for (uint32_t i = 0; i < n; i++)
            out[i] = text[(text_w - n + i) % OLIVIA_TEXT_N];
        out[n] = 0;
    }
    taskEXIT_CRITICAL();
    return s;
}

void olivia_rx_clear(void)
{
    taskENTER_CRITICAL();
    text_w = 0;
    seq++;
    taskEXIT_CRITICAL();
}

void olivia_rx_status(struct olivia_rx_status *out)
{
    taskENTER_CRITICAL();
    *out = st;
    taskEXIT_CRITICAL();
}

int olivia_rx_wanted(void)
{
    return want;
}

void olivia_rx_push(const int16_t *x, int n)
{
    sbx_olivia_rx_push(x, n);
}

/* the receiver's text to the page's ring (the oldest overwritten) */
static void take_text(void)
{
    char b[64];
    int n;

    while ((n = sbx_olivia_rx_read(b, sizeof b)) > 0) {
        taskENTER_CRITICAL();
        for (int i = 0; i < n; i++)
            if (b[i] != '\r')
                text[text_w++ % OLIVIA_TEXT_N] = b[i];
        seq++;
        taskEXIT_CRITICAL();
    }
}

void olivia_rx_step(const int16_t *ring, uint32_t ring_n, uint32_t w, uint32_t *r)
{
    int locked, q, off;

    if (!held) {
        if (sbx_rxmode_claim(SBX_RXMODE_OLIVIA)) {
            taskENTER_CRITICAL();
            st.busy = 1;
            st.on = 0;
            taskEXIT_CRITICAL();
            *r = w;                     /* nothing kept for later */
            return;
        }
        held = 1;
        run_gen = want_gen - 1;         /* started below */
    }
    if (run_gen != want_gen) {
        const struct olivia_mode *m = &olivia_modes[want_mode];
        int bad;

        run_gen = want_gen;
        bad = sbx_olivia_rx_init(m->tones, m->bw_hz, want_centre) != 0;
        if (bad)
            LOGW("the receiver refused %d/%d at %d Hz", m->tones, m->bw_hz, want_centre);
        taskENTER_CRITICAL();
        st.bad = bad;
        st.busy = 0;
        st.on = 1;
        st.locked = 0;
        taskEXIT_CRITICAL();
        *r = w;                         /* from now */
    }
    if (w - *r > ring_n / 2) {          /* fallen behind: the newest kept */
        st.lost += w - *r - ring_n / 4;
        *r = w - ring_n / 4;
    }
    for (uint32_t k = 0; *r != w && k < FEED_MAX; k++)
        sbx_audio_feed(ring[(*r)++ % ring_n]);
    take_text();
    locked = sbx_olivia_rx_locked();
    q = sbx_olivia_rx_quality();
    off = sbx_olivia_rx_offset_dhz();
    taskENTER_CRITICAL();
    st.locked = locked;
    st.quality = q;
    st.offset_dhz = off;
    taskEXIT_CRITICAL();
}

void olivia_rx_let_go(void)
{
    if (held)
        sbx_rxmode_release(SBX_RXMODE_OLIVIA);
    held = 0;
    taskENTER_CRITICAL();
    st.on = 0;
    st.busy = 0;
    st.locked = 0;
    taskEXIT_CRITICAL();
}
