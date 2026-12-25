/* WWV.BIN's work (apps/wwv/wwv_rx.c): the kit's 16 kHz AM audio rung and
 * pushed to shackbox-modes' WWV/WWVH time-code decoder, and the decoded
 * frame taken, and that the transmit gate (drivers/tx_guard.c, linked) is
 * never asked, keyed or refused from it. Receive only, like
 * tests/test_template.c.
 *
 * With the library's PC build (SBX_MODES_HOST_LIB) the whole chain runs on
 * synthetic WWV audio built here from the NIST SP 432 layout, as
 * crates/shackbox-ffi/c/test_wwv.c does; without it (WWV_NO_LIB) the sbx_wwv_*
 * calls are stood in for, so the ring, the pump and the receive-only check
 * still run. */
#include <math.h>
#include <string.h>
#include "host.h"
#include "tx_guard.h"
#include "../apps/wwv/wwv_rx.c"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define RATE 16000

#ifdef WWV_NO_LIB
/* stand-ins: enough for the plumbing, no real decode */
static int stub_rate, stub_started, stub_samples;
int sbx_wwv_rx_start(int rate_hz)
{
    stub_rate = rate_hz;
    stub_started = 1;
    stub_samples = 0;
    return rate_hz > 0 && rate_hz % 100 == 0 ? 0 : -1;
}
void sbx_wwv_rx_stop(void) { stub_started = 0; }
void sbx_wwv_rx_push(const int16_t *x, int n) { (void)x; if (stub_started && n > 0) stub_samples += n; }
int sbx_wwv_rx_state(void) { return stub_started && stub_samples ? SBX_WWV_SIGNAL : 0; }
int sbx_wwv_frames(void) { return 0; }
int sbx_wwv_take(struct sbx_wwv_time *out) { (void)out; return 0; }
#endif

/* --- the WWV time-code audio, built as crates/shackbox-ffi/c/test_wwv.c's --- */

static void put(uint8_t *f, const int *secs, const int *wts, int n, int v)
{
    for (int i = n - 1; i >= 0; i--)
        if (v >= wts[i]) {
            f[secs[i]] = 2;
            v -= wts[i];
        }
}

static void frame_symbols(uint8_t *f, int yy, int doy, int hour, int min, int dst2, int ut1pos, int ut1)
{
    int mk[6] = { 9, 19, 29, 39, 49, 59 };
    int yu_s[4] = { 4, 5, 6, 7 }, w8[4] = { 1, 2, 4, 8 };
    int yt_s[4] = { 51, 52, 53, 54 }, w80[4] = { 10, 20, 40, 80 };
    int mu_s[4] = { 10, 11, 12, 13 };
    int mt_s[3] = { 15, 16, 17 }, w40[3] = { 10, 20, 40 };
    int hu_s[4] = { 20, 21, 22, 23 };
    int ht_s[2] = { 25, 26 }, w20[2] = { 10, 20 };
    int du_s[4] = { 30, 31, 32, 33 };
    int dt_s[4] = { 35, 36, 37, 38 };
    int dh_s[2] = { 40, 41 }, w200[2] = { 100, 200 };
    int u1_s[3] = { 56, 57, 58 }, w4[3] = { 1, 2, 4 };

    for (int i = 0; i < 60; i++)
        f[i] = 1;                       /* binary 0 */
    f[0] = 0;                           /* reference hole */
    for (int i = 0; i < 6; i++)
        f[mk[i]] = 3;                   /* position markers */
    put(f, yu_s, w8, 4, yy % 10);
    put(f, yt_s, w80, 4, (yy / 10) * 10);
    put(f, mu_s, w8, 4, min % 10);
    put(f, mt_s, w40, 3, (min / 10) * 10);
    put(f, hu_s, w8, 4, hour % 10);
    put(f, ht_s, w20, 2, (hour / 10) * 10);
    put(f, du_s, w8, 4, doy % 10);
    put(f, dt_s, w80, 4, (doy / 10 % 10) * 10);
    put(f, dh_s, w200, 2, (doy / 100) * 100);
    put(f, u1_s, w4, 3, ut1);
    if (dst2)
        f[55] = 2;
    if (ut1pos)
        f[50] = 2;
}

