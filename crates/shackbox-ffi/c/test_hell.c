/* Host check of the Hell C interface the way the ShackBox firmware would call it: send
 * text, decode its audio, and count the lit pixels in the picture.
 *   make -C crates/shackbox-ffi/c test   (needs Open705's src/modes/modes.h) */
#include <stdio.h>
#include <string.h>
#include "modes.h"
#include "shackbox_hell.h"

int main(void)
{
    if (sbx_hell_rx_init(11025, 980) == 0) return 1;      /* refused */
    if (sbx_hell_rx_init(12000, 980)) return 2;
    if (sbx_hell_rx_init_speed(12000, 980, 2) == 0) return 20;  /* no such speed */
    if (sbx_hell_tx_speed(2) == 0 || sbx_hell_tx_speed(1) || sbx_hell_tx_speed(0)) return 21;
    if (sbx_hell_tx_config(980)) return 3;
    if (sbx_hell_tx_send("HI") != 2) return 4;
    sbx_hell_tx_start();

    static int16_t audio[12000 * 6];
    long n = 6000;                                  /* half a second of silence */
    int16_t buf[240];
    int got;
    while ((got = sbx_hell_tx_audio(buf, 240)) > 0) {
        for (int i = 0; i < got; i += 2)            /* 24 kHz to 12 kHz */
            if (n < (long)(sizeof audio / sizeof audio[0]) - 6000) audio[n++] = buf[i];
        if (got < 240) break;
    }
    n += 6000;
    int cols = 0, lit = 0;
    uint8_t c[7 * 8];
    for (long i = 0; i < n; i += 500) {
        long m = n - i < 500 ? n - i : 500;
        sbx_hell_rx_push(audio + i, (int)m);
        int k = sbx_hell_rx_read(c, 8);
        cols += k;
        for (int j = 0; j < k * 7; j++) if (c[j] > 127) lit++;
    }
    /* H has 17 lit pixels in the font and I has 11 (counted from the glyph
     * table); H's left stem (7) can be lost while the squelch opens. */
    if (cols < 13 || lit < 28 - 7 || lit > 28) {
        printf("FAIL: %d columns, %d lit pixels\n", cols, lit);
        return 5;
    }
    printf("PASS hell: %d columns, %d lit pixels through the C interface\n", cols, lit);
    return 0;
}
