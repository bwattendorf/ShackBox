/* am_sql: AM's carrier squelch (#288) end to end on the host: the SHARC's
 * reading (src/dsp/am.c am_carrier(), float32 as the SHARC runs it) on
 * made-up AM, and the ARM's decision (drivers/fm_sql.c, am_sql_*) polled
 * every 10 ms as radio.c's radio_poll() does. All of it SIMULATED.
 *
 * Before: in AM everything below 50 % was open, whatever came in, and an
 * empty airband channel was open to about 60 % [HW, 2027-01-01].
 *
 * Checked:
 * - the scale: am_sql_quiet() against the formula in fm_sql.h;
 * - noise alone, each filter and shape: closed from SQL 1 to 50 %;
 * - impulse noise alone, strong: closed at 25 %;
 * - carriers 3 to 20 dB over the noise in 9 kHz, unmodulated and at 30 to
 *   100 % with pauses, on tune and 2 kHz off: at 25 % those from 6 dB up
 *   open within 100 ms and stay, the 3 dB one opens at 10 %, and none
 *   comes and goes at any setting;
 * - a carrier's end: closed 150 to 300 ms after it, a strong one's too;
 * - fading: closed only in the fades;
 * - a second carrier on the channel, 6 dB under it or weaker, does not
 *   close it (one as strong as it does: printed, a limit);
 * - a retune: the reading says empty, or the squelch opens, in 100 ms;
 *   am_reset() (a new mode or filter) leaves nothing of the carrier before;
 * - "somebody on the channel" (am_sql_busy): never clear where the squelch
 *   before this was open. */
#include "host.h"
#include <math.h>
#include <stdio.h>
#include "../dsp/filt.c"
#include "../dsp/agc.c"
#include "../dsp/fmath.c"
#include "../dsp/am.c"
#include "../drivers/fm_sql.h"

#define POLL 480                        /* frames between the ARM's polls: 10 ms */
#define PCT(p) (((p) * 255 + 50) / 100)
#define SIGMA 1e-3                      /* the noise, I and Q each, of full scale */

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

/* what is on the air; the voice is TONE (1 kHz, all the time) or SPEECH:
 * syllables with pauses between the words */
enum { SPEECH, TONE };
static struct {
    double over;                        /* the carrier, dB over the noise in the filter; under -90 none */
    double hz, depth;                   /* off tune; the modulation's peak, 1 = 100 % */
    int voice;
    double fade_hz, x, y, dx, dy;       /* flat fading this fast (0 none): two slow random numbers */
    double impulse, per_s;              /* impulses this strong, so many a second */
    double two, two_hz;                 /* a second carrier, this much of the first (0 none), so far off it */
    double width, gain;                 /* gain: of the fading, now */
    long n;
} sig;

static void receiver(double width, int shape)
{
    struct rx_setup s = { RX_AM, 0.0f, 0.0f, 0.0f, 0.3f, LP_SHARP };

    s.lo = (float)(-0.5 * width);
    s.hi = (float)(0.5 * width);
    s.shape = shape;
    sig.width = width;
    rx_am.reset(&s);
}

static void air(double over, double hz, double depth, int voice)
{
    sig.over = over;
    sig.hz = hz;
    sig.depth = depth;
    sig.voice = voice;
    sig.fade_hz = sig.per_s = sig.two = 0.0;
    sig.gain = 1.0;
}

static double modulation(double t)
{
    double syllable = sin(2.0 * M_PI * 3.7 * t), v;

    if (sig.voice == TONE)
        return sin(2.0 * M_PI * 1000.0 * t);
    if (syllable <= 0.0 || fmod(t, 1.7) > 1.2)
        return 0.0;                     /* between syllables, between words */
    v = (0.5 * sin(2.0 * M_PI * 140.0 * t) + 0.5 * sin(2.0 * M_PI * 620.0 * t + 1.0) +
         0.3 * sin(2.0 * M_PI * 1480.0 * t + 2.0) + 0.2 * sin(2.0 * M_PI * 2600.0 * t)) * sqrt(syllable);
    return v > 1.0 ? 1.0 : v < -1.0 ? -1.0 : v;
}

