/* The app kit's transmit signal: see kit_tx.h. What app/voc_cmd.c's
 * link_run() does for gen_tx_voc_mode(), and nothing else of it: no voice
 * mode, no receiver, no hotspot. */
#include "FreeRTOS.h"
#include "task.h"
#include "gen_tx.h"
#include "kit_time.h"
#include "kit_tx.h"
#include "modes.h"
#include "play_tx.h"
#include "radio.h"
#include "scope_rx.h"

#define RING        2048u               /* the transmit audio, 8 kHz: 256 ms; a power of 2 */
#define BATCH       256
#define TX_GAP_MS   100                 /* audio after a longer gap: a new transmission */
#define TX_DRAIN_MS 15                  /* after play_tx's ring: the SHARC's 5 ms, the filter's */
#define POLL_MS     5

static int16_t mic[RING];
static volatile uint32_t wr, rd;
static struct kit_tx_stats st;
static const struct dv_mode *on;        /* the mode at the last turn */
static int stopping, sent;              /* tx_stop() called; all out: 1 in this batch, 2 the hold let go at off_at */
static uint32_t mic_last, off_at;
static TaskHandle_t task;

/* scope_rx.c's hook (the radio's task) */
static void take(int tag, int16_t s)
{
    if (tag != SCOPE_TAG_MIC)
        return;
    if (wr - rd >= RING) {
        st.lost++;
        return;
    }
    mic[wr & (RING - 1)] = s;
    __asm__ volatile("" ::: "memory");  /* the sample before the index */
    wr++;
    st.mic++;
}

/* nothing sent (any more): the transmitter not held on by this */
static void let_go(void)
{
    if (st.sending)
        radio_tx_hold = 0;
    st.sending = 0;
    rd = wr;
}

static void turn(void)
{
    static int16_t out[BATCH * LINK_TX_PER];
    const struct dv_mode *m = RADIO_MODE_DV(radio.mode) ? 0 : gen_tx_voc_mode();
    int n;

    if (m != on) {                      /* over, or gone in the middle of it */
        let_go();
        on = m;
    }
    if (!m) {
        rd = wr;
        return;
    }
    if (wr == rd) {
        if (st.sending && ticks() - mic_last > TX_GAP_MS * TICKS_PER_MS)
            let_go();
        return;
    }
    if (!st.sending || ticks() - mic_last > TX_GAP_MS * TICKS_PER_MS) {
        st.sending = 1;
        stopping = sent = 0;
        radio_tx_hold = 1;              /* until the last of the signal is out */
        m->tx_start();
        play_audio_start();
    }
    if (radio_tx_end && !stopping) {    /* the end asked */
        stopping = 1;
        m->tx_stop();
    }
    while ((n = (int)(wr - rd)) > 0) {
        if (n > BATCH)
            n = BATCH;
        for (int i = 0; i < n; i++)
            if (!m->tx_sample(mic[(rd + (uint32_t)i) & (RING - 1)], out + i * LINK_TX_PER) && !sent)
                sent = 1;
        rd += (uint32_t)n;
        play_tx_put(out, n * LINK_TX_PER, LINK_STEP);
        st.out += (uint32_t)(n * LINK_TX_PER);
        if (sent == 1) {                /* the last put: on the air once the rings pass it */
            sent = 2;
            off_at = ticks() + (uint32_t)(play_ahead_ms() + TX_DRAIN_MS) * TICKS_PER_MS;
        }
    }
    mic_last = ticks();
    if (sent == 2 && (int32_t)(ticks() - off_at) >= 0)
        radio_tx_hold = 0;
}

static void kit_tx_task(void *arg)
{
    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the modes' callbacks run the library: hard-float */
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        turn();
    }
}

int kit_tx_start(void)
{
    if (task)
        return 0;
    if (xTaskCreate(kit_tx_task, "kittx", KIT_TX_STACK, 0, 1, &task) != pdPASS) {
        task = 0;
        return -1;                      /* no signal then: the app must not offer to send */
    }
    scope_rx_sample = take;
    return 0;
}

void kit_tx_poll(void)
{
    if (task)
        play_poll();
}

void kit_tx_stats(struct kit_tx_stats *s)
{
    *s = st;
    s->stack_free = task ? (uint32_t)uxTaskGetStackHighWaterMark(task) * sizeof(StackType_t) : 0;
}
