/* Host check of the 2G ALE C interface the way the ShackBox firmware would
 * call it: a call made here (words -> extended Golay (24,12) on each half ->
 * interleave + stuff -> three copies -> 49 Gray-mapped 8-FSK tones, phase
 * continuous at 12 kHz), pushed in blocks, then the heard-stations list read
 * back. The ALE encoding is reimplemented here independently of the Rust
 * receiver (FED-STD-1045A / NTIA 96-327).
 *   make -C crates/shackbox-ffi/c test */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "shackbox_ale.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define RATE 12000
#define L (RATE / 125) /* 96 samples a symbol */

static const int FREQ[8] = {750, 1000, 1500, 1250, 2500, 2250, 1750, 2000};

static unsigned golay_encode(unsigned d) /* 12 data bits -> 24-bit codeword */
{
    d &= 0xFFF;
    unsigned x = d << 11;
    for (int k = 22; k >= 11; k--)
        if (x & (1u << k)) x ^= 0xAE3u << (k - 11);
    unsigned c23 = (d << 11) | (x & 0x7FF);
    unsigned overall = (unsigned)(__builtin_popcount(c23) & 1);
    return (c23 << 1) | overall;
}

/* One 24-bit word -> 49 tribit tone values (0..7). */
static void word_tones(unsigned word24, unsigned char tones[49])
{
    unsigned a = golay_encode((word24 >> 12) & 0xFFF);
    unsigned b = golay_encode(word24 & 0xFFF) ^ 0xFFF;  /* G13..G24 inverted */
    unsigned char w49[49];
    for (int k = 0; k < 24; k++) {
        w49[2 * k] = (unsigned char)((a >> (23 - k)) & 1);
        w49[2 * k + 1] = (unsigned char)((b >> (23 - k)) & 1);
    }
    w49[48] = 0;
    unsigned char stream[147];
    for (int c = 0; c < 3; c++) memcpy(stream + c * 49, w49, 49);
    for (int t = 0; t < 49; t++)
        tones[t] = (unsigned char)((stream[3 * t] << 2) | (stream[3 * t + 1] << 1) | stream[3 * t + 2]);
}

static unsigned mk_word(int pre, const char *c)
{
    return ((unsigned)(pre & 7) << 21) | ((unsigned)(c[0] & 0x7F) << 14) |
           ((unsigned)(c[1] & 0x7F) << 7) | (unsigned)(c[2] & 0x7F);
}

static int16_t audio[RATE * 20];
static long nsamp;

static void add_tones(const unsigned char *tones, int n, double *ph)
{
    for (int i = 0; i < n; i++) {
        double f = FREQ[tones[i]];
        for (int s = 0; s < L; s++) {
            *ph += 2.0 * M_PI * f / RATE;
            if (nsamp < (long)(sizeof audio / sizeof audio[0]))
                audio[nsamp++] = (int16_t)(9000.0 * sin(*ph));
        }
    }
}

int main(void)
{
    /* refuse a bad rate and a missing work area */
    if (sbx_ale_rx_init(12000) != -1) return 1; /* no work area yet */

    static unsigned char mem[1 << 16];
    unsigned need = sbx_ale_work_size();
    if (need > sizeof mem) return 2;
    if (sbx_ale_work_init(mem, need) != 0) return 3;
    if (sbx_ale_rx_init(11025) != -1) return 4; /* not a multiple of 125 */
    if (sbx_ale_rx_init(RATE) != 0) return 5;

    /* a call: TO W1A, THIS IS K0B, THIS WAS K0B */
    const unsigned words[3] = {
        mk_word(SBX_ALE_TO, "W1A"),
        mk_word(SBX_ALE_TIS, "K0B"),
        mk_word(SBX_ALE_TWAS, "K0B"),
    };
    double ph = 0.0;
    nsamp = 0;
    unsigned char lead[24];
    for (int i = 0; i < 24; i++) lead[i] = (unsigned char)(i % 8);
    add_tones(lead, 24, &ph);
    for (int w = 0; w < 3; w++) {
        unsigned char tones[49];
        word_tones(words[w], tones);
        add_tones(tones, 49, &ph);
    }
    /* trailing silence so the last section flushes */
    static unsigned char zero[70];
    add_tones(zero, 70, &ph);

    /* push in 512-sample blocks */
    for (long i = 0; i < nsamp; i += 512) {
        int n = (int)((nsamp - i) < 512 ? (nsamp - i) : 512);
        sbx_ale_rx_push(audio + i, n);
    }
    sbx_ale_flush();

    if (sbx_ale_words() < 3) {
        printf("FAIL words %u\n", sbx_ale_words());
        return 6;
    }
    int n = sbx_ale_heard_count();
    int w1a = 0, k0b = 0;
    for (int i = 0; i < n; i++) {
        struct sbx_ale_heard h;
        char call[16];
        if (sbx_ale_heard_get(i, &h, call, sizeof call) != 1) return 7;
        if (strcmp(call, "W1A") == 0) {
            w1a = 1;
            if (h.kind != SBX_ALE_TO) { printf("FAIL W1A kind %u\n", h.kind); return 8; }
        }
        if (strcmp(call, "K0B") == 0) k0b = 1;
    }
    if (!w1a || !k0b) {
        printf("FAIL heard W1A=%d K0B=%d of %d\n", w1a, k0b, n);
        return 9;
    }

    int kind = -1;
    char chars[3];
    if (sbx_ale_last_word(&kind, chars) != 1) return 10;

    char name[8];
    if (sbx_ale_type_name(SBX_ALE_TO, name, sizeof name) != 2 || strcmp(name, "TO") != 0) return 11;

    /* null arguments are safe */
    sbx_ale_rx_push(NULL, 10);
    if (sbx_ale_heard_get(0, NULL, chars, 3) != 0) return 12;
    if (sbx_ale_last_word(NULL, chars) != 0) return 13;

    printf("PASS ALE: %u words, heard W1A (TO) and K0B, %d stations\n", sbx_ale_words(), n);
    sbx_ale_work_done();
    return 0;
}
