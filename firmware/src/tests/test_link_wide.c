/* The digital modes' receive channel (dsp/armlink.c, the SHARC program's
 * own code) at 12.5 and at 20 kHz, with AIS through it into shackbox-modes'
 * decoder (#256): bursts made here from ITU-R M.1371 as test_ais_rx.c's, as
 * 48 kHz IQ with noise, a ship a little off frequency. The wide channel
 * hears somewhat more of the weak ones (12 dB) and no fewer strong ones:
 * measured 2026-12-31, about 1 dB, so the narrow one was not why a page
 * heard nothing; the word 5A switches it, and the narrow one is as it
 * was. The neighbour channel, 25 kHz away, is not let in. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host.h"
#include "../dsp/armlink.c"
#undef PI

int link_rate_word = 0x73020602, link_play_word, link_out;
static float in_x, in_y;

void rx_iq(const struct rx_frame *f, float *x, float *y)
{
    *x = in_x;
    *y = in_y;
}

static void none(const struct rx_setup *s) { }
static float nothing(const struct rx_frame *f) { return 0.0f; }
static float no_power(void) { return 0.0f; }
const struct rx_machine rx_ssb = { "SSB", none, nothing, no_power };

static double gauss(void)
{
    double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = rand() / (RAND_MAX + 1.0);

    return sqrt(-2.0 * log(u)) * cos(2 * M_PI * v);
}

static void channel(int wide_on)
{
    struct rx_setup s = { .mode = RX_DMR };

    link_wide_word(wide_on ? 0x5A000001 : 0x5A000000);
    rx_link.reset(&s);
}

/* the power left of a tone at @hz, dB */
static double tone(double hz)
{
    double p = 0;

    for (int n = 0; n < 4800; n++) {
        in_x = (float)(0.1 * cos(2 * M_PI * hz * n / 48000));
        in_y = (float)(0.1 * sin(2 * M_PI * hz * n / 48000));
        rx_link.frame(0);
        if (n >= 2400)
            p += rx_link.power();
    }
    return 10 * log10(p / 2400 / 0.01 + 1e-20);
}

#ifndef AIS_NO_LIB
#include "shackbox_ais.h"

/* ---- bursts made here from ITU-R M.1371 (as test_ais_rx.c's) ---- */
static uint8_t msg[64];                 /* the message, most significant bit first */
static int msg_bits;

static void put(uint32_t v, int n)
{
    for (int i = n - 1; i >= 0; i--, msg_bits++)
        if (v >> i & 1)
            msg[msg_bits / 8] |= (uint8_t)(0x80 >> (msg_bits % 8));
}

/* type 1 (class A) or 18 (class B), 168 bits */
static void make_report(int type, uint32_t mmsi, int32_t lat, int32_t lon, int sog, int cog)
{
    memset(msg, 0, sizeof msg);
    msg_bits = 0;
    put((uint32_t)type, 6);
    put(0, 2);
    put(mmsi, 30);
    if (type == 1) {
        put(0, 4);                      /* under way using engine */
        put(0x80, 8);                   /* no rate of turn */
    } else {
        put(0, 8);
    }
    put((uint32_t)sog, 10);
    put(0, 1);
    put((uint32_t)lon & 0x0FFFFFFF, 28);
    put((uint32_t)lat & 0x07FFFFFF, 27);
    put((uint32_t)cog, 12);
    put(511, 9);
    put(30, 6);
    if (type == 1) {
        put(0, 2);
        put(0, 3);
        put(0, 1);
        put(0, 19);
    } else {
        put(0, 2);
        put(1, 1);                      /* CS unit */
        put(0, 5);
        put(0, 1);
        put(0, 20);
    }
}

static uint8_t line[600];               /* the NRZ levels, a bit each */
static int nline;

static void make_line(void)
{
    uint8_t raw[400];
    int nraw = 0, ones = 0, level = 1;
    uint16_t crc = 0xFFFF;

    for (int i = 0; i < 24; i++)
        raw[nraw++] = (uint8_t)(i & 1);         /* training 0101... */
    for (int i = 0; i < 8; i++)
        raw[nraw++] = (uint8_t)(0x7E >> i & 1);
    for (int i = 0; i < msg_bits / 8; i++) {
        crc ^= msg[i];
        for (int k = 0; k < 8; k++)
            crc = crc & 1 ? (uint16_t)(crc >> 1 ^ 0x8408) : (uint16_t)(crc >> 1);
    }
    crc = (uint16_t)~crc;
    for (int i = 0; i < msg_bits / 8 + 2; i++) {
        uint8_t by = i < msg_bits / 8 ? msg[i] : (uint8_t)(i == msg_bits / 8 ? crc & 0xFF : crc >> 8);

        for (int k = 0; k < 8; k++) {           /* each byte least significant bit first */
            int bit = by >> k & 1;

            raw[nraw++] = (uint8_t)bit;
            ones = bit ? ones + 1 : 0;
            if (ones == 5) {                    /* stuffed */
                raw[nraw++] = 0;
                ones = 0;
            }
        }
    }
    for (int i = 0; i < 8; i++)
        raw[nraw++] = (uint8_t)(0x7E >> i & 1);
    for (int i = 0; i < 24; i++)
        raw[nraw++] = 0;                        /* buffer */
    nline = 0;
    for (int i = 0; i < 8; i++)
        line[nline++] = (uint8_t)level;         /* ramp up */
    for (int i = 0; i < nraw; i++) {            /* NRZI: a 0 changes the level */
        if (!raw[i])
            level = !level;
        line[nline++] = (uint8_t)level;
    }
}