static void frame(void)
{
    struct rx_frame f = { 0, 0, 0, 0 };
    double t = (double)sig.n / 48000.0, i = SIGMA * gauss(), q = SIGMA * gauss();

    if (sig.over > -90.0) {
        double a = sqrt(2.0 * SIGMA * SIGMA * sig.width / 48000.0 * pow(10.0, sig.over / 10.0));
        double ph = 2.0 * M_PI * fmod(sig.hz * t, 1.0);

        if (sig.two > 0.0) {
            double p2 = 2.0 * M_PI * fmod((sig.hz + sig.two_hz) * t, 1.0);

            i += a * sig.two * cos(p2);
            q += a * sig.two * sin(p2);
        }
        a *= 1.0 + sig.depth * modulation(t);
        if (sig.fade_hz > 0.0) {        /* Rayleigh: a slow complex random number of mean power 1 */
            double k = 2.0 * M_PI * sig.fade_hz / 48000.0, g = sqrt(1.0 / k);

            sig.x += k * (g * gauss() - sig.x);
            sig.y += k * (g * gauss() - sig.y);
            sig.dx += k * (sig.x - sig.dx);
            sig.dy += k * (sig.y - sig.dy);
            i += a * (sig.dx * cos(ph) - sig.dy * sin(ph)) * 1.41421356;
            q += a * (sig.dx * sin(ph) + sig.dy * cos(ph)) * 1.41421356;
            sig.gain = 2.0 * (sig.dx * sig.dx + sig.dy * sig.dy);
        } else {
            i += a * cos(ph);
            q += a * sin(ph);
        }
    }
    if (sig.per_s > 0.0 && uni() < sig.per_s / 48000.0) {
        double ph = 2.0 * M_PI * uni();

        i += sig.impulse * cos(ph);
        q += sig.impulse * sin(ph);
    }
    sig.n++;
    i = i > 0.99 ? 0.99 : i < -0.99 ? -0.99 : i;
    q = q > 0.99 ? 0.99 : q < -0.99 ? -0.99 : q;
    f.i = (int)(i * 2147483647.0);
    f.q = (int)(-q * 2147483647.0);
    rx_am.frame(&f);
}

static int reading_now(void)            /* as radio.c's file_word() has it from the status word */
{
    return am_sql_quiet(am_carrier());
}

struct seen {
    int open, changes;                  /* polls open; times it opened or closed */
    int first, last_shut;               /* the first open poll, the last closed one; -1 none */
    int top;                            /* the highest reading */
};

static struct seen run(struct fm_sql *st, int sql, int polls)
{
    struct seen s = { 0, 0, -1, -1, 0 };
    int was = st->open;

    for (int p = 0; p < polls; p++) {
        int r, now;

        for (int k = 0; k < POLL; k++)
            frame();
        r = reading_now();
        s.top = r > s.top ? r : s.top;
        now = am_sql_step(st, sql, r, 10);
        s.changes += now != was;
        was = now;
        if (now) {
            s.open++;
            s.first = s.first < 0 ? p : s.first;
        } else {
            s.last_shut = p;
        }
    }
    return s;
}

/* fm_sql.h's formula, c for C / N = @r */
static double even(double r)
{
    double z = 0.5 * r, i0 = 1.0, i1 = 0.5 * z, t0 = 1.0, t1 = 0.5 * z, g;

    for (int k = 1; k < 200; k++) {
        t0 *= z * z / 4.0 / k / k;
        t1 *= z * z / 4.0 / k / (k + 1);
        i0 += t0;
        i1 += t1;
    }
    g = 0.5 * sqrt(M_PI * r) * exp(-z) * (i0 + i1);
    return g * g;
}

static void scale(void)
{
    CHECK_EQ(am_sql_quiet(-1), -1);
    CHECK_EQ(am_sql_quiet(0), 0);
    CHECK_EQ(am_sql_quiet(255), AM_SQL_MOST);
    for (int c = 1; c < 256; c++)
        CHECK(am_sql_quiet(c) >= am_sql_quiet(c - 1));
    for (double db = 0.5; db < 12.0; db += 0.25) {      /* (C + N) / N */
        double r = pow(10.0, db / 10.0) - 1.0;

        CHECK(fabs(am_sql_quiet((int)(255.0 * even(r) + 0.5)) - 2.0 * db) <= 1.1);
    }
    for (int sql = 1; sql < 256; sql++)
        CHECK(fm_sql_threshold(sql) > AM_SQL_EMPTY);
}

