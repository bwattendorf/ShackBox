/* CW, RTTY, PSK and NAVTEX receive: see dig_rx.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "dig_half.h"
#include "dig_rx.h"
#include "dig_text.h"
#include "dig_tune.h"
#include "heap_room.h"
#include "log.h"
#include "shackbox_cw.h"
#include "shackbox_rtty.h"
#include "navtex_rx.h"
#include "psk_dec.h"
#include "radio.h"

#undef LOG_TAG
#define LOG_TAG "dig"

#define RING_N  8192u                   /* 0.5 s of the 16 kHz feed */
#define KEEP_N  (RING_N / 2)            /* fallen behind: this much kept */
#define WF_N    1024u                   /* 8 kHz audio for the waterfall */
#define BLK     160                     /* 20 ms at 8 kHz to the decoder at a time */
/* words: 24 kB, from the heap while a page has the task. The decoders'
 * state is static, but NAVTEX's sbx_navtex_rx_init builds its receiver
 * on the stack first (about 21 kB deep; 12 kB overflowed, 2026-12-19):
 * the build checks the deepest any mode goes (Makefile DIG_STACK_CHECK) */
#define STACK   6144
#define POLL_MS 20

/* in .highram (rtos/app.ld), not cleared at start: the task reads only
 * what was written since it began (r = ring_w) */
static int16_t ring[RING_N] __attribute__((section(".highram"), aligned(4)));
static volatile uint32_t ring_w;        /* samples written */
static int16_t wf[WF_N];
static volatile uint32_t wf_w;
static int16_t blk[BLK];
static struct dig_half half;
static struct dig_text text;
static struct {
    int mode, pitch;
    struct dig_rtty_cfg rc;
    struct dig_psk_cfg pc;
    int center;
    uint32_t gen;
} want;
static struct psk_dec psk;              /* the PSK receiver (6 kB) */
static struct dig_psk_cfg psk_on;       /* as it was set: what a request changes */
static struct dig_rx_status st;
static int heard;                       /* CW: a character since the start (the WPM means something) */
static char msg_text[SBX_NAVTEX_TEXT_MAX];   /* NAVTEX: a message's text, taken from the decoder */
static TaskHandle_t task;

void dig_rx_sample(int16_t s)
{
    ring[ring_w % RING_N] = s;
    __asm__ volatile("" ::: "memory");  /* the sample in place before the count */
    ring_w++;
}

/* the decoder's text in (called from sbx_cw_rx_samples, in the task) */
static void cw_text(const char *t)
{
    taskENTER_CRITICAL();
    for (; *t; t++) {
        dig_text_put(&text, (unsigned char)*t);
        heard |= *t != ' ';
    }
    taskEXIT_CRITICAL();
}

static int audio_bit(int mode)
{
    return mode == DIG_CW ? RADIO_AUDIO_CW : mode == DIG_RTTY ? RADIO_AUDIO_RTTY
         : mode == DIG_PSK ? RADIO_AUDIO_PSK : mode == DIG_NAVTEX ? RADIO_AUDIO_NAVTEX : 0;
}

/* the PSK decoder's text in (called from psk_dec_push, in the task) */
static void psk_text(int c, void *ctx)
{
    (void)ctx;
    taskENTER_CRITICAL();
    dig_text_put(&text, c);
    taskEXIT_CRITICAL();
}

/* PSK (re)started: afresh for a new mode or tuning (or from another
 * decoder), else only the AFC and squelch set */
static int psk_apply(int fresh, const struct dig_psk_cfg *pc)
{
    if (fresh || pc->mode != psk_on.mode || pc->tune != psk_on.tune) {
        if (psk_dec_init(&psk, DIG_RATE, pc->mode, pc->hz)) {
            LOGW("PSK refused: mode %d, %d Hz", pc->mode, pc->hz);
            return 1;
        }
    }
    psk_dec_set_afc(&psk, pc->afc);
    psk_dec_set_squelch(&psk, pc->squelch);
    psk_on = *pc;
    return 0;
}

/* NAVTEX's library state (about 12 kB, navtex_if) is memory this task
 * lends while NAVTEX runs, from the heap, given back when another mode or
 * OFF comes: with none lent the library refuses NAVTEX (rx_init -1) */
static void *navtex_mem;

static int navtex_lend(void)
{
    uint32_t n = sbx_navtex_work_size();
    void *m;

    if (navtex_mem)
        return 0;
    m = heap_room(n) ? pvPortMalloc(n) : 0;
    if (!m) {
        LOGE("no room for NAVTEX's decoder (%lu bytes, %u free)", (unsigned long)n,
             (unsigned)xPortGetFreeHeapSize());
        return -1;
    }
    if (sbx_navtex_work_init(m, n)) {
        vPortFree(m);
        return -1;
    }
    navtex_mem = m;
    return 0;
}

static void navtex_give(void)
{
    if (!navtex_mem)
        return;
    sbx_navtex_work_done();             /* the library lets go first */
    vPortFree(navtex_mem);
    navtex_mem = 0;
}

