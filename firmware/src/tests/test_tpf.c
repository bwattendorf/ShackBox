/* RTTY's twin peak filter (src/dsp/tpf.c, MULTI > TPF) on the host, in
 * float32 as the SHARC runs it, on made-up 48 kHz audio as the RTTY
 * machine leaves it (mark 2125 Hz, the 11 word's).
 *
 * Checked:
 *   - the peaks kept: a steady mark and a steady space tone come out
 *     within 1 dB, in RTTY (space = mark + shift) and RTTY-R (mark -
 *     shift), for every shift the RTTY page offers;
 *   - the noise between and round them cut: a tone half-way between mark
 *     and space at least 6 dB down, one at 1500 Hz at least 15 dB down,
 *     noise low-passed to 3 kHz at least 8 dB down;
 *   - an RTTY signal (45.45 baud, 170 Hz shift, phase-continuous) in
 *     that noise at 0 dB: the signal within 1.5 dB, its SNR at least
 *     6 dB better (the filter is linear: signal and noise are run apart);
 *   - outside RTTY and RTTY-R the audio is untouched, bit for bit;
 *   - the words: 5D 02 vv vv through rxopt_word() turns it on and off and
 *     sets the shift; a shift out of range is ignored.
 * The figures are printed. */
#include "host.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../dsp/filt.c"
#include "../dsp/tpf.c"
#include "../dsp/mon.c"
#include "../dsp/rxf.c"
#include "../dsp/rxopt.c"

#define LEN   (2 * 48000)
#define FROM  9600                      /* measured after 0.2 s */
#define MARK  2125.0f

static float in[LEN], out[LEN], noise[LEN];
static int deemph_seen = -1;

/* rxopt.c's other option (wfm.c's): only recorded here */
void wfm_deemph(int us50)
{
    deemph_seen = us50;
}

static double db(double x)
{
    return 10.0 * log10(x + 1e-30);
}

static double power(const float *x)
{
    double p = 0.0;

    for (int n = FROM; n < LEN; n++)
        p += (double)x[n] * x[n];
    return p / (LEN - FROM);
}

/* on afresh (states to zero) with @shift Hz */
static void on(int shift)
{
    tpf_word(shift);                    /* off */
    tpf_word(0x8000 | shift);
}

static void run(int mode)
{
    for (int n = 0; n < LEN; n++)
        out[n] = tpf_frame(in[n], mode, MARK);
}

/* the gain, dB, for a steady tone of @hz */
static double tone_gain(int mode, int shift, double hz)
{
    on(shift);
    for (int n = 0; n < LEN; n++)
        in[n] = (float)(0.3 * sin(2.0 * M_PI * hz * n / 48000.0));
    run(mode);
    return db(power(out)) - db(power(in));
}

static double gauss(void)
{
    double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = (rand() + 1.0) / (RAND_MAX + 2.0);

    return sqrt(-2.0 * log(u)) * cos(2.0 * M_PI * v);
}

static void test_peaks(void)
{
    static const int shifts[] = { 170, 200, 425, 850 };

    for (unsigned i = 0; i < sizeof shifts / sizeof shifts[0]; i++) {
        int sh = shifts[i];
        double m = tone_gain(RX_RTTY, sh, MARK), s = tone_gain(RX_RTTY, sh, MARK + sh);
        double mr = tone_gain(RX_RTTYR, sh, MARK), sr = tone_gain(RX_RTTYR, sh, MARK - sh);

        printf("shift %d: RTTY mark %+.2f dB, space %+.2f; RTTY-R mark %+.2f, space %+.2f\n", sh, m, s, mr, sr);
        CHECK(fabs(m) < 1.0);
        CHECK(fabs(s) < 1.0);
        CHECK(fabs(mr) < 1.0);
        CHECK(fabs(sr) < 1.0);
    }
}

