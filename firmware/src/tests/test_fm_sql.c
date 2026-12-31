/* fm_sql: FM's noise squelch (#116) end to end on the host: the SHARC's
 * reading (src/dsp/nfm.c nfm_quiet(), float32 as the SHARC runs it) on
 * synthetic FM IQ, and the ARM's decision (drivers/fm_sql.c) polled every
 * 10 ms as radio.c's radio_poll() does.
 *
 * Before (bench-1223): FM's SQL was the S-meter squelch alone (stock's
 * WFM rule, radio.c squelch()): always open below 50 %, so an empty
 * channel's noise was heard at every SQL from 0 to 49 %; nfm.c sent no
 * noise reading.
 *
 * Checked:
 * - noise alone (no carrier), FIL1, FIL2, FIL3: closed at SQL 30 %
 *   (the byte 77) over 3 s, every poll;
 * - SQL 0 open on noise; no reading (stock's program): open;
 * - a weak signal at about 12 dB SINAD (1 kHz at 3 kHz deviation, FIL1;
 *   the SINAD measured here too) after noise: open within 100 ms at
 *   30 %, and stays open;
 * - a strong signal at 5 kHz deviation (tones 300 .. 3000 Hz, and a
 *   speech-like mix) never closes it at 49 % or at 50 % up (the noise
 *   test's tightest);
 * - the timing: a strong carrier appears: open within 50 ms; it goes:
 *   closed 150 .. 250 ms later;
 * - the SHARC's fade (dsp/sqramp.h): open to closed and back in 5 ms
 *   (240 frames), no step over 1/240, ending at exactly 0 and 1 (before:
 *   cut to 0 in one frame, main.c). */
#include "host.h"
#include <math.h>
#include <stdio.h>
#include "../dsp/filt.c"
#include "../dsp/agc.c"
#include "../dsp/fmath.c"
#include "../dsp/nfm.c"
#include "../drivers/fm_sql.c"
#include "../dsp/sqramp.h"

#define POLL 480                        /* frames between the ARM's polls: 10 ms */
#define SQL30 77                        /* 30 % of 255 */
#define SQL49 125

static unsigned long long seed = 88172645463325252ull;

static double uni(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return ((seed >> 11) + 0.5) / 9007199254740992.0;
}

static double gauss(void)
{
    double a = uni(), b = uni();

    return sqrt(-2.0 * log(a)) * cos(2.0 * M_PI * b);
}

/* the signal: amplitude car (0: none), its deviation a sum of tones */
static struct {
    double car, sigma, ph;
    int n_tones;
    double hz[4], dev[4];
    long n;
} sig;

static void receiver(double bw)
{
    struct rx_setup s = { RX_FM, 0.0f, 0.0f, 0.0f, 0.0f, LP_SHARP };

    s.lo = (float)(-0.5 * bw);
    s.hi = (float)(0.5 * bw);
    rx_nfm.reset(&s);
}

/* the noise of C/N @cn dB in 15 kHz against a carrier of 0.25 */
static void noise_cn(double cn)
{
    sig.sigma = sqrt(0.0625 / pow(10.0, cn / 10.0) / (2.0 * 15000.0 / 48000.0));
}

static float frame(void)
{
    struct rx_frame f = { 0, 0, 0, 0 };
    double i, q, fr = 0.0;
    int k;

    for (k = 0; k < sig.n_tones; k++)
        fr += sig.dev[k] * cos(2.0 * M_PI * sig.hz[k] * sig.n / 48000.0);
    sig.n++;
    sig.ph += 2.0 * M_PI * fr / 48000.0;
    if (sig.ph > M_PI)
        sig.ph -= 2.0 * M_PI;
    if (sig.ph < -M_PI)
        sig.ph += 2.0 * M_PI;
    i = sig.car * cos(sig.ph) + sig.sigma * gauss();
    q = -sig.car * sin(sig.ph) + sig.sigma * gauss();
    i = i > 0.99 ? 0.99 : i < -0.99 ? -0.99 : i;
    q = q > 0.99 ? 0.99 : q < -0.99 ? -0.99 : q;
    f.i = (int)(i * 2147483647.0);
    f.q = (int)(q * 2147483647.0);
    return rx_nfm.frame(&f);
}

/* @polls of 10 ms with @sql; returns the polls open, the first open poll
 * into *first (-1 none), the last closed one into *last_closed (-1 none) */
static int run(struct fm_sql *st, int sql, int polls, int *first, int *last_closed)
{
    int p, k, open_n = 0;

    *first = *last_closed = -1;
    for (p = 0; p < polls; p++) {
        for (k = 0; k < POLL; k++)
            frame();
        if (fm_sql_step(st, sql, nfm_quiet(), 10)) {
            open_n++;
            if (*first < 0)
                *first = p;
        } else {
            *last_closed = p;
        }
    }
    return open_n;
}