/* the decoder (re)started as asked; @fresh: it was another before (NAVTEX's
 * made afresh then, retuned after, keeping its repeats) */
static void apply(int mode, int fresh, int pitch, const struct dig_rtty_cfg *rc,
                  const struct dig_psk_cfg *pc, int center)
{
    int bad = 0;

    if (mode == DIG_CW) {
        sbx_cw_on_text(cw_text);
        sbx_cw_rx_start(DIG_RATE, dig_cw_pitch(pitch));
        heard = 0;
    } else {
        sbx_cw_on_text(0);
    }
    if (mode == DIG_RTTY) {
        bad = sbx_rtty_rx_init(DIG_RATE, rc->baud, rc->mark_hz, rc->shift_hz, rc->reverse) != 0;
        sbx_rtty_rx_set_usos(rc->usos);
        if (bad)
            LOGW("RTTY refused: baud %d, mark %d, shift %d", rc->baud, rc->mark_hz, rc->shift_hz);
    }
    if (mode == DIG_PSK)
        bad = psk_apply(fresh, pc);
    if (mode == DIG_NAVTEX) {
        bad = navtex_lend() != 0 ||
              (fresh ? sbx_navtex_rx_init(DIG_RATE, center) : sbx_navtex_rx_retune(center)) != 0;
        if (bad)
            LOGW("NAVTEX refused: centre %d Hz", center);
    }
    taskENTER_CRITICAL();
    st.bad = bad;
    st.wpm = 0;
    st.signal = 0;
    taskEXIT_CRITICAL();
}

static void push(int mode, const int16_t *x, int n)
{
    if (mode == DIG_CW)
        sbx_cw_rx_samples(x, n);
    else if (mode == DIG_RTTY)
        sbx_rtty_rx_push(x, n);
    else if (mode == DIG_PSK)
        psk_dec_push(&psk, x, n, psk_text, 0);
    else if (mode == DIG_NAVTEX)
        sbx_navtex_rx_push(x, n);
}

/* NAVTEX's text and finished messages out of the decoder */
static void navtex_out(int center)
{
    struct sbx_navtex_msg m;
    char b[64];
    int k;

    while ((k = sbx_navtex_rx_read(b, sizeof b)) > 0) {
        taskENTER_CRITICAL();
        for (int i = 0; i < k; i++)
            dig_text_put(&text, (unsigned char)b[i]);
        taskEXIT_CRITICAL();
    }
    while (sbx_navtex_msg_take(&m, msg_text, sizeof msg_text))
        navtex_rx_heard(&m, msg_text, radio.mode == RADIO_LSB ? radio.hz - (uint32_t)center
                                                               : radio.hz + (uint32_t)center);
}

/* off, and still not wanted: the task ends. Its handle let go first (in
 * the critical section that reads the request), so that the next start
 * makes a new one; by then the feed is off and the text cleared. */
static int leave(void)
{
    int bye;

    taskENTER_CRITICAL();
    bye = want.mode == DIG_OFF;
    if (bye)
        task = 0;
    taskEXIT_CRITICAL();
    return bye;
}

