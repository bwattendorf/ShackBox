/* The scanner is receive only (docs/SCANNER.md): scanner.c taken through
 * every path it has (the file read with its bad lines and SET lines, the
 * memory list, groups, priority, hold, skip, lockout and unlock, a busy
 * carrier, a call with another code, an encrypted skip, an AUTO channel's
 * search through every decoder and back to FM, the cellular block, the
 * kept settings, the log line) with tx_guard.c linked in, as on the radio,
 * and the radio's one way to ask for a transmission (radio_tx_ask) handed
 * to tx_guard as the radio task would: tx_guard is asked nothing, nothing
 * is keyed, and every tune the scanner asks for is a receive mode outside
 * the cellular block. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "radio.h"
#include "settings.h"
#include "tx_guard.h"
#include "../app/scanner.c"

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1, radio_tx_hold, radio_tx_end, radio_tx_digital;
volatile int radio_hold, radio_held, radio_want_dsp_flash;
int dsp_from_sd;
int remote_local(void) { return 1; }

static int asks;                        /* radio_tx_ask calls */
static int tunes, bad_tunes;            /* tunes asked; of them not a receive mode, or cellular */

/* the radio task's side of a request: tx_guard decides (and counts) */
void radio_tx_ask(int seconds, int src)
{
    asks++;
    radio_want_tx = seconds;
    tx_guard_may_key(src, radio.hz, radio.mode, 0);
}

#define STEP_MS 5
#define LAG_MS  30

static struct scanner_list list;
static struct scanner sc;
static uint32_t now = 1000, open_hz, air_hz;
static int air_mode = -1;

static void tuned(uint32_t hz, int mode)
{
    tunes++;
    bad_tunes += !scanner_mode_ok(mode) || scanner_hz_blocked(hz) || (hz && hz < 1000000u);
}

/* the scan @ms with a radio that is where it was asked LAG_MS later; the
 * squelch open on open_hz; a decoder synced on air_hz in air_mode */
static void run(uint32_t ms)
{
    static uint32_t want_hz, asked;
    static int want_mode = -1;
    static uint32_t since;

    for (uint32_t end = now + ms; now < end; now += STEP_MS) {
        uint32_t hz = 0;
        int mode = -1, ev;

        if ((want_hz || want_mode >= 0) && now - asked >= LAG_MS) {
            if (want_hz)
                radio.hz = want_hz;
            if (want_mode >= 0 && want_mode != radio.mode) {
                radio.mode = want_mode;
                since = now;
            }
            want_hz = 0;
            want_mode = -1;
        }
        ev = scanner_poll(&sc, now, radio.hz, !want_hz && radio.hz == open_hz, &hz, &mode);
        if (ev & SCNR_EV_TUNE) {
            tuned(hz, mode);
            want_hz = hz;
            want_mode = mode;
            asked = now;
        }
        if (scanner_detect(&sc, now, radio.mode, radio.hz == air_hz && radio.mode == air_mode && now - since > 200,
                           &mode)) {
            tuned(radio.hz, mode);
            want_mode = mode;
            asked = now;
        }
    }
}

static void load(const char *text)
{
    struct scanner_rd rd;

    scanner_rd_init(&rd, &list, 0);
    scanner_rd_feed(&rd, text, (int)strlen(text));
    scanner_rd_end(&rd);
}

static struct mem_ch mems[4];

static int get_mem(int ch, struct mem_ch *out)
{
    if (ch < 0 || ch >= 4)
        return 0;
    *out = mems[ch];
    return mems[ch].hz != 0;
}

