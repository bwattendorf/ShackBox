/* Host check of the JT65 C interface the way the ShackBox firmware would
 * call it: take the 126 tone numbers from sbx_jt65_encode, make the audio
 * here (phase-continuous tones, 1 s into the minute, plus noise), claim
 * the work area, push it in 20 ms pieces, finish and read the decode. Then
 * the frequency samples' count and first value, and the struct layout.
 *   make -C crates/shackbox-ffi/c test_jt65 && ./test_jt65 */
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "shackbox_jt65.h"
#include "shackbox_rxmode.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define RATE 12000
static int16_t audio[RATE * 60];

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
    CHECK(sizeof(struct sbx_jt65_decode) == 36);
    CHECK(offsetof(struct sbx_jt65_decode, freq_dhz) == 24);
    CHECK(offsetof(struct sbx_jt65_decode, snr_db) == 28);
    CHECK(offsetof(struct sbx_jt65_decode, dt_cs) == 30);
    CHECK(offsetof(struct sbx_jt65_decode, erasures) == 32);

    const char *msg = "K1ABC W9XYZ EN37";
    uint8_t tones[SBX_JT65_SYMBOLS];
    CHECK(sbx_jt65_encode(msg, tones) == 0);
    int sync = 0;
    for (int i = 0; i < SBX_JT65_SYMBOLS; i++) sync += tones[i] == 0;
    CHECK(sync == 63);

    /* JT65A, sync tone 1500 Hz, -15 dB in 2500 Hz against noise sd 1000. */
    double sd = 1000.0, amp = sqrt(2.0 * sd * sd * 2500.0 / 6000.0 * pow(10.0, -1.5));
    double ph = 0.0, sym = 4096.0 / 11025.0, step = 11025.0 / 4096.0;
    unsigned x = 12345;
    for (int n = 0; n < RATE * 60; n++) {
        double t = n / (double)RATE - 1.0, v = 0.0;
        if (t >= 0.0 && t < 126 * sym) {
            int k = (int)(t / sym);
            v = amp * sin(ph);
            ph += 2.0 * M_PI * (1500.0 + tones[k] * step) / RATE;
        }
        /* Roughly Gaussian noise: sum of 12 uniforms. */
        double u = 0.0;
        for (int j = 0; j < 12; j++) {
            x = x * 1103515245u + 12345u;
            u += ((x >> 8) & 0xFFFF) / 65536.0;
        }
        v += sd * (u - 6.0);
        audio[n] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }

    CHECK(sbx_jt65_start(SBX_JT65_A, 300, 2400) == -1); /* area not held */
    CHECK(sbx_rxmode_claim(SBX_RXMODE_JT65) == 0);
    CHECK(sbx_jt65_start(SBX_JT65_A, 300, 2400) == 0);
    for (int n = 0; n < RATE * 60; n += 240) sbx_jt65_push(audio + n, 240);
    int nd = sbx_jt65_finish();
    CHECK(nd == 1);
    CHECK(sbx_rxmode_release(SBX_RXMODE_JT65) == 0);
    struct sbx_jt65_decode d;
    CHECK(sbx_jt65_decode(0, &d) == 0);
    CHECK(strcmp(d.text, msg) == 0);
    CHECK(d.freq_dhz > 14990 && d.freq_dhz < 15010);
    CHECK(d.dt_cs > -8 && d.dt_cs < 8);
    CHECK(d.snr_db > -18 && d.snr_db < -12);
    printf("decoded \"%s\" at %d.%d Hz, dt %d cs, %d dB\n", d.text, d.freq_dhz / 10, d.freq_dhz % 10, d.dt_cs, d.snr_db);

    char back[32];
    CHECK(sbx_jt65_check("cq k1abc fn20", back, sizeof back) == 1 && strcmp(back, "CQ K1ABC FN20") == 0);
    CHECK(sbx_jt65_check("tnx 73", back, sizeof back) == 0 && strcmp(back, "TNX 73") == 0);
    CHECK(sbx_jt65_check("NOT@SENDABLE", back, sizeof back) == -1);

    /* Frequency samples: count, and the first symbol (sync) at the offset. */
    CHECK(sbx_jt65_tx_start(msg, SBX_JT65_A, 1500) == 0);
    static int16_t buf[4096];
    long total = 0;
    int first = -1, n;
    while ((n = sbx_jt65_tx_next(buf, 4096)) > 0) {
        if (first < 0) first = buf[0];
        total += n;
    }
    CHECK(total == SBX_JT65_TX_SAMPLES);
    CHECK(first == 1500 * 8192 / 1000);
    CHECK(sbx_jt65_tx_symbols() == SBX_JT65_SYMBOLS);
    CHECK(sbx_jt65_seconds_to_start(61) == 0);

    if (fails) {
        printf("test_jt65: %d failed\n", fails);
        return 1;
    }
    printf("test_jt65: all passed\n");
    return 0;
}
