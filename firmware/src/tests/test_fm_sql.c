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
 * - SQL 1 to 11 % (#294): closed again after a signal, in each width, and
 *   the channel then clear; the weakest signal that opens it holds it
 *   (but at the very lowest settings in the narrow filters, where it
 *   opens by chance on signals under the noise: 3 dB more holds it); and
 *   against the rule before, on random polls and on signals that come and
 *   go: clear only once the reading was an empty channel's for 150 ms,
 *   and never while a signal is there that had it open;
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

static const double widths[] = { 15000.0, 10000.0, 7000.0 };

static void empty(void)
{
    sig.car = 0.0;
    sig.sigma = 0.1;
    sig.n_tones = 0;
}

/* a 1 kHz tone, its C/N @cn in 15 kHz, the deviation for width @k */
static void station(int k, double cn)
{
    sig.car = 0.25;
    noise_cn(cn);
    one_tone(1000.0, k == 0 ? 3000.0 : k == 1 ? 2000.0 : 1000.0);
}

static int poll(void)
{
    for (int k = 0; k < POLL; k++)
        frame();
    return nfm_quiet();
}

/* fm_sql_step() as it was before #294: the closing point with no floor */
static int step_before(struct fm_sql *s, int sql, int quiet, uint32_t dt_ms)
{
    int t = fm_sql_threshold(sql);

    if (t == 0 || quiet < 0) {
        fm_sql_reset(s);
        return 1;
    }
    if (!s->live) {
        s->live = 1;
        s->open = quiet >= t;
        s->above = 0;
        s->below_ms = 0;
        return s->open;
    }
    if (!s->open) {
        if (quiet < t) {
            s->above = 0;
        } else if (++s->above >= FM_SQL_OPEN_N) {
            s->open = 1;
            s->below_ms = 0;
        }
    } else if (quiet >= t - FM_SQL_HYST) {
        s->below_ms = 0;
    } else {
        uint32_t b = s->below_ms + dt_ms;

        s->below_ms = (uint16_t)(b > 60000u ? 60000u : b);
        if (s->below_ms >= FM_SQL_HANG_MS) {
            s->open = 0;
            s->above = 0;
        }
    }
    return s->open;
}

/* a signal, then none: closed again, and the channel clear. In ms at the
 * most, of 12 tries each; 5000: not in 5 s */
static void low_closes(void)
{
    static const int sqls[] = { 1, 5, 10, 15, 20, 24, 28, 32, 40 };

    for (int k = 0; k < 3; k++) {
        printf("a signal's end, width %.0f Hz: closed, and the channel clear, after at most", widths[k]);
        for (int j = 0; j < 9; j++) {
            int worst = 0;

            for (int n = 0; n < 12; n++) {
                struct fm_sql sq, ch;
                int p, busy = 1, open = 1;

                receiver(widths[k]);
                station(k, 20.0);
                fm_sql_reset(&sq);
                fm_sql_reset(&ch);
                for (p = 0; p < 20; p++) {
                    int q = poll();

                    open = fm_sql_step(&sq, sqls[j], q, 10);
                    fm_sql_step(&ch, FM_BUSY_SQL, q, 10);
                }
                CHECK(open && ch.open);
                empty();
                for (p = 0; p < 500 && (open || busy); p++) {
                    int q = poll();

                    open = fm_sql_step(&sq, sqls[j], q, 10);
                    busy = fm_sql_busy(q, fm_sql_step(&ch, FM_BUSY_SQL, q, 10), sqls[j], open);
                }
                worst = p * 10 > worst ? p * 10 : worst;
            }
            printf(" %d ms at SQL byte %d%s", worst, sqls[j], j < 8 ? "," : "\n");
            CHECK(worst < 5000);
        }
    }
}

/* the weakest signal that opens it (in a second, in 12 tries of 24) holds
 * it for 10 s, 4 times; and one 3 dB stronger for 40 s, everywhere */
static void low_holds(void)
{
    static const int sqls[] = { 1, 10, 20 };
    static const double from[] = { -5.0, -8.0, -11.0 };
    static const int all_from[] = { 1, 10, 20 };    /* fm_sql.h: below it the weakest may come and go */

    for (int k = 0; k < 3; k++) {
        for (int j = 0; j < 3; j++) {
            double cn;
            int opened = 0, shut = 0, shut3 = 0;
            struct fm_sql s3;

            for (cn = from[k] + j; cn < 10.0; cn += 0.5) {
                opened = shut = 0;
                for (int n = 0; n < 24 && opened < 12; n++) {
                    struct fm_sql sq;
                    int p;

                    receiver(widths[k]);
                    empty();
                    for (p = 0; p < 20; p++)
                        poll();
                    station(k, cn);
                    fm_sql_reset(&sq);
                    fm_sql_step(&sq, sqls[j], 0, 10);   /* closed */
                    for (p = 0; p < 100 && !sq.open; p++)
                        fm_sql_step(&sq, sqls[j], poll(), 10);
                    if (!sq.open)
                        continue;
                    opened++;
                    for (p = 0; p < 1000 && opened <= 4; p++)
                        shut += !fm_sql_step(&sq, sqls[j], poll(), 10);
                }
                if (opened >= 12)
                    break;
            }
            receiver(widths[k]);
            station(k, cn + 3.0);
            fm_sql_reset(&s3);
            for (int p = 0; p < 20; p++)
                poll();
            fm_sql_step(&s3, sqls[j], 40, 10);      /* open */
            for (int p = 0; p < 4000; p++)
                shut3 += !fm_sql_step(&s3, sqls[j], poll(), 10);
            printf("width %.0f Hz, SQL byte %d: the weakest signal that opens it has C/N %.1f dB in 15 kHz; "
                   "closed %d of 4000 polls after, 3 dB stronger %d\n", widths[k], sqls[j], cn, shut, shut3);
            CHECK(opened >= 12);
            CHECK_EQ(shut3, 0);
            if (sqls[j] >= all_from[k])
                CHECK_EQ(shut, 0);
        }
    }
}

/* somebody on the channel: this against the rule before. Any readings at
 * all: the two differ only at SQL 1 to 11 %, or after it until the squelch
 * before has closed too; this is clear there only where SQL 0 is; and it
 * goes clear only when the reading was under the floor for the whole hang */
static void low_random(void)
{
    struct fm_sql sq, ch, sq0, ch0;
    int sql = 1, q = 0, was = 1;
    int apart = 0;                      /* the two squelches not in the same state since SQL 1 to 11 % */
    unsigned under = 0, set_ms = 0;     /* ms under the floor; since SQL was turned */
    long differ = 0, stricter = 0;

    fm_sql_reset(&sq);
    fm_sql_reset(&ch);
    fm_sql_reset(&sq0);
    fm_sql_reset(&ch0);
    for (long n = 0; n < 2000000; n++) {
        int hit = (int)(uni() * 1000.0), dt = 1 + (int)(uni() * 20.0), c, c0, open, open0, now, before;

        set_ms += dt;
        if (hit < 3) {
            sql = (int)(uni() * (hit ? 40.0 : 256.0));
            set_ms = 0;
        }
        if (hit >= 3 && hit < 300)
            q = (int)(uni() * 4.0);
        if (hit >= 300 && hit < 320)
            q = (int)(uni() * 30.0) - 1;
        if (hit >= 320 && hit < 400)
            q = 0;
        if (hit == 999) {
            fm_sql_reset(&sq);
            fm_sql_reset(&ch);
            fm_sql_reset(&sq0);
            fm_sql_reset(&ch0);
            was = 1;
        }
        under = q >= FM_SQL_SHUT_LEAST ? 0 : under + dt;
        if (hit == 999)
            under = FM_SQL_HANG_MS;     /* the first reading decides */
        open = fm_sql_step(&sq, sql, q, dt);
        c = fm_sql_step(&ch, FM_BUSY_SQL, q, dt);
        open0 = step_before(&sq0, sql, q, dt);
        c0 = step_before(&ch0, FM_BUSY_SQL, q, dt);
        now = fm_sql_busy(q, c, sql, open);
        before = fm_sql_busy(q, c0, sql, open0);
        if (c != c0 || (open && !open0) || (now && !before))
            stricter++;                 /* the carrier test is the same one; never open where it was shut */
        if (before && !now) {
            differ++;
            if (c || !((sql >= 1 && sql <= 28) || apart))
                CHECK(0);
            if (was && under < FM_SQL_HANG_MS && set_ms > FM_SQL_HANG_MS + 20)
                CHECK(0);
        }
        apart = (sq.open != sq0.open || sq.above != sq0.above || sq.below_ms != sq0.below_ms) &&
                (apart || (sql >= 1 && sql <= 28));
        was = now;
    }
    printf("2000000 random polls: clear where it was busy before %ld, each after 150 ms of an empty channel's "
           "reading; open or busy where it was not %ld\n", differ, stricter);
    CHECK(differ > 0);
    CHECK_EQ(stricter, 0);
}

/* signals that come and go, each width, each low SQL: once it is busy
 * with a signal there it stays so to the signal's end, as before */
static void low_signals(void)
{
    static const double least[] = { -4.0, -4.0, -6.0 };

    for (int k = 0; k < 3; k++) {
        int lost = 0, heard = 0, freed = 0, signals = 0;

        for (int n = 0; n < 56; n++) {
            struct fm_sql sq, ch, sq0, ch0;
            int sql = 1 + n % 28, had = 0, p, q, now = 1, before = 1;
            double cn = least[k] + 20.0 * uni() * uni();

            receiver(widths[k]);
            fm_sql_reset(&sq);
            fm_sql_reset(&ch);
            fm_sql_reset(&sq0);
            fm_sql_reset(&ch0);
            for (p = 0; p < 1000; p++) {
                int on = p % 500 >= 200;        /* 2 s of nothing, 3 s of a signal */

                if (p % 500 == 0) {
                    empty();
                    had = 0;
                }
                if (p % 500 == 200) {
                    station(k, cn);
                    signals++;
                }
                q = poll();
                now = fm_sql_busy(q, fm_sql_step(&ch, FM_BUSY_SQL, q, 10), sql, fm_sql_step(&sq, sql, q, 10));
                before = fm_sql_busy(q, step_before(&ch0, FM_BUSY_SQL, q, 10), sql, step_before(&sq0, sql, q, 10));
                if (on && p % 500 >= 210) {     /* the noise's own reading is out of it */
                    heard += now && !had;
                    had |= now;
                    lost += had && !now;
                }
                freed += !on && before && !now;
            }
        }
        printf("width %.0f Hz, SQL bytes 1 to 28, %d signals of C/N %.0f to %.0f dB: %d made it busy, clear again in "
               "one %d polls; on the empty channel clear where it was busy before: %d polls\n", widths[k], signals, least[k],
               least[k] + 20.0, heard, lost, freed);
        CHECK(heard > signals / 2);
        CHECK_EQ(lost, 0);
        CHECK(freed > 0);
    }
}

int main(void)
{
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

    /* SQL 1 to 11 % (#294) */
    low_closes();
    low_holds();
    low_random();
    low_signals();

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
