/* Host check of the AIS C interface the way the ShackBox firmware would
 * call it: a published type 1 sentence's payload is turned into an air
 * burst here (bytes bit-reversed for HDLC order, CRC-16, stuffing,
 * 24-bit training sequence, flags, NRZI, Gaussian-filtered FM at 2.4 kHz
 * deviation, a 400 Hz frequency error, 5 units a Hz, 48 kHz), pushed in
 * 480-sample blocks, and read back as fields and as the same sentence.
 *   make -C crates/shackbox-ffi/c test */
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "shackbox_ais.h"

#define RATE 48000
static const char *SENT = "!AIVDM,1,1,,B,177KQJ5000G?tO`K>RA1wUbN0TKH,0*5C\r\n";
static uint8_t bits[2000];
static int nbits;
static double lv[RATE];
static int16_t disc[RATE];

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

static uint8_t rev(uint8_t b)
{
    uint8_t r = 0;
    for (int k = 0; k < 8; k++)
        r = (uint8_t)((r << 1) | ((b >> k) & 1));
    return r;
}

int main(void)
{
    if (sbx_ais_init(16000) != -1) return 1;

    /* Payload "177KQJ5000G?tO`K>RA1wUbN0TKH" to 21 message bytes. */
    const char *p = "177KQJ5000G?tO`K>RA1wUbN0TKH";
    uint8_t msg[32] = {0};
    int nb = 0;
    for (const char *c = p; *c; c++) {
        int v = *c - 48;
        if (v > 40) v -= 8;
        for (int k = 5; k >= 0; k--, nb++)
            msg[nb / 8] |= (uint8_t)(((v >> k) & 1) << (7 - nb % 8));
    }
    int n = nb / 8;
    uint8_t air[40];
    for (int i = 0; i < n; i++) air[i] = rev(msg[i]);
    uint16_t fcs = crc_x25(air, n);
    air[n] = (uint8_t)fcs;
    air[n + 1] = (uint8_t)(fcs >> 8);

    for (int k = 0; k < 24; k++) bits[nbits++] = (uint8_t)(k & 1);
    for (int k = 0; k < 8; k++) bits[nbits++] = (0x7E >> k) & 1;
    int ones = 0;
    for (int i = 0; i < n + 2; i++)
        for (int k = 0; k < 8; k++) {
            int b = (air[i] >> k) & 1;
            bits[nbits++] = (uint8_t)b;
            if (b && ++ones == 5) { bits[nbits++] = 0; ones = 0; }
            else if (!b) ones = 0;
        }
    for (int k = 0; k < 8; k++) bits[nbits++] = (0x7E >> k) & 1;

    /* NRZI levels at 5 samples a bit, after 100 silent samples. */
    double level = 1.0;
    long lead = 100, len = lead + (long)nbits * 5;
    for (int i = 0; i < nbits; i++) {
        if (!bits[i]) level = -level;
        for (int s = 0; s < 5; s++) lv[lead + i * 5 + s] = level;
    }
    /* Gaussian filter, BT 0.4 (sigma in samples), +-2 bits. */
    double sg = sqrt(log(2.0)) / (2.0 * M_PI * 0.4) * 5.0, g[21], gs = 0;
    for (int k = -10; k <= 10; k++) { g[k + 10] = exp(-k * k / (2.0 * sg * sg)); gs += g[k + 10]; }
    for (long i = 0; i < len + 200; i++) {
        double a = 0;
        for (int k = -10; k <= 10; k++) {
            long j = i + k;
            a += g[k + 10] * ((j >= 0 && j < len) ? lv[j] : 0.0);
        }
        double f = (i >= lead && i < len) ? 2400.0 * a / gs + 400.0 : 0.0;
        disc[i] = (int16_t)(5.0 * f);
    }

    if (sbx_ais_init(RATE)) return 2;
    struct sbx_ais_msg m;
    char nmea[200];
    int got = 0;
    for (long i = 0; i < len + 200; i += 480) {
        sbx_ais_push(disc + i, (int)(len + 200 - i < 480 ? len + 200 - i : 480));
        while (sbx_ais_read(&m, nmea, (int)sizeof nmea, 'B', 0)) {
            got++;
            if (m.type != 1 || m.mmsi != 477553000u || !m.has_pos || m.status != 5 ||
                m.heading != 181 || m.cog != 510 || abs(m.lon + 73407499) > 2 ||
                abs(m.lat - 28549700) > 2 || strcmp(nmea, SENT) != 0) {
                printf("FAIL ais: type %d mmsi %u lon %d lat %d nmea %s\n", m.type, m.mmsi, m.lon,
                       m.lat, nmea);
                return 3;
            }
        }
    }
    struct sbx_ais_counts c;
    sbx_ais_counts(&c);
    if (got != 1 || c.frames != 1) {
        printf("FAIL ais: %d messages, %u frames\n", got, c.frames);
        return 4;
    }
    printf("PASS ais: MMSI %u at %.5f %.5f, sentence back as published\n", m.mmsi, m.lat / 600000.0,
           m.lon / 600000.0);
    return 0;
}
