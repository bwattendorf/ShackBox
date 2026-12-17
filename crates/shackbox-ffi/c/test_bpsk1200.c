/* Host check of the 1200 bit/s BPSK C interface the way the ShackBox
 * firmware would call it: a test signal made here (an AX.25 UI frame,
 * HDLC, NRZI, G3RUH scrambler, BPSK on a 1950 Hz carrier drifting 60 Hz a
 * second), pushed in 480-sample blocks, read back as TNC2 text.
 *   make -C crates/shackbox-ffi/c test */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "shackbox_bpsk1200.h"

#define RATE 12000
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

static int16_t audio[RATE * 8];

int main(void)
{
    if (sbx_bpsk1200_init(11025, 1500, 1) != -1) return 1;
    if (sbx_bpsk1200_read_frame((uint8_t *)audio, 10) != 0) return 2;

    uint8_t f[100];
    put_addr(f, "CQ", 0, 0);
    put_addr(f + 7, "N0CALL", 11, 1);
    f[14] = 0x03;
    f[15] = 0xF0;
    const char *info = "TLM 123 456 789 BATT 7.4V";
    memcpy(f + 16, info, strlen(info));
    int flen = 16 + (int)strlen(info);
    for (int k = 0; k < 40; k++)
        flag();
    for (int k = 0; k < 3; k++)
        frame(f, flen);

    /* NRZI then scrambler, then BPSK. */
    uint32_t reg = 0;
    int level = 0;
    double ph = 0.3;
    long n = 0, lead = RATE / 20;
    for (long i = 0; i < lead; i++) audio[n++] = 0;
    double spb = (double)RATE / 1200.0;
    long nsig = (long)(nbits * spb);
    for (long i = 0; i < nsig; i++) {
        int k = (int)(i / spb);
        static int last_k = -1;
        static double sym = 1.0;
        if (k != last_k) {
            last_k = k;
            if (!bits[k]) level ^= 1;
            int s = (level ^ (int)(reg >> 11) ^ (int)(reg >> 16)) & 1;
            reg = ((reg << 1) | (uint32_t)s) & 0x1FFFF;
            sym = s ? 1.0 : -1.0;
        }
        double t = (double)i / RATE;
        ph += 2.0 * M_PI * (1950.0 + 60.0 * t) / RATE;
        audio[n++] = (int16_t)(9000.0 * sym * cos(ph));
    }
    for (long i = 0; i < lead; i++) audio[n++] = 0;

    if (sbx_bpsk1200_init(RATE, 1800, 1)) return 3;
    char text[400];
    int got = 0, locked = 0, off = 0;
    for (long i = 0; i < n; i += 480) {
        sbx_bpsk1200_push(audio + i, (int)(n - i < 480 ? n - i : 480));
        if (sbx_bpsk1200_locked()) {
            locked = 1;
            off = sbx_bpsk1200_offset_dhz();
        }
        int len;
        while ((len = sbx_bpsk1200_read_tnc2(text, (int)sizeof text)) != 0) {
            if (len < 0 || strcmp(text, "N0CALL-11>CQ:TLM 123 456 789 BATT 7.4V") != 0) {
                printf("FAIL bpsk1200: \"%s\" (%d)\n", text, len);
                return 4;
            }
            got++;
        }
    }
    struct sbx_bpsk1200_counts c;
    sbx_bpsk1200_counts(&c);
    /* The carrier ends 1950 + 60 x ~1.2 s, i.e. about 220 Hz above 1800. */
    if (got != 3 || !locked || c.frames != 3 || off < 2000 || off > 2400) {
        printf("FAIL bpsk1200: %d frames, locked %d, offset %d dHz\n", got, locked, off);
        return 5;
    }
    printf("PASS bpsk1200: %d frames as TNC2, last offset %d.%d Hz, %u symbols\n", got, off / 10,
           off % 10, c.symbols);
    return 0;
}