static void dig_task(void *arg)
{
    uint32_t gen = 0, r = 0;
    int mode = DIG_OFF, center = 0;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the decoders are built hard-float */
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        if (want.gen != gen) {
            int m, pitch, fresh;
            struct dig_rtty_cfg rc;
            struct dig_psk_cfg pc;

            taskENTER_CRITICAL();
            gen = want.gen;
            m = want.mode;
            pitch = want.pitch;
            rc = want.rc;
            pc = want.pc;
            center = want.center;
            taskEXIT_CRITICAL();
            fresh = m != mode;
            if (m != mode) {
                if (mode == DIG_NAVTEX)
                    navtex_give();
                radio_audio_use(audio_bit(mode), 0);
                if (m != DIG_OFF)
                    radio_audio_use(audio_bit(m), 1);
                r = ring_w;             /* from now: nothing heard before */
                dig_half_reset(&half);
                taskENTER_CRITICAL();
                dig_text_clear(&text);
                st.mode = m;
                taskEXIT_CRITICAL();
                if (m == DIG_OFF)
                    LOGI("stopped, %lu bytes of stack never used", (unsigned long)st.stack_free);
            }
            mode = m;
            if (mode != DIG_OFF)
                apply(mode, fresh, pitch, &rc, &pc, center);
            else
                sbx_cw_on_text(0);
        }
        if (mode == DIG_OFF) {
            if (leave())
                break;
            continue;
        }
        {
            uint32_t w = ring_w, lost = 0;
            int n = 0;

            if (w - r > RING_N - BLK * 2) {     /* fallen behind: the oldest gone */
                lost = w - r - KEEP_N;
                r = w - KEEP_N;
            }
            while (r != w) {
                int16_t y;

                if (!dig_half_put(&half, ring[r++ % RING_N], &y))
                    continue;
                wf[wf_w % WF_N] = y;
                wf_w++;
                blk[n++] = y;
                if (n == BLK) {
                    push(mode, blk, n);
                    n = 0;
                }
            }
            if (n)
                push(mode, blk, n);
            if (mode == DIG_NAVTEX)
                navtex_out(center);
            if (mode == DIG_RTTY) {
                char b[64];
                int k;

                while ((k = sbx_rtty_rx_read(b, sizeof b)) > 0) {
                    taskENTER_CRITICAL();
                    for (int i = 0; i < k; i++)
                        dig_text_put(&text, (unsigned char)b[i]);
                    taskEXIT_CRITICAL();
                }
            }
            if (mode == DIG_PSK)
                psk_dec_recentre(&psk);  /* the AFC's range follows a drift */
            taskENTER_CRITICAL();
            st.lost += lost;
            if (mode == DIG_CW) {
                st.wpm = heard ? sbx_cw_rx_wpm() : 0;
            } else if (mode == DIG_RTTY) {
                st.signal = sbx_rtty_rx_signal();
            } else if (mode == DIG_PSK) {
                st.signal = psk.open;
                st.psk_quality = psk_dec_quality(&psk);
                st.psk_centihz = psk_dec_freq_centihz(&psk);
                st.psk_imd = psk_dec_imd(&psk, &st.psk_imd10);
            }
            taskEXIT_CRITICAL();
            if (mode == DIG_NAVTEX) {
                struct sbx_navtex_counts c;
                int s = sbx_navtex_rx_state(), afc = sbx_navtex_rx_afc();

                sbx_navtex_rx_counts(&c);
                taskENTER_CRITICAL();
                st.navtex = s;
                st.signal = s & SBX_NAVTEX_PHASED;
                st.afc = afc;
                st.counts = c;
                taskEXIT_CRITICAL();
            }
            taskENTER_CRITICAL();
            st.stack_free = (uint32_t)uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t);
            taskEXIT_CRITICAL();
        }
    }
    vTaskDelete(0);                     /* the stack back to the heap (the idle task frees it) */
}

/* a request for the task; a start makes it if it has ended (or is ending:
 * leave()), DIG_OFF ends it */
static void ask(int mode, int pitch, const struct dig_rtty_cfg *rc, const struct dig_psk_cfg *pc)
{
    int make;

    taskENTER_CRITICAL();
    want.mode = mode;
    if (mode == DIG_NAVTEX)
        want.center = pitch;
    else
        want.pitch = pitch;
    if (rc)
        want.rc = *rc;
    if (pc)
        want.pc = *pc;
    want.gen++;
    make = mode != DIG_OFF && !task;
    taskEXIT_CRITICAL();
    if (make) {
        int ok = heap_room(HEAP_TASK(STACK)) &&
                 xTaskCreate(dig_task, "dig", STACK, 0, tskIDLE_PRIORITY + 1, &task) == pdPASS;

        if (!ok) {
            task = 0;
            want.mode = DIG_OFF;
            LOGE("no room for the decoder task (%u bytes free)", (unsigned)xPortGetFreeHeapSize());
        }
        taskENTER_CRITICAL();
        st.no_mem = !ok;
        taskEXIT_CRITICAL();
    }
}

void dig_rx_cw(int pitch_hz)
{
    ask(DIG_CW, pitch_hz, 0, 0);
}

void dig_rx_rtty(const struct dig_rtty_cfg *c)
{
    ask(DIG_RTTY, 0, c, 0);
}

void dig_rx_psk(const struct dig_psk_cfg *c)
{
    ask(DIG_PSK, 0, 0, c);
}

void dig_rx_navtex(int center_hz)
{
    ask(DIG_NAVTEX, center_hz, 0, 0);
}

void dig_rx_off(void)
{
    ask(DIG_OFF, 0, 0, 0);
}

void dig_rx_clear(void)
{
    taskENTER_CRITICAL();
    dig_text_clear(&text);
    taskEXIT_CRITICAL();
}

void dig_rx_status(struct dig_rx_status *out)
{
    taskENTER_CRITICAL();
    *out = st;
    taskEXIT_CRITICAL();
}

uint32_t dig_rx_text(char *out, int cap, uint32_t seen)
{
    uint32_t seq;

    taskENTER_CRITICAL();
    seq = text.seq;
    if (seq != seen && cap > 0) {
        int n = text.len < cap - 1 ? text.len : cap - 1;

        memcpy(out, text.buf + text.len - n, (size_t)n);    /* the newest, if it must be cut */
        out[n] = 0;
    }
    taskEXIT_CRITICAL();
    return seq;
}

void dig_rx_audio(int16_t *out, int n)
{
    uint32_t w = wf_w;

    if (n > (int)WF_N)
        n = WF_N;
    for (int i = 0; i < n; i++)
        out[i] = wf[(w - (uint32_t)n + (uint32_t)i) % WF_N];
}
