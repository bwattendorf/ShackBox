/* FREEDV.BIN's modem task: fdv_run.h. What app/voc_cmd.c's link_run()
 * does for a mode on the ARM, for FreeDV alone (no listener pages, no
 * Network Terminal, no hotspot feed, no D-STAR memory send). */
#include "FreeRTOS.h"
#include "task.h"
#include "kit_time.h"
#include "lib.h"
#include "radio.h"
#include "scope_rx.h"
#include "play_tx.h"
#include "modes.h"
#include "fdv.h"
#include "voc_up6.h"
#include "fdv_run.h"

#define RING        8192                /* samples: 1 s at 8 kHz, a power of 2 */
#define TX_GAP_MS   100                 /* audio after a longer gap: a new transmission */
#define TX_DRAIN_MS 15                  /* after play_tx's ring: the SHARC's 5 ms, the filter's */
/* the speech's full scale to the DSP's audio, as voc_cmd.c's PLAY_GAIN */
#define PLAY_GAIN   179

struct ring {
    int16_t x[RING];
    volatile uint32_t wr, rd;
};
static struct ring ring_rx, ring_mic;
static struct fdv_run_stats st;
static struct voc_up6 up;
static volatile int stopped;
static int on;                          /* the radio was in FreeDV at the last turn */
static int tx_stopping, tx_sent;        /* as voc_cmd.c's */
static uint32_t mic_last, tx_off_at;
static TaskHandle_t task;

/* scope_rx.c's hook (the dsp task) */
static void link_sample(int tag, int16_t s)
{
    struct ring *r = tag == SCOPE_TAG_RX ? &ring_rx : &ring_mic;

    if (r->wr - r->rd >= RING) {
        st.lost++;
        return;
    }
    r->x[r->wr & (RING - 1)] = s;
    __asm__ volatile("" ::: "memory");  /* the sample before the index */
    r->wr++;
    if (tag == SCOPE_TAG_RX)
        st.rx++;
    else
        st.mic++;
}

/* the speech fdv.c decoded (modes.h dv_pcm): 8 kHz, at most 256, to the DSP */
static void pcm_in(const int16_t *s, int n)
{
    static int16_t pcm[256], s48[256 * UP6];

    if (stopped || n > 256)
        return;
    for (int i = 0; i < n; i++)
        pcm[i] = (int16_t)(s[i] * PLAY_GAIN >> 8);
    play_audio_start();                 /* once */
    voc_up6(&up, pcm, n, s48);
    play_audio_put(s48, n * UP6);
}

static void drop(void)
{
    ring_rx.rd = ring_rx.wr;
    ring_mic.rd = ring_mic.wr;
}

static void run(void)
{
    const struct dv_mode *m = &dv_fdv;
    static int16_t out[256];
    int16_t x[256];
    uint32_t t0;
    int n;

    if (stopped || radio.mode != RADIO_FDV) {
        if (on) {
            on = 0;
            st.transmitting = 0;
            radio_tx_hold = 0;
        }
        drop();
        return;
    }
    if (!on) {                          /* FreeDV now: its receiver from the start */
        on = 1;
        st.transmitting = 0;
        radio_tx_hold = 0;
        drop();
        m->rx_start();
    }
    while ((n = (int)(ring_rx.wr - ring_rx.rd)) > 0) {
        if (n > 256)
            n = 256;
        for (int i = 0; i < n; i++)
            x[i] = ring_rx.x[(ring_rx.rd + (uint32_t)i) & (RING - 1)];
        __asm__ volatile("" ::: "memory");
        ring_rx.rd += (uint32_t)n;
        t0 = ticks();
        m->rx_samples(x, n);
        t0 = ticks() - t0;
        st.rx_busy += t0;
        if (t0 > st.rx_max)
            st.rx_max = t0;
    }
    /* the microphone's samples come only while the SHARC transmits, that
     * is while radio.c has the transmitter on after tx_guard said yes */
    if (ring_mic.wr != ring_mic.rd) {
        if (!st.transmitting || ticks() - mic_last > TX_GAP_MS * TICKS_PER_MS) {
            st.transmitting = 1;
            tx_stopping = tx_sent = 0;
            radio_tx_hold = 1;          /* the transmitter on until the modem's last frame is out */
            m->tx_start();
            play_audio_start();
        }
        if (radio_tx_end && !tx_stopping) {     /* the end asked: the frame finished */
            tx_stopping = 1;
            m->tx_stop();
        }
        while ((n = (int)(ring_mic.wr - ring_mic.rd)) > 0) {
            if (n > 256)
                n = 256;
            for (int i = 0; i < n; i++)
                if (!m->tx_sample(ring_mic.x[(ring_mic.rd + (uint32_t)i) & (RING - 1)], out + i) && !tx_sent)
                    tx_sent = 1;
            ring_mic.rd += (uint32_t)n;
            play_tx_put(out, n, m->tx_step);    /* FreeDV: one modem sample a microphone sample */
            st.tx_out += (uint32_t)n;
            if (tx_sent == 1) {         /* the last frame put: on the air once the rings pass it */
                tx_sent = 2;
                tx_off_at = ticks() + (uint32_t)(play_ahead_ms() + TX_DRAIN_MS) * TICKS_PER_MS;
            }
        }
        mic_last = ticks();
        if (tx_sent == 2 && (int32_t)(ticks() - tx_off_at) >= 0)
            radio_tx_hold = 0;
    } else if (st.transmitting && ticks() - mic_last > TX_GAP_MS * TICKS_PER_MS) {
        st.transmitting = 0;
        radio_tx_hold = 0;
        m->rx_start();                  /* receiving again */
    }
}

/* codec2 is float (modes/fdv.c, voc_up6.c too): the VFP's registers saved */
static void fdv_task(void *arg)
{
    portTASK_USES_FLOATING_POINT();
    voc_up6_init(&up);
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(5));
        run();
    }
}

void fdv_run_start(void)
{
    dv_pcm = pcm_in;
    scope_rx_sample = link_sample;
    xTaskCreate(fdv_task, "fdv", FDV_STACK, 0, 1, &task);
}

void fdv_run_stop(void)
{
    stopped = 1;
    radio_tx_hold = 0;
}

void fdv_run_get(struct fdv_run_stats *s)
{
    *s = st;
    s->stack_free = task ? (uint32_t)uxTaskGetStackHighWaterMark(task) * 4u : 0;
}
