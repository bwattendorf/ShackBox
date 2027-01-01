/* NAVTEX.BIN's decoder (apps/navtex/navtex_dec.c on apps/rxkit/dig_app.c,
 * the task any one-decoder app has): the receive audio asked for while it
 * is on and let go after; its memory lent once, a new centre retuned on it
 * with the repeats kept, a refusal said; its text, its state and a
 * message with the station's own frequency, USB and LSB; 16 kHz in, 8 kHz
 * to the decoder, a fall behind counted as lost. Receive only: tx_guard.c
 * (linked) never sees a request. */
#include <string.h>
#include "rtos.h"
#include "tx_guard.h"
#include "../app/dig_half.c"
#include "../app/dig_text.c"
#include "../apps/rxkit/dig_app.c"
#undef LOG_TAG
#include "../apps/navtex/navtex_dec.c"

/* the radio kit */
static struct kit_rx rx = { .up = 1, .hz = 517000, .mode = KIT_USB };
static void (*take)(int16_t);
static int audio_calls;
int kit_rx_get(int r, struct kit_rx *out) { *out = rx; return r ? -1 : 0; }
int kit_rx_audio(int r, void (*t)(int16_t))
{
    CHECK_EQ(r, KIT_RX_MAIN);
    take = t;
    audio_calls++;
    return 0;
}

/* the library: state in memory lent to it, -1 without */
#define NAV_WORK 12000u
static void *nav_lent;
static int refuse_mem, inits, retunes, last_center, pushed, state, to_read, to_take;
uint32_t sbx_navtex_work_size(void) { return NAV_WORK; }
int sbx_navtex_work_init(void *mem, uint32_t len)
{
    if (refuse_mem || !mem)
        return -1;
    if (len < NAV_WORK)
        return -2;
    if (nav_lent)
        return -3;
    nav_lent = mem;
    return 0;
}
int sbx_navtex_rx_init(int rate, int c)
{
    CHECK_EQ(rate, 8000);
    inits++;
    last_center = c;
    return nav_lent && c > 0 ? 0 : -1;
}
int sbx_navtex_rx_retune(int c) { retunes++; last_center = c; return nav_lent && c > 0 ? 0 : -1; }
void sbx_navtex_rx_push(const int16_t *x, int n) { CHECK(n <= 160); pushed += n; }
int sbx_navtex_rx_read(char *out, int cap)
{
    if (!to_read)
        return 0;
    to_read = 0;
    memcpy(out, "ZCZC", 4);
    return 4;
}
int sbx_navtex_rx_state(void) { return state; }
int sbx_navtex_rx_afc(void) { return -12; }
void sbx_navtex_rx_counts(struct sbx_navtex_counts *out) { memset(out, 0, sizeof *out); }
int sbx_navtex_msg_take(struct sbx_navtex_msg *m, char *text, int cap)
{
    if (!to_take)
        return 0;
    to_take = 0;
    memset(m, 0, sizeof *m);
    m->station = 'O';
    return 1;
}
static uint32_t heard_hz;
static int heard;
void navtex_rx_heard(const struct sbx_navtex_msg *m, const char *text, uint32_t hz) { heard++; heard_hz = hz; }

static void feed_ms(int ms)
{
    for (int t = 0; t < ms; t += 20) {
        for (int i = 0; i < 320 && take; i++)
            take((int16_t)(i & 1 ? 500 : -500));
        host_tasks_run(1);
    }
}

int main(void)
{
    struct dig_rx_status s;
    int16_t a[64];
    char t[16];
    uint32_t seq, count;
    int why, n = 0;

    CHECK_EQ(dig_app_start(), 0);
    CHECK_EQ(dig_app_start(), 0);               /* once */
    CHECK_EQ(host_tasks_run(3), 1);
    CHECK_EQ(audio_calls, 0);                   /* nothing until the page asks */
    dig_rx_status(&s);
    CHECK_EQ(s.mode, DIG_OFF);

    refuse_mem = 1;                             /* the library refuses: said, nothing taken */
    dig_rx_navtex(1000);
    host_tasks_run(2);
    dig_rx_status(&s);
    CHECK_EQ(s.mode, DIG_NAVTEX);
    CHECK_EQ(s.bad, 1);
    CHECK_EQ(inits, 0);
    refuse_mem = 0;
    dig_rx_off();
    host_tasks_run(2);
    CHECK(take == 0);

    dig_rx_navtex(1000);
    host_tasks_run(2);
    dig_rx_status(&s);
    CHECK_EQ(s.bad, 0);
    CHECK_EQ(inits, 1);
    CHECK(nav_lent == work);
    CHECK(take == dig_rx_sample);
    dig_rx_navtex(1200);                        /* a new centre: the same receiver, its repeats kept */
    host_tasks_run(2);
    CHECK_EQ(inits, 1);
    CHECK_EQ(retunes, 1);
    CHECK_EQ(last_center, 1200);
    dig_rx_navtex(-5);
    host_tasks_run(2);
    dig_rx_status(&s);
    CHECK_EQ(s.bad, 1);
    dig_rx_navtex(1000);
    host_tasks_run(2);

    pushed = 0;
    count = dig_rx_audio(a, 64);
    feed_ms(1000);
    CHECK(pushed > 7900 && pushed <= 8000);
    /* the waterfall's count of the 8 kHz samples so far: on by what came
     * in, and where it was while nothing does (the page says so then) */
    CHECK_EQ(dig_rx_audio(a, 64) - count, (uint32_t)pushed);
    count = dig_rx_audio(a, 64);
    host_tasks_run(5);
    CHECK_EQ(dig_rx_audio(a, 64), count);
    dig_rx_status(&s);
    CHECK_EQ(s.lost, 0);
    CHECK_EQ(s.signal, 0);
    CHECK_EQ(s.afc, -12);

    state = SBX_NAVTEX_PHASED | SBX_NAVTEX_IN_MSG;
    to_read = to_take = 1;
    feed_ms(20);
    dig_rx_status(&s);
    CHECK(s.signal != 0);
    CHECK(s.navtex & SBX_NAVTEX_IN_MSG);
    seq = dig_rx_text(t, sizeof t, 0xFFFFFFFFu);
    CHECK_STR(t, "ZCZC");
    CHECK_EQ(dig_rx_text(t, sizeof t, seq), seq);
    CHECK_EQ(heard, 1);
    CHECK_EQ(heard_hz, 518000);                 /* the station, not the dial: USB */
    rx.hz = 519000;
    rx.mode = KIT_LSB;
    to_take = 1;
    feed_ms(20);
    CHECK_EQ(heard_hz, 518000);
    dig_rx_clear();
    dig_rx_text(t, sizeof t, seq);
    CHECK_STR(t, "");

    for (int i = 0; i < 70000; i++)             /* the task kept away for 4 s: the oldest lost, and counted */
        take(1);
    host_tasks_run(1);
    dig_rx_status(&s);
    CHECK_EQ(s.lost, 70000 - 16384);

    dig_rx_off();
    host_tasks_run(2);
    CHECK(take == 0);
    dig_rx_status(&s);
    CHECK_EQ(s.mode, DIG_OFF);
    dig_rx_navtex(1000);                        /* on again: afresh, on the memory it has */
    host_tasks_run(2);
    CHECK_EQ(inits, 2);
    dig_rx_status(&s);
    CHECK_EQ(s.bad, 0);

    for (int i = 0; i < TXG_SRC_N; i++)
        n += (int)tx_guard_refusals(i, &why);
    CHECK_EQ(n, 0);
    CHECK_EQ(tx_guard_keyed_src(), -1);
    return check_done("navtex_dec");
}
