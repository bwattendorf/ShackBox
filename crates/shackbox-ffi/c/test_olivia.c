/* Host check of the Olivia C interface the way the ShackBox firmware would
 * call it: queue text, take the transmit audio (band 40 Hz above the
 * receiver's centre), and decode it with sbx_olivia_rx_*.
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <string.h>
#include "shackbox_olivia.h"

int main(void)
{
    if (sbx_olivia_rx_init(8, 600, 1500) == 0) return 1;      /* refused */
    if (sbx_olivia_tx_send("x") != -1) return 2;              /* not configured */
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
    return 0;
}
