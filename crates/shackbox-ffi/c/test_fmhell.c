/* Host check of the FM Hell C interface the way the ShackBox firmware would call it: the
 * dv_mode's own transmit hooks, its frequency turned into discriminator
 * samples, and the dv_mode's receive hook reading the picture.
 *   make -C crates/shackbox-ffi/c test   (needs Open705's src/modes/modes.h) */
#include <stdio.h>
#include "modes.h"
#include "shackbox_fmhell.h"

extern const struct dv_mode dv_fmhell;

int main(void)
{
    if (sbx_fmhell_rx_init(5, 0) == 0) return 1;       /* refused */
    if (sbx_fmhell_rx_speed(2) == 0 || sbx_fmhell_tx_speed(2) == 0) return 20;  /* no such speed */
    if (sbx_fmhell_rx_speed(0) || sbx_fmhell_tx_speed(0)) return 21;            /* Feld */
    if (sbx_fmhell_rx_init(300, 0)) return 2;
    if (sbx_fmhell_tx_config(300, 0)) return 3;
    if (sbx_fmhell_tx_send("HI") != 2) return 4;
    dv_fmhell.rx_start();
    dv_fmhell.tx_start();

    static int16_t disc[24000 * 4];
    long n = 12000;                                     /* half a second of blank */
    for (long i = 0; i < n; i++) disc[i] = -150 * 5;
    int16_t out[LINK_TX_PER];
    while (dv_fmhell.tx_sample(0, out) == 1)
        for (int i = 0; i < LINK_TX_PER; i++)           /* Q15 of 4000 Hz to 5 units a Hz */
            if (n < (long)(sizeof disc / sizeof disc[0]) - 12000)
                disc[n++] = (int16_t)((long)out[i] * 4000 * 5 / 32768);
    for (long i = 0; i < 12000; i++) disc[n++] = -150 * 5;

    int cols = 0, lit = 0;
    uint8_t c[7 * 8];
    for (long i = 0; i < n; i += 500) {
        long m = n - i < 500 ? n - i : 500;
        dv_fmhell.rx_samples(disc + i, (int)m);
        int k = sbx_fmhell_rx_read(c, 8);
        cols += k;
        for (int j = 0; j < k * 7; j++) if (c[j] > 127) lit++;
    }
    /* H has 17 lit pixels in the font and I has 11; H's left stem (7) can be
     * lost while the receiver opens. */
    if (cols < 13 || lit < 28 - 7 || lit > 28) {
        printf("FAIL: %d columns, %d lit pixels\n", cols, lit);
        return 5;
    }
    printf("PASS fmhell: %d columns, %d lit pixels through the C interface\n", cols, lit);
    return 0;
}