static void one_tone(double hz, double dev)
{
    sig.n_tones = 1;
    sig.hz[0] = hz;
    sig.dev[0] = dev;
}

/* SINAD of a 1 kHz tone at @dev, C/N @cn, FIL1: the tone against the
 * rest, by least squares over 0.5 s (as test_nfm_distortion) */
static double sinad(double cn, double dev)
{
    static double out[24000];
    double c = 0.0, s = 0.0, m = 0.0, rest = 0.0;
    int n;

    receiver(15000.0);
    sig.car = 0.25;
    noise_cn(cn);
    one_tone(1000.0, dev);
    sig.n = 0;
    for (n = 0; n < 9600; n++)
        frame();
    for (n = 0; n < 24000; n++)
        out[n] = frame();
    for (n = 0; n < 24000; n++) {
        double w = 2.0 * M_PI * 1000.0 * (n + 9600) / 48000.0;

        c += out[n] * cos(w);
        s += out[n] * sin(w);
        m += out[n];
    }
    c *= 2.0 / 24000;
    s *= 2.0 / 24000;
    m /= 24000;
    for (n = 0; n < 24000; n++) {
        double w = 2.0 * M_PI * 1000.0 * (n + 9600) / 48000.0;
        double e = out[n] - m - c * cos(w) - s * sin(w);

        rest += e * e;
    }
    rest /= 24000;
    return 10.0 * log10((0.5 * (c * c + s * s) + rest) / rest);
}

