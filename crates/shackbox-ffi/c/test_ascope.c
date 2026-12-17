/* Host check of the audio scope C interface the way the ShackBox
 * firmware would call it: a 700 Hz CW tone at 16 kHz, a 3 kHz span over
 * 240 columns; the peak column's frequency and level are checked.
 *   make -C crates/shackbox-ffi/c test */
#include <math.h>
#include <stdio.h>
#include "shackbox_ascope.h"

static int16_t a[16000];

int main(void)
{
    if (sbx_ascope_init(16000, 9000, 240, 0, 80, 1) != -1) return 1;
    if (sbx_ascope_init(16000, 3000, 240, 0, 80, 4)) return 2;
    for (int i = 0; i < 16000; i++)
        a[i] = (int16_t)(16384.0 * sin(2.0 * M_PI * 700.0 * i / 16000.0));
    uint8_t line[240];
    int lines = 0, n = 0;
    for (int i = 0; i < 16000; i += 320) {
        sbx_ascope_push(a + i, 320);
        int got = sbx_ascope_read_line(line, (int)sizeof line);
        if (got) { n = got; lines++; }
    }
    int best = 0;
    for (int c = 1; c < n; c++)
        if (line[c] > line[best]) best = c;
    int hz = sbx_ascope_column_hz(best);
    /* -6 dB of full scale over 80 dB: about 236. */
    if (n != 240 || lines < 10 || hz < 690 || hz > 710 || line[best] < 230 || line[best] > 242 || line[20] > 20) {
        printf("FAIL ascope: %d values, %d lines, peak %d Hz level %d\n", n, lines, hz, line[best]);
        return 3;
    }
    printf("PASS ascope: %d lines, peak at %d Hz, level %d of 255\n", lines, hz, line[best]);
    return 0;
}
