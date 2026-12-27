/* Test only: an MSK144 ping, for the host tests of the receiver (this
 * folder's test_msk144.c, firmware's test_weak_app.c). The message and its
 * CRC are real; the 38 parity bits are arbitrary (not known, and ignored by
 * the receiver), so this is not a valid transmission: never send it.
 * Include after shackbox_ft8.h, whose encoder gives the message's 77 bits. */
#ifndef MSK_PING_H
#define MSK_PING_H

#include <math.h>
#include <stdint.h>

#define MSK_PING_LEN(frames) ((frames) * 864 + 6)

/* @frames frames of @text at @hz (1500 nominal), peak @amp, 12 kHz, into
 * @out (MSK_PING_LEN(frames)); the samples, or -1 for a text not packed */
static int msk_ping(const char *text, int frames, double hz, double amp, int16_t *out)
{
    static const uint8_t sync[8] = { 0, 1, 1, 1, 0, 0, 1, 0 };
    static const uint8_t gray[8] = { 0, 1, 3, 2, 5, 6, 4, 7 };  /* FT8: bits to tone */
    uint8_t tone[79], d[128], f[144];
    const double pi = 3.14159265358979323846;
    unsigned crc = 0;
    int bits = frames * 144;

    if (sbx_ft8_encode(text, tone) != 0)
        return -1;
    for (int i = 0; i < 128; i++)       /* the parity: anything */
        d[i] = (uint8_t)(i * i / 3 % 2);
    for (int i = 0; i < 77; i++) {      /* the message: FT8's first data symbols */
        int v = 0;

        while (gray[v] != tone[7 + i / 3])
            v++;
        d[i] = (uint8_t)(v >> (2 - i % 3) & 1);
    }
    for (int i = 0; i < 83; i++) {      /* CRC-13, 0x15D7, over it and six zeros */
        unsigned top = (crc >> 12 & 1u) ^ (i < 77 ? d[i] : 0u);

        crc = (crc << 1 & 0x1FFFu) ^ (top ? 0x15D7u : 0u);
    }
    for (int i = 0; i < 13; i++)
        d[77 + i] = (uint8_t)(crc >> (12 - i) & 1u);
    for (int i = 0; i < 144; i++)
        f[i] = i < 8 ? sync[i] : i < 56 ? d[i - 8] : i < 64 ? sync[i - 56] : d[i - 16];
    for (int n = 0; n < MSK_PING_LEN(frames); n++) {
        double iq[2] = { 0, 0 };        /* even bits on Q [0], odd on I [1] */

        for (int k = n / 6 - 1; k <= n / 6; k++)
            if (k >= 0 && k < bits)
                iq[k % 2] += (f[k % 144] ? 1 : -1) * sin(pi * (n - 6 * k) / 12.0);
        out[n] = (int16_t)(amp * (iq[1] * cos(2 * pi * hz * n / 12000.0) - iq[0] * sin(2 * pi * hz * n / 12000.0)));
    }
    return MSK_PING_LEN(frames);
}

#endif
