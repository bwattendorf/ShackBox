/* FREEDV.BIN's transmit side (apps/freedv/fdv_run.c, docs/FREEDV.md): the
 * app has no transmit path of its own. A transmission in FreeDV is the
 * operator's PTT, which radio.c asks tx_guard for (TXG_SRC_MIC, BT, KEY:
 * tx_guard.c, #included here); only while it transmits does the SHARC
 * send the microphone's samples, and only with those does the app's modem
 * task give the SHARC modem audio (play_tx_put) and hold the transmitter
 * for the last frame (radio_tx_hold). So with Transmit OFF or FreeDV
 * bench-locked (GEN_TX_BENCH_FDV 0) the PTT is refused and the app sends
 * nothing and holds nothing; unlocked it sends one modem sample for each
 * microphone sample and lets go after its last frame; outside FreeDV, or
 * after EXIT, it feeds nothing into anything else's transmission.
 * tools/test_tx_paths.py checks the app's sources name no keying.
 * tx_guard.c is linked (src/Makefile TEST_SRC_fdv_app), not #included:
 * its statics and fdv_run.c's share names. */
#include <stddef.h>
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "tx_guard.h"
#include "../app/gen_tx.h"

/* FreeRTOS's task calls fdv_run.c makes (the host's FreeRTOS.h has none) */
#define portTASK_USES_FLOATING_POINT()
#define vTaskDelay(t) ((void)(t))
typedef void *TaskHandle_t;
static int tasks;
static int xTaskCreate(void (*fn)(void *), const char *name, uint32_t words, void *arg, int prio, TaskHandle_t *t)
{
    tasks++;
    *t = &tasks;
    return 1;
}
static uint32_t uxTaskGetStackHighWaterMark(TaskHandle_t t)
{
    return 1000;
}

#include "../apps/freedv/fdv_run.c"

#define HZ_20M 14236000u                /* 20 m's FreeDV calling frequency */

/* radio.c's */
struct radio_state radio;
volatile int radio_tx_hold, radio_tx_end;
/* scope_rx.c's hook, fdv.c's speech hook */
void (*scope_rx_sample)(int tag, int16_t s);
void (*dv_pcm)(const int16_t *pcm, int n);

/* play_tx.c: what the SHARC was sent */
static int tx_put, audio_put;
int play_tx_put(const int16_t *s, int n, int step)
{
    tx_put += n;
    return n;
}
void play_audio_start(void) {}
int play_audio_put(const int16_t *s, int n)
{
    audio_put += n;
    return n;
}
int play_ahead_ms(void)
{
    return 5;
}
void voc_up6_init(struct voc_up6 *u) {}
void voc_up6(struct voc_up6 *u, const int16_t *in, int n, int16_t *out) {}

/* the FreeDV mode (fdv.c's dv_fdv), as calls counted: one frame of 4
 * samples sent after tx_stop, then done */
static int rx_starts, rx_in, tx_starts, tx_samples, tx_stops, tail;
static void f_rx_start(void) { rx_starts++; }
static void f_rx_samples(const int16_t *x, int n) { rx_in += n; }
static void f_tx_start(void) { tx_starts++; tail = -1; }
static int f_tx_sample(int16_t mic, int16_t out[1])
{
    tx_samples++;
    out[0] = mic;
    return tail < 0 || tail-- > 0;
}
static void f_tx_stop(void) { tx_stops++; tail = 4; }
const struct dv_mode dv_fdv = { "FreeDV", f_rx_start, f_rx_samples, f_tx_start, f_tx_sample, f_tx_stop, 1, 6 };

static void fresh(int transmit_on, int fdv_open)
{
    char t[64];

    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    if (transmit_on)
        tx_guard_set_enabled(1);
    tx_guard_set_fdv_open(fdv_open);
    while (tx_guard_note(t, sizeof t))
        ;
    memset(&ring_rx, 0, sizeof ring_rx);
    memset(&ring_mic, 0, sizeof ring_mic);
    memset(&st, 0, sizeof st);
    stopped = on = tx_stopping = tx_sent = 0;
    radio_tx_hold = radio_tx_end = 0;
    radio.mode = RADIO_FDV;
    radio.hz = HZ_20M;
    tx_put = audio_put = 0;
    rx_starts = rx_in = tx_starts = tx_samples = tx_stops = 0;
    fdv_run_start();                    /* the hooks set, the task made */
    run();                              /* its first turn in FreeDV: the receiver started, */
}                                       /* what came before dropped */

/* 20 ms of the radio: received samples always; the microphone's only
 * while transmitting (the SHARC sends them only then); the task's turn */
static void turn(int transmitting)
{
    for (int i = 0; i < 160; i++) {
        scope_rx_sample(SCOPE_TAG_RX, (int16_t)i);
        if (transmitting)
            scope_rx_sample(SCOPE_TAG_MIC, (int16_t)(i * 7));
    }
    host_ticks += 20 * TICKS_PER_MS;
    run();
}