static unsigned rng = 123456789u;
static double gauss(void)
{
    double u = 0.0;

    for (int j = 0; j < 12; j++) {
        rng = rng * 1103515245u + 12345u;
        u += ((rng >> 8) & 0xFFFF) / 65536.0;
    }
    return u - 6.0;
}

/* feed one minute of 100 Hz AM time-code audio to the radio side, pumping
 * the gui side once a block as the firmware does; @ms the gui clock */
static double ph;
static void feed_minute(const uint8_t *f, double amp, double sd, uint32_t *ms)
{
    for (int sec = 0; sec < 60; sec++) {
        double msb = f[sec] == 1 ? 170.0 : f[sec] == 2 ? 470.0 : f[sec] == 3 ? 770.0 : 0.0;
        int on0 = (int)(0.030 * RATE);
        int on1 = on0 + (int)((msb / 1000.0) * RATE);

        for (int n = 0; n < RATE; n++) {
            double v = sd * gauss();

            ph += 2.0 * M_PI * 100.0 / RATE;
            if (n >= on0 && n < on1)
                v += amp * sin(ph);
            double c = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
            wwv_rx_sample((int16_t)c);
            if ((n & 63) == 0) {        /* the gui pump, often, as the page's update */
                *ms += 4;
                wwv_rx_pump(*ms);
            }
        }
    }
}

static int tx_asks(void)
{
    int n = 0, why;

    for (int s = 0; s < TXG_SRC_N; s++)
        n += (int)tx_guard_refusals(s, &why);
    return n;
}

int main(void)
{
    struct wwv_rx_status st;
    uint32_t ms = 1000;

    CHECK_EQ(wwv_rx_start(11025), -1);  /* not a multiple of 100: refused */
    wwv_rx_status(&st);
    CHECK(st.bad && !st.running);

    CHECK_EQ(wwv_rx_start(RATE), 0);
    wwv_rx_status(&st);
    CHECK(st.running && !st.bad && !st.have);

    /* 2026, day 359 (25 Dec), 20:08 UTC on, DST in effect, UT1 +0.2 s */
    for (int m = 0; m < 3; m++) {
        uint8_t f[60];

        frame_symbols(f, 26, 359, 20, 8 + m, 1, 1, 2);
        feed_minute(f, 4000.0, 300.0, &ms);
    }
    wwv_rx_status(&st);
    CHECK(st.pushed > 0);               /* audio reached the decoder */

#ifndef WWV_NO_LIB
    CHECK(st.have);                     /* a frame came out */
    if (st.have) {
        CHECK_EQ(st.last.year, 2026);
        CHECK_EQ(st.last.day_of_year, 359);
        CHECK(st.last.month == 12 && st.last.day == 25);
        CHECK_EQ(st.last.hour, 20);
        CHECK(st.last.minute >= 8 && st.last.minute <= 10);
        CHECK(st.last.dst2 == 1 && st.last.ut1_positive == 1 && st.last.ut1_dsec == 2);
        CHECK(st.last.confidence >= 90);
        CHECK(st.last.agree >= 1);
    }
    CHECK(st.frames >= 1);
    CHECK((st.state & SBX_WWV_SIGNAL) != 0);
#endif

    /* a retune forgets, keeps running */
    wwv_rx_reset();
    wwv_rx_status(&st);
    CHECK(st.running && !st.have && st.frames == 0);

    /* noise alone never decodes a frame */
    for (int m = 0; m < 2; m++) {
        uint8_t f[60];

        memset(f, 0, sizeof f);
        feed_minute(f, 0.0, 400.0, &ms);
    }
    wwv_rx_status(&st);
    CHECK(!st.have);

    wwv_rx_stop();
    wwv_rx_status(&st);
    CHECK(!st.running);
    /* a sample after stop is dropped, a pump does nothing */
    wwv_rx_sample(1234);
    wwv_rx_pump(ms + 100);

    /* receive only: the transmit gate was never asked, keyed or refused */
    CHECK_EQ(tx_asks(), 0);
    CHECK_EQ(tx_guard_keyed_src(), -1);

    return check_done("wwv_app");
}
