/* Host check of the JT9 C interface: the 85 tone numbers from
 * sbx_jt9_encode, the audio made here (1 s into the minute, plus noise),
 * claim the work area, push, finish, read the decode; then the frequency
 * samples and the struct layout.
 *   make -C crates/shackbox-ffi/c test_jt9 && ./test_jt9 */
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "shackbox_jt9.h"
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
    CHECK(sizeof(struct sbx_jt9_decode) == 32);
    CHECK(offsetof(struct sbx_jt9_decode, freq_dhz) == 24);
    CHECK(offsetof(struct sbx_jt9_decode, dt_cs) == 30);

    const char *msg = "W9XYZ K1ABC R-12";
    uint8_t tones[SBX_JT9_SYMBOLS];
    CHECK(sbx_jt9_encode(msg, tones) == 0);
    int sync = 0;
    for (int i = 0; i < SBX_JT9_SYMBOLS; i++) sync += tones[i] == 0;
    CHECK(sync == 16);

    /* Sync tone 1800 Hz, -18 dB in 2500 Hz against noise sd 1000. */
    double sd = 1000.0, amp = sqrt(2.0 * sd * sd * 2500.0 / 6000.0 * pow(10.0, -1.8));
    double ph = 0.0;
    unsigned x = 4242;
    for (int n = 0; n < RATE * 60; n++) {
        double v = 0.0;
        int m = n - RATE;
        if (m >= 0 && m < SBX_JT9_SYMBOLS * 6912) {
            v = amp * sin(ph);
            ph += 2.0 * M_PI * (1800.0 + tones[m / 6912] * 12000.0 / 6912.0) / RATE;
        }
        double u = 0.0;
        for (int j = 0; j < 12; j++) {
            x = x * 1103515245u + 12345u;
            u += ((x >> 8) & 0xFFFF) / 65536.0;
        }
        v += sd * (u - 6.0);
        audio[n] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }

    CHECK(sbx_jt9_start(1000, 2500) == -1);
    CHECK(sbx_rxmode_claim(SBX_RXMODE_JT9) == 0);
    CHECK(sbx_jt9_start(1000, 2500) == 0);
    for (int n = 0; n < RATE * 60; n += 240) sbx_jt9_push(audio + n, 240);
    CHECK(sbx_jt9_finish() == 1);
    CHECK(sbx_rxmode_release(SBX_RXMODE_JT9) == 0);
    struct sbx_jt9_decode d;
    CHECK(sbx_jt9_decode(0, &d) == 0);
    CHECK(strcmp(d.text, msg) == 0);
    CHECK(d.freq_dhz > 17994 && d.freq_dhz < 18006);
    CHECK(d.dt_cs > -10 && d.dt_cs < 10);
    CHECK(d.snr_db > -21 && d.snr_db < -15);
    printf("decoded \"%s\" at %d.%d Hz, dt %d cs, %d dB\n", d.text, d.freq_dhz / 10, d.freq_dhz % 10, d.dt_cs, d.snr_db);

    CHECK(sbx_jt9_tx_start(msg, 1800) == 0);
    static int16_t buf[4096];
    long total = 0;
    int first = -1, n;
    while ((n = sbx_jt9_tx_next(buf, 4096)) > 0) {
        if (first < 0) first = buf[0];
        total += n;
    }
    CHECK(total == SBX_JT9_TX_SAMPLES);
    CHECK(first == 1800 * 8192 / 1000);
    CHECK(sbx_jt9_tx_symbols() == SBX_JT9_SYMBOLS);

    if (fails) {
        printf("test_jt9: %d failed\n", fails);
        return 1;
    }
    printf("test_jt9: all passed\n");
    return 0;
}