int main(void)
{
    static const double widths[] = { 15000.0, 10000.0, 7000.0 };
    struct fm_sql st;
    int first, last, n, k;
    double cn12 = 0.0, sn = 0.0;

    /* the thresholds: none at 0, rising with SQL, the tightest from 126 */
    CHECK_EQ(fm_sql_threshold(0), 0);
    CHECK_EQ(fm_sql_threshold(1), FM_SQL_T_LO);
    CHECK_EQ(fm_sql_threshold(126), FM_SQL_T_HI);
    CHECK_EQ(fm_sql_threshold(255), FM_SQL_T_HI);
    for (k = 2; k < 127; k++)
        CHECK(fm_sql_threshold(k) >= fm_sql_threshold(k - 1));

    /* somebody on the channel (#238): noise alone is nobody, whatever SQL
     * is, the squelch open on it or not; no reading: the open squelch */
    for (k = 0; k < 3; k++) {
        receiver(widths[k]);
        sig.car = 0.0;
        sig.sigma = 0.1;
        sig.n_tones = 0;
        fm_sql_reset(&st);
        n = run(&st, FM_BUSY_SQL, 300, &first, &last);
        CHECK_EQ(n, 0);
        CHECK_EQ(fm_sql_busy(0, st.open, 0, 1), 0);
        sig.car = 1.0;                  /* a carrier: somebody */
        n = run(&st, FM_BUSY_SQL, 100, &first, &last);
        CHECK(n > 90);
        CHECK_EQ(fm_sql_busy(40, st.open, 0, 1), 1);
        CHECK_EQ(fm_sql_busy(40, st.open, 200, 0), 1);
    }
    CHECK_EQ(fm_sql_busy(-1, 0, 0, 1), 1);
    CHECK_EQ(fm_sql_busy(-1, 1, 0, 0), 0);
    CHECK_EQ(fm_sql_busy(0, 0, 60, 1), 1);      /* SQL set, and open: a signal */

    /* noise alone: closed at 30 % in each width, every poll (after the
     * first, which decides at once) */
    for (k = 0; k < 3; k++) {
        receiver(widths[k]);
        sig.car = 0.0;
        sig.sigma = 0.1;
        sig.n_tones = 0;
        fm_sql_reset(&st);
        n = run(&st, SQL30, 300, &first, &last);
        printf("noise alone, width %.0f Hz, SQL 30 %%: open %d of 300 polls\n", widths[k], n);
        CHECK_EQ(n, 0);
        /* and at the loosest, 1: still no chatter */
        n = run(&st, 1, 300, &first, &last);
        printf("noise alone, width %.0f Hz, SQL 1: open %d of 300 polls\n", widths[k], n);
        CHECK_EQ(n, 0);
    }
    /* SQL 0: open on noise; no reading (stock's program, or not FM): open */
    n = run(&st, 0, 50, &first, &last);
    CHECK_EQ(n, 50);
    fm_sql_reset(&st);
    for (k = 0; k < 50; k++)
        CHECK_EQ(fm_sql_step(&st, SQL30, -1, 10), 1);
    CHECK_EQ(fm_sql_step(&st, 200, -1, 10), 1);

    /* the C/N for 12 dB SINAD (1 kHz at 3 kHz deviation, FIL1) */
    for (double cn = 4.0; cn <= 12.0; cn += 0.5) {
        double s = sinad(cn, 3000.0);

        if (s >= 12.0) {
            cn12 = cn;
            sn = s;
            break;
        }
    }
    printf("12 dB SINAD at C/N %.1f dB in 15 kHz (SINAD %.1f dB)\n", cn12, sn);
    CHECK(cn12 > 0.0 && sn < 15.0);

    /* noise, then that signal: open within 100 ms at 30 %, and stays */
    receiver(15000.0);
    sig.car = 0.0;
    sig.sigma = 0.1;
    sig.n_tones = 0;
    fm_sql_reset(&st);
    CHECK_EQ(run(&st, SQL30, 100, &first, &last), 0);
    sig.car = 0.25;
    noise_cn(cn12);
    one_tone(1000.0, 3000.0);
    n = run(&st, SQL30, 200, &first, &last);
    printf("12 dB SINAD at SQL 30 %%: open after %d ms, %d of 200 polls open, last closed poll %d\n",
           (first + 1) * 10, n, last);
    CHECK(first >= 0 && (first + 1) * 10 <= 100);
    CHECK(last < first + 1);            /* not closed again once open */

    /* strong, 5 kHz deviation: never closed at 49 % or 50 % up */
    {
        static const double tones[] = { 300.0, 1000.0, 2000.0, 3000.0 };
        int sqls[2] = { SQL49, 200 };

        for (int j = 0; j < 2; j++) {
            for (k = 0; k < 4; k++) {
                receiver(15000.0);
                sig.car = 0.25;
                noise_cn(40.0);
                one_tone(tones[k], 5000.0);
                fm_sql_reset(&st);
                run(&st, sqls[j], 10, &first, &last);    /* the filters settled */
                n = run(&st, sqls[j], 100, &first, &last);
                printf("strong, %.0f Hz at 5 kHz deviation, SQL byte %d: open %d of 100\n", tones[k], sqls[j], n);
                CHECK_EQ(n, 100);
            }
            /* a speech-like mix, its peak 5 kHz */
            receiver(15000.0);
            sig.n_tones = 4;
            sig.hz[0] = 350.0;  sig.dev[0] = 1800.0;
            sig.hz[1] = 700.0;  sig.dev[1] = 1400.0;
            sig.hz[2] = 1500.0; sig.dev[2] = 1000.0;
            sig.hz[3] = 2800.0; sig.dev[3] = 800.0;
            fm_sql_reset(&st);
            run(&st, sqls[j], 10, &first, &last);
            n = run(&st, sqls[j], 100, &first, &last);
            printf("strong speech-like mix at 5 kHz peak deviation, SQL byte %d: open %d of 100\n", sqls[j], n);
            CHECK_EQ(n, 100);
        }
    }

    /* the timing: a strong carrier (1 kHz at 3 kHz) after noise opens
     * within 50 ms; gone, closed 150 .. 250 ms later */
    receiver(15000.0);
    sig.car = 0.0;
    sig.sigma = 0.1;
    sig.n_tones = 0;
    fm_sql_reset(&st);
    run(&st, SQL30, 50, &first, &last);
    sig.car = 0.25;
    noise_cn(30.0);
    one_tone(1000.0, 3000.0);
    run(&st, SQL30, 30, &first, &last);
    printf("strong carrier: open after %d ms\n", (first + 1) * 10);
    CHECK(first >= 0 && (first + 1) * 10 <= 50);
    sig.car = 0.0;
    sig.sigma = 0.1;
    n = run(&st, SQL30, 50, &first, &last);
    /* the poll it closed at is n (0-based): (n + 1) x 10 ms after */
    printf("carrier gone: closed after %d ms\n", (n + 1) * 10);
    CHECK((n + 1) * 10 >= 150 && (n + 1) * 10 <= 250);
    CHECK(last == 49);                  /* and stays closed */

    /* the fade: 240 frames each way, small steps, exact ends */
    {
        float g = 1.0f, prev = 1.0f, big = 0.0f;
        int frames = 0;

        while (g > 0.0f && frames < 1000) {
            g = sq_ramp(g, 0);
            if (prev - g > big)
                big = prev - g;
            prev = g;
            frames++;
        }
        printf("fade: closed in %d frames (%.2f ms), largest step %.5f\n", frames, frames / 48.0, big);
        CHECK(frames >= 230 && frames <= 250);
        CHECK(big <= 1.0f / 240.0f + 1e-6f);
        CHECK(g == 0.0f);
        CHECK(sq_ramp(0.0f, 0) == 0.0f);
        frames = 0;
        while (g < 1.0f && frames < 1000) {
            g = sq_ramp(g, 1);
            frames++;
        }
        CHECK(frames >= 230 && frames <= 250);
        CHECK(g == 1.0f);
        CHECK(sq_ramp(1.0f, 1) == 1.0f);   /* open: the audio exactly as before */
    }
    return check_done("test_fm_sql");
}
