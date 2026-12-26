/* psk_dec.c (PSK31 / PSK63 receive, the C port of the library's
 * crates/psk): the Varicode table's known values and rules, then text
 * through tests/host/psk_gen.c's signal: every character, both modes, the
 * AFC from an offset and along a drift, idle and steady carrier, noise
 * alone, a noisy signal, the IMD reading. */
#include <math.h>
#include "host.h"
#include "psk_dec.h"
#include "psk_gen.h"

static char got[4096];
static int ngot;

static void put(int c, void *ctx)
{
    (void)ctx;
    if (ngot < (int)sizeof got - 1)
        got[ngot++] = (char)c;
    got[ngot] = 0;
}

static uint32_t rng = 12345;

static double gauss(void)
{
    double s = 0;

    for (int i = 0; i < 12; i++) {
        rng = rng * 1664525u + 1013904223u;
        s += (rng >> 8) / 16777216.0;
    }
    return s - 6;
}

/* @secs of @g (plus noise of @sigma) through @d, in 160-sample blocks */
static void run(struct psk_dec *d, struct psk_gen *g, double secs, double sigma)
{
    int16_t x[160];
    long n = (long)(secs * 8000);

    for (long i = 0; i < n; i += 160) {
        for (int j = 0; j < 160; j++) {
            double v = (g ? psk_gen_next(g) : 0) + sigma * gauss();

            x[j] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
        psk_dec_push(d, x, 160, put, 0);
    }
}

/* @text somewhere in what was decoded */
static int found(const char *text)
{
    for (int i = 0; got[i]; i++) {
        int k = 0;

        while (text[k] && got[i + k] == text[k])
            k++;
        if (!text[k])
            return 1;
    }
    return 0;
}

static void test_varicode(void)
{
    static const struct { int c; uint16_t v; } known[] = {
        { ' ', 0x1 }, { 'e', 0x3 }, { 't', 0x5 }, { 'o', 0x7 }, { 'a', 0xB }, { 'i', 0xD },
        { 'n', 0xF }, { '\r', 0x1F }, { '\n', 0x1D }, { 'E', 0x77 }, { 'I', 0x7F }, { 'p', 0x3F },
        { 'Y', 0x17B }, { 'Z', 0x2AD }, { '[', 0x1F7 }, { '`', 0x2DF }, { 0, 0x2AB }, { 127, 0x3B5 },
    };
    int dup = 0;

    for (unsigned i = 0; i < sizeof known / sizeof known[0]; i++)
        CHECK_EQ(psk_varicode(known[i].c), known[i].v);
    for (int c = 0; c < 128; c++) {
        uint16_t v = psk_varicode(c);
        int n = 0;

        while (v >> n)
            n++;
        CHECK(n >= 1 && n <= 10);
        CHECK(v & 1);                                   /* ends with a 1 */
        for (int b = 0; b + 1 < n; b++)
            if (!(v >> b & 1) && !(v >> (b + 1) & 1))
                dup++;                                  /* "00" inside */
        CHECK_EQ(psk_varicode_char(v), c);
    }
    CHECK_EQ(dup, 0);
    CHECK_EQ(psk_varicode(128), 0);
    CHECK_EQ(psk_varicode_char(0), -1);
}

static void test_every_character(void)
{
    static char all[129];
    struct psk_dec d;
    struct psk_gen g;

    for (int c = 1; c < 128; c++)
        all[c - 1] = (char)c;
    for (int m = PSK_DEC_31; m <= PSK_DEC_63; m++) {
        CHECK_EQ(psk_dec_init(&d, 8000, m, 1500), 0);
        psk_gen_init(&g, 8000, m == PSK_DEC_63 ? 62.5 : 31.25, 1500, 8000, all, 64);
        ngot = 0;
        got[0] = 0;
        run(&d, &g, m == PSK_DEC_63 ? 25 : 50, 0);
        CHECK(found(all));
    }
}

static void test_refused(void)
{
    struct psk_dec d;

    CHECK_EQ(psk_dec_init(&d, 11025, PSK_DEC_31, 1000), -1);
    CHECK_EQ(psk_dec_init(&d, 8000, PSK_DEC_125, 1000), 0);     /* PSK125 is a mode now */
    CHECK_EQ(psk_dec_init(&d, 8000, 3, 1000), -1);              /* 3 is still none */
    CHECK_EQ(psk_dec_init(&d, 8000, PSK_DEC_31, 50), -1);
    CHECK_EQ(psk_dec_init(&d, 8000, PSK_DEC_31, 3950), -1);
}

static const char text[] = "CQ CQ de W1BAW W1BAW pse k\r\n";

/* tuned off by @off Hz: the AFC finds the signal; without it, garbage */
static void test_afc(void)
{
    static const double offs[] = { -18, -9, -3, 3, 9, 18 };
    struct psk_dec d;
    struct psk_gen g;

    for (unsigned i = 0; i < sizeof offs / sizeof offs[0]; i++) {
        psk_dec_init(&d, 8000, PSK_DEC_31, 1200);
        psk_gen_init(&g, 8000, 31.25, 1200 + offs[i], 8000, text, 64);
        ngot = 0;
        got[0] = 0;
        run(&d, &g, 14, 0);
        CHECK(found(text));
        CHECK(fabs(psk_dec_freq_centihz(&d) / 100.0 - (1200 + offs[i])) < 0.3);
    }
    psk_dec_init(&d, 8000, PSK_DEC_31, 1200);
    psk_dec_set_afc(&d, 0);
    psk_gen_init(&g, 8000, 31.25, 1209, 8000, text, 64);
    ngot = 0;
    got[0] = 0;
    run(&d, &g, 14, 0);
    CHECK(!found(text));
    CHECK_EQ(psk_dec_freq_centihz(&d), 120000);
}

/* 1 Hz a second for half a minute, the tuning moved to the AFC's as a
 * page does: followed, about 1.6 s behind (the loop's time constant); left
 * alone the AFC stops at its range */
static void test_drift(void)
{
    struct psk_dec d;
    struct psk_gen g;
    double lag;

    for (int recentre = 0; recentre < 2; recentre++) {
        psk_dec_init(&d, 8000, PSK_DEC_31, 1000);
        psk_gen_init(&g, 8000, 31.25, 1000, 8000, text, 16);
        g.drift = 1;
        ngot = 0;
        got[0] = 0;
        for (int s = 0; s < 30; s++) {
            run(&d, &g, 1, 0);
            if (recentre)
                psk_dec_recentre(&d);
        }
        lag = g.freq - psk_dec_freq_centihz(&d) / 100.0;
        if (recentre) {
            CHECK(lag > 0 && lag < 2);
            CHECK(found(text));
        } else {
            CHECK(fabs(psk_dec_freq_centihz(&d) - (1000 + 0.8 * 31.25) * 100) < 1);
        }
    }
}

/* idle prints nothing and opens the squelch; steady carrier prints nothing;
 * noise alone stays shut */
static void test_idle_carrier_noise(void)
{
    struct psk_dec d;
    struct psk_gen g;

    for (int m = PSK_DEC_31; m <= PSK_DEC_63; m++) {
        psk_dec_init(&d, 8000, m, 1200);
        psk_gen_init(&g, 8000, m == PSK_DEC_63 ? 62.5 : 31.25, 1200, 8000, "", 1000);
        ngot = 0;
        run(&d, &g, 8, 0);
        CHECK_EQ(ngot, 0);
        CHECK(psk_dec_quality(&d) > 90 && d.open);
    }
    psk_dec_init(&d, 8000, PSK_DEC_31, 1200);
    {
        int16_t x[160];
        double ph = 0;

        ngot = 0;
        for (int i = 0; i < 8000 * 8 / 160; i++) {
            for (int j = 0; j < 160; j++, ph += 2 * M_PI * 1200 / 8000)
                x[j] = (int16_t)(8000 * cos(ph));
            psk_dec_push(&d, x, 160, put, 0);
        }
        CHECK_EQ(ngot, 0);
    }
    for (int m = PSK_DEC_31; m <= PSK_DEC_63; m++) {
        psk_dec_init(&d, 8000, m, 1500);
        ngot = 0;
        run(&d, 0, 60, 3000);
        CHECK(ngot <= 2);
        psk_dec_init(&d, 8000, m, 1500);
        psk_dec_set_squelch(&d, 0);     /* open: the same noise is junk */
        ngot = 0;
        run(&d, 0, 60, 3000);
        CHECK(ngot > 20);
    }
}

/* -6 dB in 3 kHz (the signal's mean power against the noise in 3 kHz):
 * the text read, as the library's sweep has it clean there */
static void test_noise(void)
{
    struct psk_dec d;
    struct psk_gen g;
    double amp = 8000, p = amp * amp * 0.4;   /* about the mean power of text */
    double sigma = sqrt(p / pow(10, -6 / 10.0) * 4000 / 3000);

    psk_dec_init(&d, 8000, PSK_DEC_31, 1502);
    psk_gen_init(&g, 8000, 31.25, 1500, amp, text, 64);
    ngot = 0;
    got[0] = 0;
    run(&d, &g, 20, sigma);
    CHECK(found(text));
}

/* idle with third-order products 26 dB down: read within a dB */
static void test_imd(void)
{
    struct psk_dec d;
    int16_t x[160];
    double t = 0, r = pow(10, -26 / 20.0), b = 31.25 / 2;
    int db10 = 0;

    psk_dec_init(&d, 8000, PSK_DEC_31, 1500);
    CHECK_EQ(psk_dec_imd(&d, &db10), PSK_IMD_NONE);
    for (int i = 0; i < 8000 * 6 / 160; i++) {
        for (int j = 0; j < 160; j++, t += 1.0 / 8000) {
            double w = 2 * M_PI;

            x[j] = (int16_t)(4000 * (cos(w * (1500 - b) * t) + cos(w * (1500 + b) * t) +
                                     r * (cos(w * (1500 - 3 * b) * t) + cos(w * (1500 + 3 * b) * t))));
        }
        psk_dec_push(&d, x, 160, put, 0);
    }
    CHECK_EQ(psk_dec_imd(&d, &db10), PSK_IMD_READ);
    CHECK(db10 > -270 && db10 < -250);
    /* clean idle straight after text: far down (no block with text in it
     * taken for idle) */
    for (int idle = 40; idle < 80; idle += 3) {
        struct psk_gen g;
        int bits = 64;                  /* the idle before, then the text's */

        for (const char *c = text; *c; c++) {
            for (uint16_t v = psk_varicode(*c); v; v >>= 1)
                bits++;
            bits += 2;
        }
        psk_dec_init(&d, 8000, PSK_DEC_31, 1500);
        psk_gen_init(&g, 8000, 31.25, 1500, 8000, text, 200);
        run(&d, &g, (bits + idle) / 31.25, 0);
        CHECK_EQ(psk_dec_imd(&d, &db10), PSK_IMD_READ);
        CHECK(db10 < -400);
    }
}

/* PSK125 (job 02): the same Varicode at 125 baud decodes. Run last so its
 * signal generation does not shift the shared noise stream the tests above
 * use (run() evaluates gauss() even at sigma 0). */
static void test_psk125(void)
{
    static char all[129];
    struct psk_dec d;
    struct psk_gen g;

    for (int c = 1; c < 128; c++)
        all[c - 1] = (char)c;
    CHECK_EQ(psk_dec_init(&d, 8000, PSK_DEC_125, 1500), 0);
    psk_gen_init(&g, 8000, 125.0, 1500, 8000, all, 64);
    ngot = 0;
    got[0] = 0;
    run(&d, &g, 14, 0);
    CHECK(found(all));
}

int main(void)
{
    test_varicode();
    test_refused();
    test_every_character();
    test_afc();
    test_drift();
    test_idle_carrier_noise();
    test_noise();
    test_imd();
    test_psk125();
    return check_done("test_psk_dec");
}
