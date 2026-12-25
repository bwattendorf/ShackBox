/* OLIVIA.BIN's receiver task (apps/olivia/olivia_run.c with
 * app/olivia_rx.c): the receive audio and the library's work area asked
 * for only while the page is open, and let go after; the audio's rate said
 * before the conversion is made; the receiver set as the page asks. Receive
 * only. */
#include <string.h>
#include "rtos.h"
#include "tx_guard.h"
#include "../app/olivia_rx.c"
#undef LOG_TAG
#undef FEED_MAX
#include "../apps/olivia/olivia_run.c"

/* the radio kit */
static void (*take)(int16_t);
int kit_rx_audio(int r, void (*t)(int16_t))
{
    CHECK_EQ(r, KIT_RX_MAIN);
    take = t;
    return 0;
}

/* the library */
static int rate, adds, claims, frees, inits, tones, bw, centre, fed, refuse_claim;
static void (*conv)(const int16_t *x, int n);
void sbx_audio_set_rate(uint32_t hz) { CHECK_EQ(adds, 0); rate = (int)hz; }
int sbx_audio_add(uint32_t hz, void (*cb)(const int16_t *x, int n)) { CHECK_EQ(rate, 16000); CHECK_EQ(hz, 12000); adds++; conv = cb; return 0; }
void sbx_audio_feed(int16_t s) { fed++; }
int sbx_rxmode_claim(int m) { CHECK_EQ(m, SBX_RXMODE_OLIVIA); claims++; return refuse_claim ? -1 : 0; }
int sbx_rxmode_release(int m) { CHECK_EQ(m, SBX_RXMODE_OLIVIA); frees++; return 0; }
int sbx_olivia_rx_init(int t, int b, int c) { inits++; tones = t; bw = b; centre = c; return 0; }
void sbx_olivia_rx_push(const int16_t *x, int n) {}
int sbx_olivia_rx_read(char *out, int cap) { return 0; }
int sbx_olivia_rx_locked(void) { return 1; }
int sbx_olivia_rx_quality(void) { return 50; }
int sbx_olivia_rx_offset_dhz(void) { return 0; }

int main(void)
{
    struct olivia_rx_status s;
    int why, n = 0;

    CHECK_EQ(olivia_run_start(), 0);
    CHECK_EQ(olivia_run_start(), 0);    /* once */
    CHECK_EQ(host_tasks_run(2), 1);
    CHECK_EQ(adds, 1);
    CHECK(conv == olivia_rx_push);
    CHECK(take == 0);
    CHECK_EQ(claims, 0);

    olivia_rx_on(1, 3, 1500);           /* the page: 32/1000 at 1500 Hz */
    host_tasks_run(2);
    CHECK(take != 0);
    CHECK_EQ(claims, 1);
    CHECK_EQ(inits, 1);
    CHECK_EQ(tones, 32);
    CHECK_EQ(bw, 1000);
    CHECK_EQ(centre, 1500);
    for (int i = 0; i < 50 && take; i++) {
        for (int j = 0; j < 320; j++)
            take(1);
        host_tasks_run(1);
    }
    CHECK_EQ(fed, 16000);
    olivia_rx_status(&s);
    CHECK_EQ(s.lost, 0);
    CHECK_EQ(s.locked, 1);
    olivia_rx_on(1, 0, 1000);           /* another mode: set again, the area kept */
    host_tasks_run(2);
    CHECK_EQ(inits, 2);
    CHECK_EQ(claims, 1);

    olivia_rx_on(0, 0, 1000);           /* the page closed */
    host_tasks_run(2);
    CHECK(take == 0);
    CHECK_EQ(frees, 1);
    olivia_rx_status(&s);
    CHECK_EQ(s.on, 0);
    refuse_claim = 1;                   /* the area another's: said, nothing started */
    olivia_rx_on(1, 0, 1000);
    host_tasks_run(2);
    olivia_rx_status(&s);
    CHECK_EQ(s.busy, 1);
    CHECK_EQ(inits, 2);

    for (int i = 0; i < TXG_SRC_N; i++)
        n += (int)tx_guard_refusals(i, &why);
    CHECK_EQ(n, 0);
    CHECK_EQ(tx_guard_keyed_src(), -1);
    return check_done("olivia_run");
}
