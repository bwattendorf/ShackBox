/* Host check of the Olivia C interface the way the ShackBox firmware would
 * call it: queue text, take the transmit audio (band 40 Hz above the
 * receiver's centre), and decode it with sbx_olivia_rx_*; then the same
 * as the transmitter's frequency (sbx_olivia_tx_freq), FM-modulated here.
 *   make -C crates/shackbox-ffi/c test */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "shackbox_olivia.h"
#include "shackbox_rxmode.h"

int main(void)
{
    if (sbx_olivia_tx_send("x") != -1) return 2;              /* not configured */
    /* Transmit needs no claim; receive does. */
    if (sbx_olivia_rx_init(8, 500, 1500) != -1) return 17;    /* area not held */
    if (sbx_olivia_tx_config(8, 500, 12000, 1540, 8000)) return 18;
    if (sbx_rxmode_claim(SBX_RXMODE_OLIVIA) != 0) return 19;
    if (sbx_olivia_rx_thresholds(49, 30) != -1 || sbx_olivia_rx_thresholds(90, 54)) return 20;
    if (sbx_olivia_rx_init(8, 600, 1500) == 0) return 1;      /* refused */
    const char *text = "CQ CQ DE W1BAW W1BAW K\n";
    static int16_t audio[12000 * 60];
    static const int modes[][2] = { {8, 500}, {16, 500}, {32, 1000} };
    for (int m = 0; m < 3; m++) {
        int tones = modes[m][0], bw = modes[m][1];
        if (sbx_olivia_tx_config(tones, bw, 12000, 1540, 8000)) return 3;
        if (sbx_olivia_tx_send(text) != (int)strlen(text)) return 4;
        sbx_olivia_tx_start();
        sbx_olivia_tx_finish();
        long n = 12000;
        int got;
        while ((got = sbx_olivia_tx_audio(audio + n, 480)) > 0) {
            n += got;
            if (n > (long)(sizeof audio / sizeof audio[0]) - 12000 * 5) return 5;
            if (got < 480) break;
        }
        if (sbx_olivia_tx_active()) return 6;
        memset(audio + n, 0, 12000 * 5 * sizeof audio[0]);
        n += 12000 * 5;
        if (sbx_olivia_rx_init(tones, bw, 1500)) return 7;
        char out[64];
        int g = 0, locked = 0;
        for (long i = 0; i < n; i += 400) {
            long k = n - i < 400 ? n - i : 400;
            sbx_olivia_rx_push(audio + i, (int)k);
            locked |= sbx_olivia_rx_locked();
            g += sbx_olivia_rx_read(out + g, (int)sizeof out - 1 - g);
        }
        out[g] = 0;
        int off = sbx_olivia_rx_offset_dhz();
        struct sbx_olivia_counts c;
        sbx_olivia_rx_counts(&c);
        if (strcmp(out, text) != 0 || !locked || off < 400 - 157 || off > 400 + 157 || c.lost) {
            printf("FAIL olivia %d/%d: \"%s\" offset %d dHz\n", tones, bw, out, off);
            return 8;
        }
        printf("PASS olivia %d/%d: %d characters, %u blocks, offset %d.%d Hz, quality %d\n",
               tones, bw, g, c.blocks, off / 10, off % 10, sbx_olivia_rx_quality());
    }

    /* The same text as the transmitter's frequency (config at 24 kHz, Q15 of
     * 4000 Hz), FM-modulated here as the radio would, every
     * other sample to 12 kHz, decoded the same way. */
    static int16_t f[300];
    if (sbx_olivia_tx_config(16, 500, 12000, 1540, 8000)) return 9;
    sbx_olivia_tx_start();
    if (sbx_olivia_tx_freq(f, 300) != 0) return 10;             /* not at 24 kHz */
    sbx_olivia_tx_stop();
    if (sbx_olivia_tx_config(16, 500, 24000, 1540, 8000)) return 11;
    if (sbx_olivia_tx_send(text) != (int)strlen(text)) return 12;
    sbx_olivia_tx_start();
    sbx_olivia_tx_finish();
    memset(audio, 0, 12000 * sizeof audio[0]);
    long n = 12000, k = 0;
    double phase = 0;
    int got;
    while ((got = sbx_olivia_tx_freq(f, 300)) > 0) {
        for (int i = 0; i < got; i++, k++) {
            phase += 2 * 3.14159265358979 * (f[i] * 4000.0 / 32768.0) / 24000.0;
            if (k % 2 == 0) audio[n++] = (int16_t)(8000 * sin(phase));
        }
        if (n > (long)(sizeof audio / sizeof audio[0]) - 12000 * 5) return 13;
    }
    if (sbx_olivia_tx_active()) return 14;
    memset(audio + n, 0, 12000 * 5 * sizeof audio[0]);
    n += 12000 * 5;
    if (sbx_olivia_rx_init(16, 500, 1500)) return 15;
    char out[64];
    int g = 0;
    for (long i = 0; i < n; i += 400) {
        long m = n - i < 400 ? n - i : 400;
        sbx_olivia_rx_push(audio + i, (int)m);
        g += sbx_olivia_rx_read(out + g, (int)sizeof out - 1 - g);
    }
    out[g] = 0;
    if (strcmp(out, text) != 0) {
        printf("FAIL olivia 16/500 as frequency: \"%s\"\n", out);
        return 16;
    }
    printf("PASS olivia 16/500 as frequency: %d characters, %ld frequency samples\n", g, k);
    if (sbx_rxmode_release(SBX_RXMODE_OLIVIA) != 0) return 20;
    if (sbx_olivia_rx_init(16, 500, 1500) != -1) return 21;   /* released */
    return 0;
}