static void every_path(void)
{
    struct scanner_saved sv;
    struct settings set;
    struct scanner_heard h;
    char t[SCNR_LOG_LINE];

    load("# all of it\n"
         "FREQUENCY,MODE,NAME,GROUP,PRIORITY,LOCKOUT,CODE\n"
         "SET,DWELL_MS,100\nSET,RESUME_S,1\nSET,PRIORITY_S,1\nSET,BUSY_S,10\nSET,SKIP_S,5\nSET,NOPE,1\n"
         "155.10,FM,Fire,FIRE,1\n"
         "155.20,AM,Air,AIR\n"
         "460.10,P25,P,PD,0,0,293\n"
         "460.20,DMR,D,PD,,,1/2\n"
         "460.30,NXDN,N,PD,,,5\n"
         "460.40,NXDN-N,N48,PD\n"
         "460.50,DV,Ds,HAM\n"
         "460.60,YSF,Y,HAM\n"
         "460.70,AUTO,Auto,MIX\n"
         "460.80,DIGITAL,Auto2,MIX,0,1\n"
         "836.5,FM,Cell,BAD\n"
         "880000000,P25,Cell2,BAD\n"
         "155.3x,FM,Bad,BAD\n");
    CHECK_EQ(list.n, 10);
    scanner_init(&sc, &list, &list.cfg);
    scanner_start(&sc, now);
    run(5000);                                          /* nothing on the air */
    for (int i = 0; i < list.n; i++) {                  /* each channel with a signal */
        open_hz = list.ch[i].hz;
        air_hz = open_hz;
        air_mode = list.ch[i].mode;
        run(3000);
        scanner_heard_code(&sc, now, SCNR_CODE_ON | 0x123);        /* another user */
        run(1000);
    }
    /* AUTO: each decoder on the air, then analog (FM after them all) */
    {
        static const int modes[] = { RADIO_P25, RADIO_DMR, RADIO_NXDN96, RADIO_NXDN48, RADIO_YSF, RADIO_DV,
                                     RADIO_FM };

        for (unsigned k = 0; k < sizeof modes / sizeof modes[0]; k++) {
            open_hz = air_hz = 460700000u;
            air_mode = modes[k];
            run(6000);
            open_hz = 0;
            run(3000);
        }
    }
    open_hz = 155200000u;                               /* a busy carrier, then held */
    run(15000);
    scanner_hold(&sc, 1);
    run(3000);
    scanner_skip(&sc, now, 5000);                       /* as for an encrypted call */
    scanner_hold(&sc, 0);
    run(2000);
    scanner_lockout(&sc, now);
    scanner_group_set(&sc, 0, 0, now);
    run(2000);
    scanner_group_set(&sc, 0, 1, now);
    scanner_unlock_all(&sc);
    run(3000);
    /* planted in the list anyway: never tuned (bad_tunes) */
    list.ch[1].hz = 849000000u;
    run(3000);
    scanner_saved_get(&sc, &sv);
    memset(&set, 0, sizeof set);
    scanner_saved_store(&set, &sv);
    scanner_saved_load(&sv, &set);
    scanner_saved_apply(&sc, &sv);
    scanner_stop(&sc);
    run(1000);
    /* the memory list */
    mems[0] = (struct mem_ch){ 146520000u, RADIO_FM, "Calling" };
    mems[1] = (struct mem_ch){ 870000000u, RADIO_FM, "Cell" };
    mems[2] = (struct mem_ch){ 446000000u, RADIO_DMR, "DMR" };
    scanner_list_from_mem(&list, get_mem, 4);
    scanner_init(&sc, &list, &list.cfg);
    scanner_start(&sc, now);
    open_hz = 446000000u;
    run(5000);
    memset(&h, 0, sizeof h);
    h.hz = 446000000u;
    h.mode = RADIO_DMR;
    scanner_log_line(t, &h, "DMR");
}

int main(void)
{
    int why;

    tx_guard_init();
    radio.mode = RADIO_FM;
    every_path();
    CHECK(tunes > 100);                                 /* it did scan */
    CHECK_EQ(bad_tunes, 0);
    CHECK_EQ(asks, 0);                                  /* never asked to transmit */
    CHECK_EQ(radio_want_tx, -1);
    CHECK_EQ(tx_guard_keyed_src(), -1);                 /* nothing keyed */
    for (int src = 0; src < TXG_SRC_N; src++) {
        CHECK_EQ(tx_guard_refusals(src, &why), 0);      /* tx_guard asked nothing */
        CHECK_EQ(why, TXG_OK);
    }
    return check_done("test_scanner_rx");
}
