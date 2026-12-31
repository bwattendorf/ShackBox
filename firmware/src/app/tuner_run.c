/* The TUNE key's carrier: see tuner_run.h */
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "log.h"
#include "radio.h"
#include "tuner.h"
#include "tuner_run.h"
#include "tx_guard.h"

#undef LOG_TAG
#define LOG_TAG "tuner"

enum { R_IDLE, R_BEGIN, R_MODE, R_ON, R_OFF };

static volatile int state;              /* R_BEGIN by the page, all else by the radio's loop */
static volatile int want, pct;          /* the page's */
static volatile uint32_t heard;         /* its last word, ticks */
static struct {
    uint32_t hz, since;
    int was, moved, keyed;              /* the mode before; put in CW by us; asked for the transmitter */
} r;

static int cw(int mode)
{
    return mode == RADIO_CW || mode == RADIO_CWR;
}

void tuner_run_start(int p)
{
    if (!TUNER_BENCH_OPEN || state != R_IDLE)
        return;                         /* tuner.c then says that no carrier came */
    pct = p;
    want = 1;
    heard = xTaskGetTickCount();
    __asm__ volatile("" ::: "memory");  /* all of it before the state */
    state = R_BEGIN;
}

void tuner_run_want(int on)
{
    heard = xTaskGetTickCount();
    if (!on)
        want = 0;                       /* once let go, only a new start wants again */
}

int tuner_run_busy(void)
{
    return state != R_IDLE;
}

int tuner_run_mode(int mode)
{
    return state > R_BEGIN && r.moved && mode == RADIO_CW ? r.was : mode;
}

static int since(uint32_t from, uint32_t ms)
{
    return xTaskGetTickCount() - from > pdMS_TO_TICKS(ms);
}

/* another's transmission is on: ours is over, and it is not ours to stop */
static int others(void)
{
    return radio_tx.on && tx_guard_keyed_src() != TXG_SRC_TUNE;
}

static void let_go(void)
{
    if (r.keyed && !others())
        radio_want_tx = 0;
    r.keyed = 0;
    r.since = xTaskGetTickCount();
    state = R_OFF;
}

void tuner_run_poll(void)
{
    if (state == R_IDLE)
        return;
    if (state != R_OFF && (!want || since(heard, TUNER_RUN_QUIET_MS) || !tx_guard_enabled())) {
        if (state == R_BEGIN)
            state = R_IDLE;             /* nothing done yet */
        else
            let_go();
        return;
    }
    switch (state) {
    case R_BEGIN:
        r.hz = radio.hz;
        r.was = radio.mode;
        r.moved = !cw(r.was);
        r.keyed = 0;
        r.since = xTaskGetTickCount();
        if (r.moved)
            radio_request(r.hz, RADIO_CW);
        state = R_MODE;
        break;
    case R_MODE:
        if (radio.hz != r.hz || radio_tx.on || radio_want_tx > 0)
            let_go();                   /* moved, or someone else's transmission */
        else if (!cw(radio.mode)) {
            if (since(r.since, TUNER_RUN_MODE_MS))
                let_go();
        } else if (since(r.since, TUNER_RUN_SETTLE_MS)) {
            if (tx_guard_tune_begin(pct) != TXG_OK) {
                let_go();               /* tx_guard's note says why */
                break;
            }
            r.keyed = 1;
            radio_tx_ask(TUNER_RUN_ASK_S, TXG_SRC_TUNE);
            state = R_ON;
        }
        break;
    case R_OFF:                         /* off, our stop taken: the mode back */
        if (others() || ((radio_tx.on || radio_want_tx >= 0) && !since(r.since, TUNER_RUN_OFF_MS)))
            break;                      /* nor is the mode changed under another's */
        tx_guard_tune_end();
        if (r.moved && radio.mode == RADIO_CW)
            radio_request(radio.hz, r.was);     /* another mode by now is the operator's: left */
        LOGI("the carrier let go");
        state = R_IDLE;
        break;
    default:                            /* R_ON: until the page has enough of it */
        break;
    }
}
