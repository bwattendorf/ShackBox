/* RTTY.BIN's receiver (apps/rtty/rtty_dec.c on apps/rxkit/dig_app.c): the
 * library's decoder set as the page asked, USOS too, at 8 kHz; its text
 * and its signal passed on; a setting refused is said; the audio asked
 * for while it is on and let go after. Receive only. */
#include <string.h>
#include "rtos.h"
#include "tx_guard.h"
#include "../app/dig_half.c"
#include "../app/dig_text.c"
#include "../apps/rxkit/dig_app.c"
#undef LOG_TAG
#include "../apps/rtty/rtty_dec.c"

/* the radio kit */
static void (*take)(int16_t);
int kit_rx_get(int r, struct kit_rx *out) { return r ? -1 : 0; }
int kit_rx_audio(int r, void (*t)(int16_t))
{
    CHECK_EQ(r, KIT_RX_MAIN);
    take = t;
    return 0;
}

/* the library's receiver */
static int inits, baud, mark, shift, rev, usos, pushed, to_read;
int sbx_rtty_rx_init(int rate_hz, int baud_code, int mark_hz, int shift_hz, int reverse)
{
    CHECK_EQ(rate_hz, 8000);
    inits++;
    baud = baud_code;
    mark = mark_hz;
    shift = shift_hz;
    rev = reverse;
    return mark_hz > 0 ? 0 : -1;
}
void sbx_rtty_rx_set_usos(int on) { usos = on; }
void sbx_rtty_rx_push(const int16_t *x, int n) { CHECK(n <= BLK); pushed += n; }
int sbx_rtty_rx_read(char *out, int cap)
{
    if (!to_read)
        return 0;
    to_read = 0;
    memcpy(out, "RYRY", 4);
    return 4;
}
int sbx_rtty_rx_signal(void) { return 1; }

int main(void)
{
    struct dig_rtty_cfg rc = { 1, 2125, 170, 1, 0 };
    struct dig_rx_status s;
    char t[16];
    int why, n = 0;

    CHECK_EQ(dig_app_start(), 0);
    host_tasks_run(2);
    CHECK(take == 0);
    CHECK_EQ(inits, 0);
    dig_rx_rtty(&rc);
    host_tasks_run(2);
    CHECK(take == dig_rx_sample);
    dig_rx_status(&s);
    CHECK_EQ(s.mode, DIG_RTTY);
    CHECK_EQ(s.bad, 0);
    CHECK_EQ(inits, 1);
    CHECK_EQ(baud, 1);
    CHECK_EQ(mark, 2125);
    CHECK_EQ(shift, 170);
    CHECK_EQ(rev, 1);
    CHECK_EQ(usos, 0);
    pushed = 0;
    to_read = 1;
    for (int i = 0; i < 50; i++) {
        for (int j = 0; j < 320; j++)
            take((int16_t)(j & 1 ? 500 : -500));
        host_tasks_run(1);
    }
    CHECK(pushed > 7900 && pushed <= 8000);
    dig_rx_text(t, sizeof t, 0xFFFFFFFFu);
    CHECK_STR(t, "RYRY");
    dig_rx_status(&s);
    CHECK_EQ(s.signal, 1);
    CHECK_EQ(s.lost, 0);
    rc.usos = 1;                        /* a key: set again, the text kept */
    rc.mark_hz = 1500;
    dig_rx_rtty(&rc);
    host_tasks_run(2);
    CHECK_EQ(inits, 2);
    CHECK_EQ(mark, 1500);
    CHECK_EQ(usos, 1);
    dig_rx_text(t, sizeof t, 0xFFFFFFFFu);
    CHECK_STR(t, "RYRY");
    rc.mark_hz = 0;
    dig_rx_rtty(&rc);
    host_tasks_run(2);
    dig_rx_status(&s);
    CHECK_EQ(s.bad, 1);
    dig_rx_off();
    host_tasks_run(2);
    CHECK(take == 0);

    for (int i = 0; i < TXG_SRC_N; i++)
        n += (int)tx_guard_refusals(i, &why);
    CHECK_EQ(n, 0);
    CHECK_EQ(tx_guard_keyed_src(), -1);
    return check_done("rtty_dec");
}