static void noise(void)
{
    static const double widths[] = { 9000.0, 6000.0, 3000.0 };
    static const int pcts[] = { 1, 10, 20, 25, 30, 50 };
    struct fm_sql st;

    for (int w = 0; w < 6; w++) {
        receiver(widths[w / 2], w & 1 ? LP_SOFT : LP_SHARP);
        air(-99.0, 0.0, 0.0, TONE);
        for (int k = 0; k < 6; k++) {
            struct seen s;
            int sql = pcts[k] == 1 ? 1 : PCT(pcts[k]);

            fm_sql_reset(&st);
            s = run(&st, sql, 2000);
            CHECK_EQ(s.open, 0);
            if (k == 3)
                printf("noise alone, %.0f Hz %s, SQL 25 %%: open %d of 2000 polls (before: 2000), reading %d at most, "
                       "opens at %d\n", widths[w / 2], w & 1 ? "soft" : "sharp", s.open, s.top, fm_sql_threshold(sql));
        }
        /* and one that was open (a signal before) closes, at every setting */
        for (int k = 0; k < 6; k++) {
            fm_sql_reset(&st);
            am_sql_step(&st, pcts[k], AM_SQL_MOST, 10);
            CHECK(st.open);
            run(&st, pcts[k] == 1 ? 1 : PCT(pcts[k]), 40);
            CHECK(!st.open);
        }
    }
    /* SQL 0: open on noise; no reading (stock's program): open */
    fm_sql_reset(&st);
    CHECK_EQ(run(&st, 0, 50).open, 50);
    for (int k = 0; k < 50; k++)
        CHECK_EQ(am_sql_step(&st, PCT(25), -1, 10), 1);
    /* impulses: 40 dB over the noise and more */
    for (int k = 0; k < 3; k++) {
        static const double per_s[] = { 15.0, 100.0, 1000.0 };
        struct seen s;

        receiver(9000.0, LP_SHARP);
        air(-99.0, 0.0, 0.0, TONE);
        sig.impulse = 0.3;
        sig.per_s = per_s[k];
        fm_sql_reset(&st);
        s = run(&st, PCT(25), 3000);
        printf("impulses, %.0f a second: open %d of 3000 polls, reading %d at most\n", per_s[k], s.open, s.top);
        CHECK_EQ(s.open, 0);
    }
}

static void carriers(void)
{
    static const double over[] = { 3.0, 6.0, 10.0, 20.0 };
    static const struct { double depth; int voice; } mod[] = {
        { 0.0, TONE }, { 0.3, SPEECH }, { 0.6, SPEECH }, { 1.0, SPEECH }, { 0.3, TONE },
    };
    struct fm_sql st;

    for (int o = 0; o < 4; o++) {
        for (int m = 0; m < 5; m++) {
            for (int off = 0; off < 2; off++) {
                int pct = over[o] < 4.0 ? 10 : 25;
                struct seen s;

                receiver(9000.0, LP_SHARP);
                air(-99.0, 0.0, 0.0, TONE);
                fm_sql_reset(&st);
                CHECK_EQ(run(&st, PCT(pct), 30).open, 0);
                air(over[o], off ? 2000.0 : 0.0, mod[m].depth, mod[m].voice);
                s = run(&st, PCT(pct), 2000);
                if (m == 0 || m == 3)
                    printf("a carrier %.0f dB over the noise, %.0f %%, %d Hz off: SQL %d %% opens after %d ms, "
                           "%d of 2000 polls open\n", over[o], 100.0 * mod[m].depth, off ? 2000 : 0, pct,
                           (s.first + 1) * 10, s.open);
                CHECK(s.first >= 0 && (s.first + 1) * 10 <= 100);
                CHECK_EQ(s.changes, 1);         /* and never closes */
            }
        }
    }
    /* full modulation by a tone that never pauses, the worst there is */
    receiver(9000.0, LP_SHARP);
    for (int k = 0; k < 2; k++) {
        struct seen s;

        air(k ? 40.0 : 20.0, 0.0, 1.0, TONE);
        fm_sql_reset(&st);
        run(&st, PCT(k ? 60 : 25), 20);
        s = run(&st, PCT(k ? 60 : 25), 2000);
        printf("100 %% at 1 kHz without a pause, %d dB over the noise, SQL %d %%: open %d of 2000\n", k ? 40 : 20,
               k ? 60 : 25, s.open);
        CHECK_EQ(s.open, 2000);
    }
    /* at the edge: from under the opening point to over it, no flutter */
    for (double db = 1.0; db <= 9.0; db += 1.0) {
        struct seen s;

        receiver(9000.0, LP_SHARP);
        air(db, 0.0, 0.6, SPEECH);
        fm_sql_reset(&st);
        run(&st, PCT(25), 10);
        s = run(&st, PCT(25), 6000);
        printf("a carrier %.0f dB over the noise, 60 %% speech, SQL 25 %%: open %d of 6000 polls, %d changes\n", db,
               s.open, s.changes);
        CHECK(s.changes <= 2);
    }
}

