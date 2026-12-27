/* Host test of the audio EQ C interface. */
#include "shackbox_eq.h"
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* RMS gain of a tone through the curve, in 0.001 dB */
static int tone_mdb(struct sbx_eq *e, double f) {
    static int16_t buf[12000];
    double si = 0, so = 0;
    sbx_eq_reset(e);
    for (int i = 0; i < e->rate; i += 12000) {
        int n = e->rate - i < 12000 ? e->rate - i : 12000;
        for (int k = 0; k < n; k++) buf[k] = (int16_t)lround(4000.0 * sin(2 * 3.14159265358979323846 * f * (i + k) / e->rate));
        for (int k = 0; k < n; k++) if (i + k > e->rate / 2) si += (double)buf[k] * buf[k];
        CHECK(sbx_eq_run(e, buf, n) == 0);
        for (int k = 0; k < n; k++) if (i + k > e->rate / 2) so += (double)buf[k] * buf[k];
    }
    return (int)lround(10000.0 * log10(so / si));
}

int main(void) {
    CHECK(sizeof(struct sbx_eq) == 296);
    CHECK(offsetof(struct sbx_eq, coef) == 8);

    struct sbx_eq e;
    static const int rates[4] = { 8000, 12000, 24000, 48000 };
    for (int r = 0; r < 4; r++) {
        CHECK(sbx_eq_design(SBX_EQ_K9EID, rates[r], NULL, &e) == 0);
        CHECK(e.n > 0 && e.rate == rates[r]);
        int lift = sbx_eq_response_mdb(&e, 2000);
        CHECK(lift > 5000 && lift < 7000);
        CHECK(sbx_eq_response_mdb(&e, 100) < -15000);
        for (int f = 3000; f < rates[r] / 2; f += 7) CHECK(sbx_eq_response_mdb(&e, f) <= 0);
        int got = tone_mdb(&e, 2000.0);
        CHECK(got - lift < 200 && lift - got < 200);
    }
    /* the microphone curve: the same shape, but no frequency above 0 dB */
    for (int r = 0; r < 4; r++) {
        CHECK(sbx_eq_design_mic(SBX_EQ_K9EID, rates[r], NULL, &e) == 0);
        CHECK(e.n > 0 && e.rate == rates[r]);
        for (int f = 20; f < rates[r] / 2; f += 7) CHECK(sbx_eq_response_mdb(&e, f) <= 0);
        /* the shape is kept: presence still well above the cut lows */
        CHECK(sbx_eq_response_mdb(&e, 2000) - sbx_eq_response_mdb(&e, 150) > 5000);
    }
    /* Flat stays identity; a user curve that boosts is cut to 0 dB */
    CHECK(sbx_eq_design_mic(SBX_EQ_FLAT, 12000, NULL, &e) == 0 && e.n == 0);
    int16_t gm[5] = { 0, 0, 120, 0, 0 };
    CHECK(sbx_eq_design_mic(SBX_EQ_USER, 12000, gm, &e) == 0);
    for (int f = 20; f < 6000; f += 7) CHECK(sbx_eq_response_mdb(&e, f) <= 0);
    CHECK(sbx_eq_design_mic(SBX_EQ_K9EID, 16000, NULL, &e) == -SBX_EQ_E_RATE);
    CHECK(sbx_eq_design_mic(SBX_EQ_K9EID, 12000, NULL, NULL) == -SBX_EQ_E_ARG);

    CHECK(sbx_eq_design(SBX_EQ_FLAT, 12000, NULL, &e) == 0 && e.n == 0);
    int16_t s[4] = { -32768, -1, 7, 32767 };
    CHECK(sbx_eq_run(&e, s, 4) == 0 && s[0] == -32768 && s[1] == -1 && s[2] == 7 && s[3] == 32767);

    int16_t g[5] = { 0, 0, 60, 0, 0 };
    CHECK(sbx_eq_design(SBX_EQ_USER, 12000, g, &e) == 0);
    CHECK(sbx_eq_response_mdb(&e, 800) > 5000);
    g[4] = 121;
    CHECK(sbx_eq_design(SBX_EQ_USER, 12000, g, &e) == -SBX_EQ_E_GAIN);
    g[4] = -121;
    CHECK(sbx_eq_design(SBX_EQ_USER, 12000, g, &e) == -SBX_EQ_E_GAIN);
    CHECK(sbx_eq_design(SBX_EQ_K9EID, 16000, NULL, &e) == -SBX_EQ_E_RATE);
    CHECK(sbx_eq_design(9, 12000, NULL, &e) == -SBX_EQ_E_ARG);
    CHECK(sbx_eq_design(SBX_EQ_K9EID, 12000, NULL, NULL) == -SBX_EQ_E_ARG);

    /* a struct the design did not fill is refused, the samples untouched */
    memset(&e, 0, sizeof e);
    e.n = 1; e.rate = 12000;
    e.coef[0][0] = 1 << 28; e.coef[0][4] = 1 << 28;   /* a2 = 1: poles on the circle */
    int16_t t[2] = { 100, 200 };
    CHECK(sbx_eq_run(&e, t, 2) == -1 && t[0] == 100 && t[1] == 200);
    CHECK(sbx_eq_response_mdb(&e, 1000) == INT32_MIN);

    if (fails) { printf("test_eq: %d failed\n", fails); return 1; }
    printf("test_eq: ok\n");
    return 0;
}