static void test_between(void)
{
    double mid = tone_gain(RX_RTTY, 170, MARK + 85.0), far = tone_gain(RX_RTTY, 170, 1500.0);
    double nin, nout;
    struct lp band;

    /* noise as the receive filter leaves it: low-passed to 3 kHz */
    srand(5);
    lp_design(&band, 3000.0f);
    for (int n = 0; n < LEN; n++)
        noise[n] = in[n] = lp_run(&band, (float)(0.1 * gauss()));
    on(170);
    run(RX_RTTY);
    nin = db(power(in));
    nout = db(power(out));
    printf("half-way (2210 Hz) %+.1f dB, 1500 Hz %+.1f dB, noise to 3 kHz %+.1f dB\n", mid, far, nout - nin);
    CHECK(mid < -6.0);
    CHECK(far < -15.0);
    CHECK(nout - nin < -8.0);
}

static void test_rtty_signal(void)
{
    double ph = 0.0, sig_in, sig_out, n_in, n_out;
    int bit = 1, left = 0;

    srand(7);
    for (int n = 0; n < LEN; n++) {
        if (left <= 0) {                /* 45.45 baud: 1056 samples a bit */
            bit = rand() & 1;
            left = 1056;
        }
        left--;
        ph += 2.0 * M_PI * (bit ? MARK : MARK + 170.0) / 48000.0;
        in[n] = (float)(0.1 * sin(ph));
    }
    on(170);
    run(RX_RTTY);
    sig_in = db(power(in));
    sig_out = db(power(out));
    for (int n = 0; n < LEN; n++)       /* the same noise as test_between: 0 dB */
        in[n] = noise[n] * (float)sqrt(pow(10.0, (sig_in - db(power(noise))) / 10.0));
    on(170);
    run(RX_RTTY);
    n_in = db(power(in));
    n_out = db(power(out));
    printf("RTTY 45.45 baud in noise: signal %+.2f dB, noise %+.1f dB, SNR %.1f -> %.1f dB\n",
           sig_out - sig_in, n_out - n_in, sig_in - n_in, sig_out - n_out);
    CHECK(fabs(sig_out - sig_in) < 1.5);
    CHECK((sig_out - n_out) - (sig_in - n_in) > 6.0);
}

static void test_other_modes(void)
{
    static const int modes[] = { RX_USB, RX_LSB, RX_CW, RX_CWR, RX_AM, RX_FM, RX_WFM };
    int same = 1;

    srand(3);
    for (int n = 0; n < LEN; n++)
        in[n] = (float)(0.2 * gauss());
    on(170);
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        run(modes[i]);
        for (int n = 0; n < LEN; n++)
            same &= out[n] == in[n];
    }
    CHECK(same);
}

static void test_words(void)
{
    rxopt_word(0x5D020000 | 0x8000 | 425);
    CHECK_EQ(tpf_on, 1);
    CHECK_EQ(shift, 425);
    rxopt_word(0x5D020000 | 425);
    CHECK_EQ(tpf_on, 0);
    rxopt_word(0x5D020000 | 0x8000 | 20);       /* too small: the shift stays */
    CHECK_EQ(tpf_on, 1);
    CHECK_EQ(shift, 425);
    rxopt_word(0x5D020000 | 0x8000 | 0xFFF);    /* too large */
    CHECK_EQ(shift, 425);
    rxopt_word(0x5D020000 | 0x8000 | 170);
    CHECK_EQ(shift, 170);
    CHECK_EQ(deemph_seen, -1);                  /* not the de-emphasis */
    rxopt_word(0x5D010001);
    CHECK_EQ(deemph_seen, 1);
    CHECK_EQ(tpf_on, 1);                        /* not the TPF */
    rxopt_word(0x5D030000);                     /* an option not known: nothing */
    CHECK_EQ(tpf_on, 1);
    CHECK_EQ(shift, 170);
}

int main(void)
{
    test_peaks();
    test_between();
    test_rtty_signal();
    test_other_modes();
    test_words();
    return check_done("test_tpf");
}