static void timing(void)
{
    struct fm_sql st;

    for (int k = 0; k < 4; k++) {
        static const double over[] = { 6.0, 20.0, 40.0, 60.0 };
        struct seen s;
        int quiet_at = -1;

        receiver(9000.0, LP_SHARP);
        air(-99.0, 0.0, 0.0, TONE);
        fm_sql_reset(&st);
        run(&st, PCT(25), 30);
        /* a retune onto it: the squelch's state is a new channel's */
        air(over[k], 300.0, 0.5, SPEECH);
        fm_sql_reset(&st);
        s = run(&st, PCT(25), 100);
        CHECK(st.open && s.last_shut >= 0 && (s.last_shut + 2) * 10 <= 100);
        printf("a retune to a carrier %.0f dB over the noise: open after %d ms", over[k], (s.last_shut + 2) * 10);
        /* and off it, to an empty channel: two readings running that say so */
        air(-99.0, 0.0, 0.0, TONE);
        for (int p = 0, n = 0; p < 30 && quiet_at < 0; p++) {
            for (int j = 0; j < POLL; j++)
                frame();
            n = reading_now() <= AM_SQL_EMPTY ? n + 1 : 0;
            if (n == 2)
                quiet_at = (p + 1) * 10;
        }
        printf("; off it: \"empty\" after %d ms", quiet_at);
        CHECK(quiet_at > 0 && quiet_at <= 100);
        /* the carrier gone on the channel: the hang */
        air(over[k], 300.0, 0.5, SPEECH);
        fm_sql_reset(&st);
        run(&st, PCT(25), 100);
        CHECK(st.open);
        air(-99.0, 0.0, 0.0, TONE);
        s = run(&st, PCT(25), 100);
        printf("; its end: closed after %d ms\n", (s.open + 1) * 10);
        CHECK(!st.open && s.changes == 1);
        CHECK((s.open + 1) * 10 >= 150 && (s.open + 1) * 10 <= 300);
    }
}

/* the receiver started anew on an empty channel after a carrier: nothing
 * of the average is left, so its first readings are not the carrier's */
static void anew(void)
{
    int top = 0;

    receiver(9000.0, LP_SHARP);
    air(40.0, 0.0, 0.0, TONE);
    for (int j = 0; j < 20 * POLL; j++)
        frame();
    CHECK(am_carrier() > 240);
    receiver(9000.0, LP_SHARP);
    CHECK_EQ(am_carrier(), 0);
    air(-99.0, 0.0, 0.0, TONE);
    for (int j = 0; j < 3 * POLL; j++) {
        frame();
        top = am_carrier() > top ? am_carrier() : top;
    }
    printf("am_reset() after a strong carrier: %d of 255 at most in the next 30 ms of noise\n", top);
    CHECK(top < 60);
}

/* flat fading, 20 dB over the noise on average: it closes in the deep
 * fades that last, and is open 200 ms after the signal is back */
