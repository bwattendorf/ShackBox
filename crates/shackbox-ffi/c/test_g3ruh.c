/* Host check of the G3RUH 9600 C interface the way the ShackBox firmware
 * would call it: discriminator samples made here (an AX.25 UI frame,
 * HDLC, NRZI, G3RUH scrambler, a short low-pass, 3 kHz deviation at 5
 * units a Hz, a 900 Hz frequency error, a bit clock 500 ppm fast),
 * pushed in 480-sample blocks, read back as TNC2 text.
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <string.h>
#include "shackbox_g3ruh.h"

#define RATE 48000
static uint8_t bits[20000];
static int nbits;

static void put_addr(uint8_t *o, const char *call, int ssid, int last)
{
    for (int k = 0; k < 6; k++)
        o[k] = (uint8_t)((call[k] ? call[k] : ' ') << 1);
    o[6] = (uint8_t)(0x60 | (ssid << 1) | (last ? 1 : 0));
}

static uint16_t crc_x25(const uint8_t *d, int n)
{
    uint16_t c = 0xFFFF;
    for (int i = 0; i < n; i++) {
        c ^= d[i];
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? (uint16_t)((c >> 1) ^ 0x8408) : (uint16_t)(c >> 1);
    }
    return (uint16_t)~c;
}

static void flag(void)
{
    for (int k = 0; k < 8; k++)
        bits[nbits++] = (0x7E >> k) & 1;
}

static void frame(const uint8_t *f, int n)
{
    uint8_t b[300];
    memcpy(b, f, (size_t)n);
    uint16_t fcs = crc_x25(f, n);
    b[n] = (uint8_t)fcs;
    b[n + 1] = (uint8_t)(fcs >> 8);
    int ones = 0;
    for (int i = 0; i < n + 2; i++)
        for (int k = 0; k < 8; k++) {
            int bit = (b[i] >> k) & 1;
            bits[nbits++] = (uint8_t)bit;
            if (bit && ++ones == 5) {
                bits[nbits++] = 0;
                ones = 0;
            } else if (!bit) {
                ones = 0;
            }
        }
    for (int k = 0; k < 4; k++)
        flag();
}

static int16_t disc[RATE * 2];
static double nrz[RATE * 2];

int main(void)
{
    if (sbx_g3ruh_init(16000) != -1) return 1;
    if (sbx_g3ruh_read_frame((uint8_t *)disc, 10) != 0) return 2;

    uint8_t f[300];
    put_addr(f, "APZ", 0, 0);
    put_addr(f + 7, "N0CALL", 7, 1);
    f[14] = 0x03;
    f[15] = 0xF0;
    char info[200];
    for (int i = 0; i < 180; i++) info[i] = (char)('A' + i % 26);
    info[180] = 0;
    memcpy(f + 16, info, 180);
    int flen = 16 + 180;
    for (int k = 0; k < 40; k++)
        flag();
    for (int k = 0; k < 3; k++)
        frame(f, flen);

    /* NRZI then scrambler, NRZ at the sample rate. */
    uint32_t reg = 0;
    int level = 0, last_k = -1;
    double sym = 1.0, spb = (double)RATE / (9600.0 * 1.0005);
    long n = (long)(nbits * spb);
    for (long i = 0; i < n; i++) {
        int k = (int)(i / spb);
        if (k != last_k) {
            last_k = k;
            if (!bits[k]) level ^= 1;
            int s = (level ^ (int)(reg >> 11) ^ (int)(reg >> 16)) & 1;
            reg = ((reg << 1) | (uint32_t)s) & 0x1FFFF;
            sym = s ? 1.0 : -1.0;
        }
        nrz[i] = sym;
    }
    /* A 5-point triangular low-pass, deviation, frequency error. */
    for (long i = 0; i < n; i++) {
        double a = 0, w[5] = {1, 2, 3, 2, 1};
        for (int k = 0; k < 5; k++) {
            long j = i + k - 2;
            a += w[k] * (j < 0 ? nrz[0] : j >= n ? nrz[n - 1] : nrz[j]);
        }
        disc[i] = (int16_t)(5.0 * (3000.0 * a / 9.0 + 900.0));
    }

    if (sbx_g3ruh_init(RATE)) return 3;
    char text[400], want[400];
    snprintf(want, sizeof want, "N0CALL-7>APZ:%s", info);
    int got = 0, dcd = 0;
    for (long i = 0; i < n; i += 480) {
        sbx_g3ruh_push(disc + i, (int)(n - i < 480 ? n - i : 480));
        struct sbx_g3ruh_status s;
        sbx_g3ruh_status(&s);
        dcd |= s.dcd;
        int len;
        while ((len = sbx_g3ruh_read_tnc2(text, (int)sizeof text)) != 0) {
            if (len < 0 || strcmp(text, want) != 0) {
                printf("FAIL g3ruh: \"%s\" (%d)\n", text, len);
                return 4;
            }
            got++;
        }
    }
    struct sbx_g3ruh_status s;
    sbx_g3ruh_status(&s);
    /* A fast sender needs a negative correction of about 500 ppm. */
    if (got != 3 || !dcd || s.frames != 3 || s.clock_ppm > -200 || s.clock_ppm < -800 || s.dc < 2500) {
        printf("FAIL g3ruh: %d frames, dcd %d, clock %d ppm, dc %d\n", got, dcd, s.clock_ppm, s.dc);
        return 5;
    }
    printf("PASS g3ruh: %d frames as TNC2, clock %d ppm, dc %d, eye %d%%\n", got, s.clock_ppm, s.dc,
           s.eye_pct);
    return 0;
}
