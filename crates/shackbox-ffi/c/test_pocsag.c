/* Host check of the POCSAG C interface the way the ShackBox firmware
 * would call it: a page made here (preamble, sync, an address codeword in
 * its frame, alphanumeric message codewords, idle fill; BCH(31,21) and
 * parity; FSK at 1200 bit/s, 4.5 kHz deviation at 5 units a Hz, inverted,
 * a 700 Hz frequency error, 24 kHz), pushed in 480-sample blocks with all
 * three bit rates listening, then read back.
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <string.h>
#include "shackbox_pocsag.h"

#define RATE 24000
static uint32_t cws[64];
static int ncw;
static int16_t disc[RATE * 2];

static uint32_t encode(uint32_t info)
{
    uint32_t r = (info & 0x1FFFFF) << 10;
    for (int k = 30; k >= 10; k--)
        if (r & (1u << k)) r ^= 0x769u << (k - 10);
    uint32_t cw = ((info & 0x1FFFFF) << 11) | ((r & 0x3FF) << 1);
    return cw | (uint32_t)(__builtin_popcount(cw) & 1);
}

int main(void)
{
    if (sbx_pocsag_init(RATE, 600) != -1) return 1;
    if (sbx_pocsag_init(8000, 0) != -1) return 2;

    const char *text = "QRV 146.52 AT 1900 - N0CALL";
    uint32_t ric = 1234565; /* frame 5 */
    uint32_t slots[32];
    int ns = 0;
    while (ns != 2 * 5) slots[ns++] = 0x7A89C197u;
    slots[ns++] = encode(((ric >> 3) << 2) | 3);
    /* 7-bit characters least significant bit first, then EOT. */
    uint32_t acc = 0;
    int nb = 0;
    size_t tl = strlen(text);
    for (size_t i = 0; i <= tl; i++) {
        int c = i < tl ? text[i] : 0x04;
        for (int k = 0; k < 7; k++) {
            acc = (acc << 1) | (uint32_t)((c >> k) & 1);
            if (++nb == 20) { slots[ns++] = encode((1u << 20) | acc); acc = 0; nb = 0; }
        }
    }
    if (nb) slots[ns++] = encode((1u << 20) | (acc << (20 - nb)));
    while (ns % 16) slots[ns++] = 0x7A89C197u;
    for (int b = 0; b < ns; b += 16) {
        cws[ncw++] = 0x7CD215D8u;
        for (int k = 0; k < 16; k++) cws[ncw++] = slots[b + k];
    }

    long n = 480;
    int bits[4000], nbits = 0;
    for (int k = 0; k < 576; k++) bits[nbits++] = (k + 1) & 1;
    for (int i = 0; i < ncw; i++)
        for (int k = 31; k >= 0; k--) bits[nbits++] = (int)((cws[i] >> k) & 1);
    for (long i = 0; i < (long)nbits * 20; i++) {
        double f = (bits[i / 20] ? -4500.0 : 4500.0) + 700.0;
        disc[n++] = (int16_t)(5.0 * f);
    }
    n += 480;

    if (sbx_pocsag_init(RATE, 0)) return 3;
    struct sbx_pocsag_msg m;
    int got = 0;
    for (long i = 0; i < n; i += 480) {
        sbx_pocsag_push(disc + i, 480);
        while (sbx_pocsag_read(&m)) {
            got++;
            if (m.ric != ric || m.function != 3 || m.kind != 2 || m.baud != 1200 ||
                strcmp(m.text, text) != 0 || m.bad_codewords != 0) {
                printf("FAIL pocsag: ric %u fn %d kind %d baud %d \"%s\"\n", m.ric, m.function, m.kind,
                       m.baud, m.text);
                return 4;
            }
        }
    }
    sbx_pocsag_flush();
    while (sbx_pocsag_read(&m)) got++;
    struct sbx_pocsag_counts c;
    sbx_pocsag_counts(&c);
    if (got != 1 || c.messages != 1) {
        printf("FAIL pocsag: %d pages, %u messages\n", got, c.messages);
        return 5;
    }
    printf("PASS pocsag: RIC %u at %d bit/s: \"%s\"\n", m.ric, m.baud, m.text);
    return 0;
}