static void fading(void)
{
    static const double speed[] = { 0.2, 1.0, 8.0 };

    for (int k = 0; k < 3; k++) {
        struct fm_sql st;
        int shut = 0, wrong = 0, good = 0;

        receiver(9000.0, LP_SHARP);
        air(20.0, 0.0, 0.6, SPEECH);
        sig.fade_hz = speed[k];
        sig.x = sig.dx = 0.7;
        sig.y = sig.dy = 0.0;
        fm_sql_reset(&st);
        for (int p = 0; p < 12000; p++) {
            for (int j = 0; j < POLL; j++)
                frame();
            am_sql_step(&st, PCT(25), reading_now(), 10);
            good = 20.0 + 10.0 * log10(sig.gain + 1e-9) > 7.0 ? good + 1 : 0;
            shut += !st.open;
            wrong += !st.open && good > 20;
        }
        printf("fading, %.1f Hz, 20 dB on average, SQL 25 %%: closed %.1f %% of the time, %d polls of it with the "
               "signal back for 200 ms\n", speed[k], shut / 120.0, wrong);
        CHECK_EQ(wrong, 0);
        CHECK(shut < 12000 / 10);
    }
}

/* open on one carrier, another comes up on the channel */
static void two(void)
{
    static const double apart[] = { 150.0, 400.0, 1000.0, 5000.0 };

    for (int k = 0; k < 8; k++) {
        struct fm_sql st;
        struct seen s;

        receiver(9000.0, LP_SHARP);
        air(25.0, k & 1 ? 0.0 : -1500.0, 0.5, SPEECH);
        fm_sql_reset(&st);
        run(&st, PCT(25), 50);
        CHECK(st.open);
        sig.two_hz = apart[k / 2];
        sig.two = pow(10.0, -6.0 / 20.0);
        s = run(&st, PCT(25), 1000);
        CHECK_EQ(s.open, 1000);
        sig.two = 1.0;
        s = run(&st, PCT(25), 1000);
        printf("a second carrier %.0f Hz off: 6 dB weaker it stays open; as strong as the first: %d of 1000 polls\n",
               apart[k / 2], s.open);
    }
}

/* the squelch of radio.c before the carrier test, in AM: the S-meter's
 * (its scaled value @s) alone; this one's S-meter part is the same */
static int s_part(int sql, int s, int open)
{
    return sql < 127 || (s >= 0 && s > ((sql - 127) * 16383 >> 7) + (open ? 0 : 364));
}

/* what waits for a clear channel before it sends: never told "clear" where
 * it was not before, whatever comes in, and a carrier is somebody too */
static void busy(void)
{
    struct fm_sql sq, ch;
    int was = 1, open = 1, stricter = 0, looser = 0, sql = 0, s = -1, q = -1;

    fm_sql_reset(&sq);
    fm_sql_reset(&ch);
    for (int n = 0; n < 2000000; n++) {
        int carrier, now, over, hit = (int)(uni() * 1000.0);

        if (hit < 3)
            sql = (int)(uni() * 256.0);
        if (hit >= 3 && hit < 200)
            s = (int)(uni() * 17600.0) - 300;
        if (hit >= 200 && hit < 210)
            s = ((sql < 127 ? 127 : sql) - 127) * 16383 / 128 + (int)(uni() * 800.0) - 400;
        if (hit >= 300 && hit < 500)
            q = (int)(uni() * (AM_SQL_MOST + 2)) - 1;
        if (hit == 999) {               /* a retune: both as radio.c's tune leaves them */
            fm_sql_reset(&sq);
            fm_sql_reset(&ch);
            was = open = 1;
        }
        was = s_part(sql, s, was);
        over = s_part(sql, s, 1);
        carrier = am_sql_step(&ch, FM_BUSY_SQL, q, 10);
        open = am_sql_step(&sq, sql, q, 10) && s_part(sql, s, open);
        now = am_sql_busy(over, q, carrier);
        looser += was && !now;
        stricter += now && !was;
        if (open && !over)
            CHECK(0);                   /* the audio: never where the S-meter's part is shut */
    }
    printf("channel busy, 2000000 random polls: clear where it was busy before %d, busy where it was clear %d\n", looser,
           stricter);
    CHECK_EQ(looser, 0);
    CHECK(stricter > 0);
    CHECK_EQ(am_sql_busy(1, 0, 0), 1);          /* below 50 %: never clear, as before */
    CHECK_EQ(am_sql_busy(0, 12, 1), 1);
    CHECK_EQ(am_sql_busy(0, 0, 0), 0);
    CHECK_EQ(am_sql_busy(0, -1, 1), 0);         /* no reading: the S-meter's word, as before */
}

int main(void)
{
    scale();
    noise();
    carriers();
    timing();
    anew();
    fading();
    two();
    busy();
    return check_done("test_am_sql");
}
