/* tuner_run: the TUNE key's carrier (app/tuner_run.c) on the PC, the radio
 * played by the test: the mode put in CW and back, one request, and every
 * way it lets go. Built with the lock open; test_tx_paths.py holds that the
 * firmware's is 0. */
#include "host.h"
#include "FreeRTOS.h"
#include "radio.h"
#include "tx_guard.h"
#include "../app/tuner.h"
#undef TUNER_BENCH_OPEN
static int bench = 1;
#define TUNER_BENCH_OPEN bench
#include "../app/tuner_run.c"

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1;
static int asks, ask_s, ask_src, requests, enabled = 1, refuse, begun, ends;
static int slow;                        /* the radio does not take the mode */

void radio_tx_ask(int s, int src) { asks++; ask_s = s; ask_src = src; radio_want_tx = s; }
void radio_request(uint32_t hz, int mode) { requests++; if (!slow) { radio.hz = hz; radio.mode = mode; } }
int tx_guard_enabled(void) { return enabled; }
int tx_guard_tune_begin(int p) { begun = p; return refuse ? TXG_LOCKED : TXG_OK; }
void tx_guard_tune_end(void) { ends++; }
static int on_src = TXG_SRC_TUNE;       /* whose transmission is on */
int tx_guard_keyed_src(void) { return radio_tx.on ? on_src : -1; }

/* @ms of the loop, 10 ms a turn; the page speaks if @page */
static void turn(int ms, int page, int wants)
{
    for (int t = 0; t < ms; t += 10) {
        host_rtos_ticks += pdMS_TO_TICKS(10);
        if (page)
            tuner_run_want(wants);
        tuner_run_poll();
        if (radio_want_tx == 0)
            radio_tx.on = 0, radio_want_tx = -1;
        else if (radio_want_tx > 0)
            radio_tx.on = 1, radio_want_tx = -1;
    }
}

static void ready(int mode)
{
    turn(3000, 1, 0);
    CHECK_EQ(tuner_run_busy(), 0);
    radio.hz = 14150000;
    radio.mode = mode;
    radio_tx.on = 0;
    asks = requests = begun = ends = refuse = slow = 0;
    enabled = bench = 1;
}

int main(void)
{
    static const int modes[] = { RADIO_USB, RADIO_LSB, RADIO_AM, RADIO_FM, RADIO_CW, RADIO_CWR };

    for (int k = 0; k < 6; k++) {       /* a whole one */
        int own = modes[k] == RADIO_CW || modes[k] == RADIO_CWR;

        ready(modes[k]);
        tuner_run_start(20);
        turn(200, 1, 1);
        CHECK_EQ(radio_tx.on, 1);
        CHECK_EQ(asks, 1);
        CHECK_EQ(ask_s, 20);
        CHECK_EQ(ask_src, TXG_SRC_TUNE);
        CHECK_EQ(begun, 20);
        CHECK_EQ(radio.mode, own ? modes[k] : RADIO_CW);
        CHECK_EQ(tuner_run_mode(radio.mode), modes[k]);     /* the page sees no change */
        turn(8000, 1, 1);
        CHECK_EQ(asks, 1);              /* never again by itself */
        turn(100, 1, 0);
        CHECK_EQ(radio_tx.on, 0);
        CHECK_EQ(radio.mode, modes[k]);
        CHECK_EQ(radio.hz, 14150000);
        CHECK_EQ(requests, own ? 0 : 2);
        CHECK_EQ(tuner_run_busy(), 0);
        CHECK_EQ(ends, 1);
        turn(1000, 1, 1);               /* wanted, but not started: nothing */
        CHECK_EQ(asks, 1);
    }
    /* locked: nothing at all */
    ready(RADIO_USB);
    bench = 0;
    tuner_run_start(20);
    turn(1000, 1, 1);
    CHECK_EQ(asks + requests + begun, 0);
    /* the page gone quiet: off within its time */
    ready(RADIO_USB);
    tuner_run_start(20);
    turn(300, 1, 1);
    CHECK_EQ(radio_tx.on, 1);
    turn(TUNER_RUN_QUIET_MS + 50, 0, 0);
    CHECK_EQ(radio_tx.on, 0);
    turn(100, 0, 0);
    CHECK_EQ(radio.mode, RADIO_USB);
    /* Transmit OFF */
    ready(RADIO_USB);
    tuner_run_start(20);
    turn(300, 1, 1);
    enabled = 0;
    turn(50, 1, 1);
    CHECK_EQ(radio_tx.on, 0);
    CHECK_EQ(radio.mode, RADIO_USB);
    /* refused by tx_guard; the mode not taken; someone else's transmission; moved */
    for (int k = 0; k < 4; k++) {
        ready(RADIO_USB);
        refuse = k == 0;
        slow = k == 1;
        radio_tx.on = k == 2;
        tuner_run_start(20);
        if (k == 3) {
            turn(10, 1, 1);
            radio.hz += 1000;
        }
        turn(100, 1, 1);
        radio_tx.on = 0;
        turn(2500, 1, 1);
        CHECK_EQ(asks, 0);
        CHECK_EQ(radio.mode, RADIO_USB);
        CHECK_EQ(tuner_run_busy(), 0);
    }
    /* its carrier ended by itself and the operator's PTT keyed since: not
     * cut, and the mode put back only once that is over */
    ready(RADIO_USB);
    tuner_run_start(20);
    turn(300, 1, 1);
    CHECK_EQ(radio_tx.on, 1);
    on_src = TXG_SRC_MIC;
    turn(100, 1, 0);
    CHECK_EQ(radio_tx.on, 1);
    CHECK_EQ(radio.mode, RADIO_CW);
    turn(5000, 1, 0);
    CHECK_EQ(radio_tx.on, 1);
    CHECK_EQ(radio.mode, RADIO_CW);
    radio_tx.on = 0;
    turn(100, 1, 0);
    CHECK_EQ(radio.mode, RADIO_USB);
    CHECK_EQ(tuner_run_busy(), 0);
    on_src = TXG_SRC_TUNE;
    /* let go before it began: nothing touched */
    ready(RADIO_USB);
    tuner_run_start(20);
    tuner_run_want(0);
    turn(500, 1, 1);
    CHECK_EQ(asks + requests, 0);
    /* another mode chosen by the operator meanwhile: left */
    ready(RADIO_USB);
    tuner_run_start(20);
    turn(300, 1, 1);
    radio.mode = RADIO_AM;
    CHECK_EQ(tuner_run_mode(radio.mode), RADIO_AM);
    turn(200, 1, 0);
    CHECK_EQ(radio.mode, RADIO_AM);
    return check_done("test_tuner_run");
}