/* the operator's PTT in FreeDV, as radio.c asks for it: keyed only if
 * tx_guard says yes, every PTT source alike */
static int ptt(void)
{
    static const int src[] = { TXG_SRC_MIC, TXG_SRC_BT, TXG_SRC_KEY };
    int r = tx_guard_may_key(src[0], radio.hz, radio.mode, 0);

    for (int i = 1; i < 3; i++)
        CHECK_EQ(tx_guard_may_key(src[i], radio.hz, radio.mode, 0), r);
    return r;
}

/* a PTT pressed for a second: nothing goes out when it is refused */
static void ptt_refused(int transmit_on, int why)
{
    int keyed;

    fresh(transmit_on, 0);
    CHECK_EQ(ptt(), why);
    keyed = ptt() == TXG_OK;
    for (int i = 0; i < 50; i++)
        turn(keyed);
    CHECK_EQ(keyed, 0);
    CHECK_EQ(rx_in, 50 * 160);          /* receiving all along */
    CHECK_EQ(rx_starts, 1);
    CHECK_EQ(tx_starts, 0);
    CHECK_EQ(tx_samples, 0);
    CHECK_EQ(tx_put, 0);                /* no modem audio to the SHARC */
    CHECK_EQ(radio_tx_hold, 0);         /* the transmitter held for nothing */
    CHECK_EQ(st.transmitting, 0);
    CHECK_EQ(tasks > 0, 1);
}

/* unlocked at the bench (gen_tx unlock freedv), Transmit ON: the PTT
 * keys, one modem sample for each microphone sample, held for the last
 * frame and let go once it is out */
static void unlocked(void)
{
    fresh(1, 1);
    CHECK_EQ(ptt(), TXG_OK);
    for (int i = 0; i < 10; i++)
        turn(1);
    CHECK_EQ(tx_starts, 1);
    CHECK_EQ(tx_put, 10 * 160);
    CHECK_EQ(tx_samples, 10 * 160);
    CHECK_EQ(radio_tx_hold, 1);
    radio_tx_end = 1;                   /* PTT let go: radio.c asks for the end */
    turn(1);
    CHECK_EQ(tx_stops, 1);
    CHECK_EQ(radio_tx_hold, 1);         /* the last frame on its way */
    for (int i = 0; i < 2; i++)         /* the rings' 20 ms */
        turn(1);
    CHECK_EQ(radio_tx_hold, 0);         /* out: radio.c may switch off */
    CHECK_EQ(tx_starts, 1);             /* the same transmission all along */
    CHECK_EQ(tx_stops, 1);
    radio_tx_end = 0;
    host_ticks += 200 * TICKS_PER_MS;   /* the SHARC stops the microphone */
    turn(0);
    CHECK_EQ(st.transmitting, 0);
    CHECK_EQ(rx_starts, 2);             /* receiving again */
}

/* locked again while transmitting: radio.c cuts it (tx_poll, tested in
 * test_tx_paths) and clears the hold; with no more microphone samples
 * the app neither holds nor sends again */
static void cut(void)
{
    fresh(1, 1);
    for (int i = 0; i < 5; i++)
        turn(1);
    tx_guard_set_fdv_open(0);
    CHECK_EQ(ptt(), TXG_LOCKED);
    radio_tx_hold = 0;                  /* radio.c's cut */
    host_ticks += 200 * TICKS_PER_MS;
    int put = tx_put;
    for (int i = 0; i < 20; i++)
        turn(0);
    CHECK_EQ(tx_put, put);
    CHECK_EQ(radio_tx_hold, 0);
    CHECK_EQ(st.transmitting, 0);
}

/* not in FreeDV (an SSB transmission, keyed by tx_guard for USB): its
 * microphone is not the app's; after EXIT, nothing either */
static void others(void)
{
    fresh(1, 1);
    radio.mode = RADIO_USB;
    for (int i = 0; i < 20; i++)
        turn(1);
    CHECK_EQ(tx_put, 0);
    CHECK_EQ(radio_tx_hold, 0);
    CHECK_EQ(tx_starts, 0);
    CHECK_EQ(rx_in, 0);
    fresh(1, 1);
    for (int i = 0; i < 3; i++)
        turn(1);
    fdv_run_stop();                     /* EXIT */
    CHECK_EQ(radio_tx_hold, 0);
    int put = tx_put;
    for (int i = 0; i < 20; i++)
        turn(1);
    CHECK_EQ(tx_put, put);
    CHECK_EQ(radio_tx_hold, 0);
}

int main(void)
{
    CHECK_EQ(GEN_TX_BENCH_FDV, 0);      /* locked until the bench check */
    ptt_refused(0, TXG_TX_OFF);         /* Transmit OFF */
    ptt_refused(1, TXG_LOCKED);         /* Transmit ON, FreeDV bench-locked */
    unlocked();
    cut();
    others();
    return check_done("test_fdv_app");
}