/* @n ships heard of @n sent, the noise @cn dB under the carrier in 25 kHz,
 * the ships @off Hz off frequency */
static int ships(int n, double cn, double off)
{
    static struct sbx_ais_msg m;
    static char nmea[256];
    const double T = 1.0 / 9600, sigma = 0.8325546 / (2 * M_PI * 0.4 / T);
    double sd = 0.1 * sqrt(pow(10, -cn / 10) * 48.0 / 25.0 / 2);
    int got = 0, k16 = 0;
    int16_t b[256];

    srand(7);
    CHECK_EQ(sbx_ais_init(24000), 0);
    for (int i = 0; i < n; i++) {
        double ph = 0;
        int len;

        make_report(1, 100000001u + (uint32_t)i, 30000000 + i * 1000, -2700000 - i * 777, 100 + i, 1200 + i);
        make_line();
        len = (int)((nline + 20) * T * 48000);
        for (int s = 0; s < len; s++) {
            double t = s / 48000.0, f = 0;
            int k0 = (int)(t / T);

            for (int k = k0 - 4; k <= k0 + 4; k++) {
                double c = (k + 0.5) * T, a;

                if (k < 0)
                    continue;
                a = k < nline ? (line[k] ? 1 : -1) : 0;
                f += a * 0.5 * (erf((t - c + T / 2) / (1.41421356 * sigma)) - erf((t - c - T / 2) / (1.41421356 * sigma)));
            }
            ph += 2 * M_PI * (f * 2400 + off) / 48000;
            in_x = (float)((k0 < nline ? 0.1 * cos(ph) : 0) + sd * gauss());
            in_y = (float)((k0 < nline ? 0.1 * sin(ph) : 0) + sd * gauss());
            link_out = 0;
            rx_link.frame(0);
            if ((link_out >> 24 & 0xFF) == LINK_TAG_RX)
                b[k16++] = (int16_t)(link_out >> 8 & 0xFFFF);
            if (k16 == 256) {
                sbx_ais_push(b, k16);
                k16 = 0;
            }
        }
        while (sbx_ais_read(&m, nmea, sizeof nmea, 'A', 0) == 1)
            got += m.mmsi > 100000000 && m.mmsi <= 100000000u + (uint32_t)n;
    }
    return got;
}
#endif

int main(void)
{
    double near6, near8;

    channel(0);                         /* as it was: 12.5 kHz */
    CHECK(tone(5000) > -1);
    CHECK(tone(9000) < -40);
    channel(1);
    near6 = tone(6000);
    near8 = tone(9000);
    printf("wide: %.1f dB at 6 kHz, %.1f at 9, %.1f at 14, %.1f at 20\n", near6, near8, tone(14000), tone(20000));
    CHECK(near6 > -1 && near8 > -1);
    CHECK(tone(14000) < -40);
    CHECK(tone(20000) < -60);           /* the neighbour's near edge */
    channel(0);
    CHECK(tone(9000) < -40);            /* and back */
#ifdef AIS_NO_LIB
    printf("test_link_wide: AIS not run: no shackbox-modes PC build (SBX_MODES_HOST_LIB)\n");
#else
    {
        static const struct { int cn, n; } at[] = { { 21, 40 }, { 15, 40 }, { 12, 160 } };

        for (int i = 0; i < 3; i++) {
            int cn = at[i].cn, n = at[i].n;
            int a, w;

            channel(0);
            a = ships(n, cn, 500);
            channel(1);
            w = ships(n, cn, 500);
            printf("AIS at %2d dB: narrow %2d, wide %2d of %d\n", cn, a, w, n);
            CHECK(w >= a);
            if (cn >= 18)
                CHECK(w >= 38 && a >= 38);
            if (cn == 12)
                CHECK(w > a + n / 20);
        }
    }
#endif
    return check_done("test_link_wide");
}
