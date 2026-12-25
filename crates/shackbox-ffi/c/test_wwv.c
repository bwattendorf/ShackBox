/* Host check of the WWV/WWVH time-code C interface the way the ShackBox
 * firmware would call it: build the 100 Hz AM time-code audio here from the
 * NIST SP 432 second-by-second layout (a 30 ms hole then a 170/470/770 ms
 * burst each second), push it in 20 ms pieces, and take the decoded frame.
 *   make -C crates/shackbox-ffi/c test_wwv && ./test_wwv */
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "shackbox_wwv.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define RATE 12000

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* 0 = hole, 1 = binary 0, 2 = binary 1, 3 = marker */
static void put(uint8_t *f, const int *secs, const int *wts, int n, int v)
{
    /* greedy from the most significant weight down (wts given ascending) */
    for (int i = n - 1; i >= 0; i--) {
        if (v >= wts[i]) { f[secs[i]] = 2; v -= wts[i]; }
    }
}

static void frame_symbols(uint8_t *f, int yy, int doy, int hour, int min,
                          int dst2, int ut1pos, int ut1)
{
    for (int i = 0; i < 60; i++) f[i] = 1; /* binary 0 */
    f[0] = 0;                              /* reference hole */
    int mk[6] = {9, 19, 29, 39, 49, 59};
    for (int i = 0; i < 6; i++) f[mk[i]] = 3; /* position markers */

    int yu_s[4] = {4,5,6,7},    w8[4] = {1,2,4,8};
    int yt_s[4] = {51,52,53,54}, w80[4] = {10,20,40,80};
    int mu_s[4] = {10,11,12,13};
    int mt_s[3] = {15,16,17},   w40[3] = {10,20,40};
    int hu_s[4] = {20,21,22,23};
    int ht_s[2] = {25,26},      w20[2] = {10,20};
    int du_s[4] = {30,31,32,33};
    int dt_s[4] = {35,36,37,38};
    int dh_s[2] = {40,41},      w200[2] = {100,200};
    int u1_s[3] = {56,57,58},   w4[3]  = {1,2,4};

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
    if (dst2) f[55] = 2;
    if (ut1pos) f[50] = 2;
}

static unsigned rng_state = 123456789u;
static double gauss(void)
{
    double u = 0.0;
    for (int j = 0; j < 12; j++) {
        rng_state = rng_state * 1103515245u + 12345u;
        u += ((rng_state >> 8) & 0xFFFF) / 65536.0;
    }
    return u - 6.0;
}

/* One minute of 100 Hz AM time-code audio into buf (RATE*60 samples). */
static double ph = 0.0;
static void minute_audio(int16_t *buf, const uint8_t *f, double amp, double sd)
{
    for (int sec = 0; sec < 60; sec++) {
        double ms = f[sec] == 1 ? 170.0 : f[sec] == 2 ? 470.0 : f[sec] == 3 ? 770.0 : 0.0;
        int on0 = (int)(0.030 * RATE);
        int on1 = on0 + (int)((ms / 1000.0) * RATE);
        for (int n = 0; n < RATE; n++) {
            double v = sd * gauss();
            ph += 2.0 * M_PI * 100.0 / RATE;
            if (n >= on0 && n < on1) v += amp * sin(ph);
            double c = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
            buf[sec * RATE + n] = (int16_t)c;
        }
    }
}

static int16_t audio[RATE * 60];

int main(void)
{
    CHECK(sizeof(struct sbx_wwv_time) == 24);
    CHECK(offsetof(struct sbx_wwv_time, year) == 0);
    CHECK(offsetof(struct sbx_wwv_time, agree) == 14);
    CHECK(offsetof(struct sbx_wwv_time, since_ref_ms) == 16);
    CHECK(offsetof(struct sbx_wwv_time, seq) == 20);

    CHECK(sbx_wwv_rx_start(11025) == -1); /* not a multiple of 100 */
    CHECK(sbx_wwv_rx_start(RATE) == 0);
    CHECK(sbx_wwv_frames() == 0);

    struct sbx_wwv_time got;
    int have = 0;
    /* 2026, day 359 (Dec 25), 20:08 UTC, DST in effect, UT1 +0.2 s. */
    for (int m = 0; m < 3; m++) {
        uint8_t f[60];
        frame_symbols(f, 26, 359, 20, 8 + m, 1, 1, 2);
        minute_audio(audio, f, 4000.0, 300.0);
        for (int n = 0; n < RATE * 60; n += 240) {
            sbx_wwv_rx_push(audio + n, 240);
            struct sbx_wwv_time t;
            if (sbx_wwv_take(&t) == 1) { got = t; have = 1; }
        }
    }
    CHECK(have);
    if (have) {
        CHECK(got.year == 2026);
        CHECK(got.day_of_year == 359);
        CHECK(got.month == 12 && got.day == 25);
        CHECK(got.hour == 20);
        CHECK(got.minute >= 8 && got.minute <= 10);
        CHECK(got.dst2 == 1 && got.ut1_positive == 1 && got.ut1_dsec == 2);
        CHECK(got.confidence >= 90);
        CHECK(got.agree >= 1);
        CHECK(got.since_ref_ms > 50000 && got.since_ref_ms < 62000);
        printf("decoded %04u-doy%u %02u:%02u UTC conf %u agree %u\n",
               got.year, got.day_of_year, got.hour, got.minute,
               got.confidence, got.agree);
    }
    CHECK((sbx_wwv_rx_state() & SBX_WWV_SIGNAL) != 0);
    CHECK(sbx_wwv_frames() >= 1);

    /* Taken once: nothing waits now. */
    struct sbx_wwv_time again;
    CHECK(sbx_wwv_take(&again) == 0);

    /* Noise alone decodes nothing. */
    sbx_wwv_rx_start(RATE);
    int decodes = 0;
    for (int m = 0; m < 3; m++) {
        uint8_t f[60];
        memset(f, 0, sizeof f);
        minute_audio(audio, f, 0.0, 400.0);
        for (int n = 0; n < RATE * 60; n += 240) {
            sbx_wwv_rx_push(audio + n, 240);
            struct sbx_wwv_time t;
            decodes += sbx_wwv_take(&t);
        }
    }
    CHECK(decodes == 0);

    /* NULL is safe. */
    sbx_wwv_rx_push(NULL, 10);
    CHECK(sbx_wwv_take(NULL) == 0);
    sbx_wwv_rx_stop();
    CHECK(sbx_wwv_rx_state() == 0);

    if (fails) {
        printf("test_wwv: %d failed\n", fails);
        return 1;
    }
    printf("test_wwv: all passed\n");
    return 0;
}
