/* sstv_pd.c through fades, and pictures whose start was not heard (issue
 * #298), with the encoders of test_sstv_modes.c and a PD one: made-up
 * signals only. A fade is noise in the signal's place, not silence, as an
 * FM receiver gives with its squelch open. Measured: the rows sent outside
 * the fades that came out right ("good"), and those out of place ("shifted":
 * they fit what was sent better 3 pixels or more to a side).
 *
 *   test_sstv_fade          the checks
 *   test_sstv_fade sweep    the tables of numbers too
 *   test_sstv_fade false N  N minutes of each sound that is no picture */
#define main modes_main
#include "test_sstv_modes.c"
#undef main
#include <stdlib.h>

/* ------------------------------------------------------------ the channel */

static uint32_t rnd_state = 777;

static double rnd(void)                 /* 0..1 */
{
    rnd_state ^= rnd_state << 13;
    rnd_state ^= rnd_state >> 17;
    rnd_state ^= rnd_state << 5;
    return rnd_state / 4294967296.0;
}

static double gauss1(void)
{
    double u = rnd();

    return sqrt(-2 * log(u > 1e-12 ? u : 1e-12)) * cos(2 * M_PI * rnd());
}

/* the noise's colour: 0 white, 1 falling to nothing at 6 kHz, 2 as after an
 * FM receiver's de-emphasis (falling from 800 Hz on); rms 1 in each */
static int colour;
static double noise(void)
{
    static double last, lp;
    double g = gauss1(), v;

    switch (colour) {
    case 1:
        v = (g + last) / sqrt(2);
        break;
    case 2:
        lp += 0.342 * (g - lp);         /* 1 - exp(-2 pi 800 / 12000) */
        v = lp / sqrt(0.342 / (2 - 0.342));
        break;
    default:
        v = g;
        break;
    }
    last = g;
    return v;
}

struct fade { double from, to, db; };   /* seconds of the recording; the SNR in it */

/* @x (tones of amplitude 8000) as received: SNR @db (the tone's power over
 * all the noise's) but in the fades; the edges over 0.2 s; the level kept */
static void channel(int16_t *x, long n, double db, const struct fade *f, int nf)
{
    for (long i = 0; i < n; i++) {
        double t = i / 12000.0, s = db, r, v;

        for (int k = 0; k < nf; k++) {
            double in = fmin(t - (f[k].from - 0.1), f[k].to + 0.1 - t) / 0.2;

            if (in > 0)
                s = fmin(s, db + (f[k].db - db) * fmin(in, 1));
        }
        r = pow(10, s / 10);
        v = x[i] * sqrt(r / (1 + r)) + 5657 * noise() / sqrt(1 + r);
        x[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
}

/* ------------------------------------------------------------ PD (Barber: sstv_pd.h) */

static void send_pd(struct enc *e, int vis, int w, int lines, double scan_ms)
{
    header(e, vis);
    for (int y = 0; y < lines; y += 2) {
        tone(e, 1200, 20);
        tone(e, 1500, 2.08);
        for (int c = 0; c < 4; c++)
            for (int x = 0; x < w; x++) {
                double a[3], b[3], v[2][3];

                pixel(x * W / w, y, lines, a);
                pixel(x * W / w, y + 1, lines, b);
                to_yc(a, &v[0][0], &v[0][1], &v[0][2]);
                to_yc(b, &v[1][0], &v[1][1], &v[1][2]);
                tone(e, hz(c == 0 ? v[0][0] : c == 3 ? v[1][0] : (v[0][c] + v[1][c]) / 2), scan_ms / w);
            }
    }
}

static const struct tmode {
    int vis, rows;
    const char *name;
    double frame_s, rows_per;           /* sync to sync, the rows it makes */
    int w, lines;                       /* PD */
    double scan_ms;
} tm[] = {
    { 8, 240, "Robot 36", 0.150, 1, 0, 0, 0 },
    { 12, 240, "Robot 72", 0.300, 1, 0, 0, 0 },
    { 60, 256, "Scottie S1", 0.42822, 1, 0, 0, 0 },
    { 56, 256, "Scottie S2", 0.277692, 1, 0, 0, 0 },
    { 76, 256, "Scottie DX", 1.0503, 1, 0, 0, 0 },
    { 93, 256, "PD50", 0.38816, 2, 320, 256, 91.52 },
    { 99, 256, "PD90", 0.70304, 2, 320, 256, 170.24 },
    { 95, 248, "PD120", 0.50848, 1, 640, 496, 121.6 },
    { 98, 250, "PD160", 0.804416, 1.25, 512, 400, 195.584 },
    { 96, 248, "PD180", 0.75424, 1, 640, 496, 183.04 },
    { 97, 248, "PD240", 1.0, 1, 640, 496, 244.48 },
    { 94, 246, "PD290", 0.93728, 0.8, 800, 616, 228.8 },
};
#define TM_N ((int)(sizeof tm / sizeof tm[0]))

static const struct tmode *mode_of(int vis)
{
    for (int i = 0; i < TM_N; i++)
        if (tm[i].vis == vis)
            return &tm[i];
    return 0;
}

#define LEAD_S 0.5                      /* quiet before the header */
#define HEAD_S 0.91                     /* the header */
static long pic_from;                   /* the picture's first sample (after the VIS) */

/* a picture of @m, clean, in buf[]: its samples */
static long make(const struct tmode *m, double ppm)
{
    struct enc e;

    enc_init(&e, buf, BUF_N, 12000);
    e.clock = 1 + ppm * 1e-6;
    quiet(&e, LEAD_S * 1000);
    if (m->w)
        send_pd(&e, m->vis, m->w, m->lines, m->scan_ms);
    else
        send(&e, pm(m->vis));
    quiet(&e, 1500);
    pic_from = (long)((LEAD_S + HEAD_S) * 12000);
    return e.n;
}

/* ------------------------------------------------------------ the measure */

struct score { int rows, good, shifted; };      /* looked at, right, right but to a side */

static double shift_error(const uint8_t *p, int y, int rows, int s)
{
    double sum = 0, c[3];
    int n = 0;

    for (int x = 30; x < W - 30; x += 2) {
        pixel(x - s, y, rows, c);
        for (int i = 0; i < 3; i++, n++)
            sum += fabs(c[i] - p[x * 3 + i]);
    }
    return sum / n;
}

/* the rows [@a, @b) as sent, found at rx row + @down */
static void judge(struct score *sc, const struct tmode *m, int a, int b, int down)
{
    for (int y = a; y < b; y++) {
        const uint8_t *p;
        double e0, best = 1e9;
        int at = 0;

        sc->rows++;
        if (y - down < 0 || y - down >= ROWS)
            continue;
        p = rx.pic[y - down];
        e0 = shift_error(p, y, m->rows, 0);
        for (int s = -30; s <= 30; s++) {
            double er = shift_error(p, y, m->rows, s);

            if (er < best) {
                best = er;
                at = s;
            }
        }
        if (best + 5 < e0 && best < 30 && abs(at) > 2)
            sc->shifted++;
        else if (e0 < 30)
            sc->good++;
    }
}

/* rows wholly sent outside the fades, judged */
static struct score judge_all(const struct tmode *m, const struct fade *f, int nf)
{
    struct score sc = { 0, 0, 0 };

    for (int y = 0; y < m->rows; y++) {
        double t0 = pic_from / 12000.0 + (floor(y / 2) * 2 / m->rows_per) * m->frame_s;     /* Robot 36's pair */
        double t1 = t0 + 2.2 * m->frame_s * fmax(1, 1 / m->rows_per);
        int out = 1;

        for (int k = 0; k < nf; k++)
            out &= t1 < f[k].from - 0.1 || t0 > f[k].to + 0.1;
        if (out)
            judge(&sc, m, y, y + 1, 0);
    }
    return sc;
}

/* one picture through a fade */
static struct score one(const struct tmode *m, double ppm, double db, const struct fade *f, int nf)
{
    long n = make(m, ppm);

    channel(buf, n, db, f, nf);
    rx_clear();
    feed(buf, n);
    return judge_all(m, f, nf);
}

/* ------------------------------------------------------------ the tests */

/* the SNR the rows of a mode are right at, all else well */
static double snr_for(const struct tmode *m)
{
    return m->vis == 8 || m->vis == 12 || m->vis == 93 ? 24 : 18;      /* short pixels */
}

static double length(const struct tmode *m)
{
    return m->frame_s * m->rows / m->rows_per;
}

/* a deep fade of 12 s, the sender's clock 200 ppm off either way: every row
 * sent outside it right and in its place, one picture, END */
static void test_resume(void)
{
    static const int codes[] = { 8, 12, 60, 56, 93, 95, 96 };

    for (unsigned i = 0; i < sizeof codes / sizeof codes[0]; i++)
        for (int side = -1; side <= 1; side += 2) {
            const struct tmode *m = mode_of(codes[i]);
            double a = LEAD_S + HEAD_S + 0.25 * length(m);
            struct fade f = { a, a + 12, -40 };
            struct score s;

            colour = (int)(i % 3);
            s = one(m, side * 200, snr_for(m), &f, 1);
            CHECK_EQ(rx.starts, 1);
            CHECK_EQ(rx.ends, 1);
            CHECK_EQ(rx.lost, 0);
            CHECK_EQ(rx.lines, m->rows);
            CHECK(rx.in_order);
            CHECK_EQ(sstv_pd_flags(&dec), SSTV_PD_RESUMED);
            CHECK(s.rows > m->rows / 2);
            CHECK(s.good * 100 >= s.rows * 99);
            CHECK_EQ(s.shifted, 0);
        }
}

/* Robot 36 on a pass: six fades, deep and less so */
static void test_pass(void)
{
    const struct tmode *m = mode_of(8);
    struct fade f[6];
    struct score s;

    for (int k = 0; k < 6; k++) {
        f[k].from = LEAD_S + HEAD_S + 36 * (0.08 + 0.15 * k);
        f[k].to = f[k].from + 3;
        f[k].db = k & 1 ? -40 : -6;
    }
    colour = 2;
    s = one(m, 120, 24, f, 6);
    CHECK_EQ(rx.starts, 1);
    CHECK_EQ(rx.lost, 0);
    CHECK_EQ(rx.lines, 240);
    CHECK(s.rows >= 90);
    CHECK_EQ(s.good, s.rows);
}

/* the signal gone for good: the rows go on to the picture's length, LOST */
static void test_never_back(void)
{
    const struct tmode *m = mode_of(8);
    struct fade f = { 15, 99, -40 };
    struct score s = one(m, 0, 24, &f, 1);

    CHECK_EQ(rx.starts, 1);
    CHECK_EQ(rx.ends, 1);
    CHECK_EQ(rx.lost, 1);
    CHECK_EQ(rx.lines, 240);
    CHECK_EQ(s.good, s.rows);
    CHECK_EQ(sstv_pd_flags(&dec), SSTV_PD_GONE);
}

/* @a's first half, a fade, and out of its noise @b from its header on: the
 * new picture starts, whole, the old one is over (LOST) */
static void test_new_vis(void)
{
    static int16_t x[120 * 12000];
    const struct tmode *a = mode_of(95), *b = mode_of(8);
    struct fade f = { 34, 40.3, -40 };
    long cut = 40 * 12000, n;
    struct score s;

    make(a, 100);
    memcpy(x, buf, (size_t)cut * 2);
    n = make(b, -100);
    memmove(buf + cut, buf, (size_t)n * 2);
    memcpy(buf, x, (size_t)cut * 2);
    colour = 2;
    channel(buf, cut + n, 24, &f, 1);
    rx_clear();
    feed(buf, cut + n);
    CHECK_EQ(rx.starts, 2);
    CHECK_EQ(rx.ends, 2);
    CHECK_EQ(rx.lost, 1);
    CHECK_EQ(rx.vis, 8);
    CHECK_EQ(sstv_pd_flags(&dec), 0);
    s = judge_all(b, 0, 0);
    CHECK_EQ(s.good, s.rows);
}

/* a picture of @m heard from @part of it on: 1 if it was joined, and its
 * rows judged against the sender's from the same line on */
static int join_one(const struct tmode *m, double part, double ppm, double db, struct score *sc, double *after)
{
    long n = make(m, ppm), cut = pic_from + (long)(part * length(m) * 12000), p = cut;
    double line;

    channel(buf, n, db, 0, 0);
    rx_clear();
    for (; p < n && !rx.starts; p += 240)
        sstv_pd_push(&dec, buf + p, 240);
    if (!rx.starts || rx.vis != m->vis || !(sstv_pd_flags(&dec) & SSTV_PD_JOINED))
        return 0;
    *after += (p - cut) / 12000.0;
    line = ((cut + dec.c.t0 / 65536.0) / (1 + ppm * 1e-6) - pic_from) / 12000 / m->frame_s;
    feed(buf + p, n - p);
    line = m->vis == 60 || m->vis == 56 || m->vis == 76 ? floor(line) : line;  /* Scottie's sync is mid-line */
    judge(sc, m, (int)lround(line * m->rows_per), m->rows - 1, (int)lround(line * m->rows_per));
    return 1;
}

/* every mode joined late, as itself, its rows right; only once */
static void test_join(void)
{
    for (int i = 0; i < TM_N; i++) {
        struct score s = { 0, 0, 0 };
        double after = 0;

        colour = i % 3;
        CHECK(join_one(&tm[i], 0.3 + 0.037 * i, (i % 3 - 1) * 200, snr_for(&tm[i]), &s, &after));
        CHECK_EQ(rx.starts, 1);
        CHECK(after < 8 * tm[i].frame_s);
        CHECK(s.rows > 0);
        CHECK(s.good * 100 >= s.rows * 98);
        if (s.good * 100 < s.rows * 98)
            printf("  %s joined: %d rows, %d good, %d shifted\n", tm[i].name, s.rows, s.good, s.shifted);
    }
}

/* ------------------------------------------------------------ no picture */

static double ph;
static double osc(double f)
{
    ph += 2 * M_PI * f / 12000;
    if (ph > 2 * M_PI)
        ph -= 2 * M_PI;
    return sin(ph);
}

static double resonance(double *z, double x, double f, double bw)
{
    double r = exp(-M_PI * bw / 12000), y = x * (1 - r) + 2 * r * cos(2 * M_PI * f / 12000) * z[0] - r * r * z[1];

    z[1] = z[0];
    z[0] = y;
    return y;
}

/* a buzz or a hiss through three resonances that move from one syllable to
 * the next */
static double speech(long i)
{
    static double f[3] = { 500, 1500, 2500 }, to[3], a, a_to, p, pitch, z[3][2];
    static long next;
    static int buzz;
    double e;

    if (i == 0 || i >= next) {
        next = i + (long)(12000 * (0.05 + 0.2 * rnd()));
        to[0] = 250 + 600 * rnd();
        to[1] = 800 + 1500 * rnd();
        to[2] = 2200 + 800 * rnd();
        a_to = rnd() < 0.2 ? 0 : 0.3 + 0.7 * rnd();
        buzz = rnd() < 0.7;
        pitch = 90 + 120 * rnd();
    }
    for (int k = 0; k < 3; k++)
        f[k] += (to[k] - f[k]) * 0.002;
    a += (a_to - a) * 0.004;
    p += pitch / 12000;
    e = buzz ? (p >= 1 ? 8 : 0) : 0.7 * gauss1();
    if (p >= 1)
        p -= 1;
    return 3 * a * (resonance(z[0], e, f[0], 80) + 0.9 * resonance(z[1], e, f[1], 100) +
                    0.6 * resonance(z[2], e, f[2], 140));
}

static double fsk(long i, int n, double f0, double step, double baud)
{
    static double f, next;

    if (i == 0)
        next = 0;
    if (i >= next) {
        next += 12000 / baud;
        f = f0 + step * floor(n * rnd());
    }
    return osc(f);
}

static const char *const sound_name[] = {
    "white noise", "noise to 6 kHz", "de-emphasised noise", "speech-like", "speech-like in noise", "RTTY 45",
    "packet 1200", "packet flags", "FT8-like", "8 tones, 62.5 Bd", "Morse at 1200 Hz", "fax-like", "whistling",
    "20 ms ticks each 150 ms", "9 ms ticks each 500 ms", "Martin M1's syncs",
};
#define SOUNDS ((int)(sizeof sound_name / sizeof sound_name[0]))

static double sound(int kind, long i)
{
    double t = i / 12000.0;

    switch (kind) {
    case 0:
    case 1:
    case 2:
        colour = kind;
        return noise();
    case 3:
        return speech(i);
    case 4:
        return 0.8 * speech(i) + 0.3 * noise();
    case 5:
        return fsk(i, 2, 1275, 170, 45.45);
    case 6:
        return fsk(i, 2, 1200, 1000, 1200);
    case 7:
        return osc(i / 10 % 8 ? 1200 : 2200);
    case 8:
        return fsk(i, 8, 1000, 6.25, 6.25);
    case 9:
        return fsk(i, 8, 1000, 187.5, 62.5);
    case 10:
        return "1110101110100010111011101"[i / 600 % 25] == '1' ? osc(1200) : 0.05 * noise();
    case 11:
        return osc(i % 6000 < 300 ? 1500 : sin(i % 6000 / 162.0 + i / 6000) > 0 ? 2300 : 1500);
    case 12:
        return 0.8 * osc(1000 + 800 * sin(2 * M_PI * t * 0.7)) + 0.2 * noise();
    case 13:
        return osc(fmod(t, 0.15) < 0.02 ? 1200 : 1800);
    case 14:
        return osc(fmod(t, 0.5) < 0.009 ? 1200 : rnd() > 0.5 ? 2000 : 1500);
    default:
        return osc(fmod(t, 0.446446) < 0.004862 ? 1200 : 1900);
    }
}

/* @minutes of each: the pictures it starts */
static int false_starts(int minutes, int say)
{
    int all = 0;

    for (int k = 0; k < SOUNDS; k++) {
        int16_t b[240];

        rx_clear();
        for (long i = 0; i < minutes * 720000L; i += 240) {
            for (int q = 0; q < 240; q++) {
                double s = 5000 * sound(k, i + q);

                b[q] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
            }
            sstv_pd_push(&dec, b, 240);
        }
        if (say || rx.starts)
            printf("  %-24s %3d min: %d pictures started\n", sound_name[k], minutes, rx.starts);
        all += rx.starts;
    }
    return all;
}

/* ------------------------------------------------------------ the numbers */

static void sweep(void)
{
    static const int codes[] = { 8, 60, 95 };
    static const double len[] = { 1, 3, 8, 15, 25 }, db[] = { -40, -3, 3 };

    for (int i = 0; i < 3; i++)
        for (int q = 0; q < 15; q++) {
            const struct tmode *m = mode_of(codes[i]);
            struct score s = { 0, 0, 0 };
            int lost = 0, starts = 0;

            for (int k = 0; k < 9; k++) {
                double a = LEAD_S + HEAD_S + length(m) * (0.15 + 0.05 * k);
                struct fade f = { a, a + len[q % 5], db[q / 5] };
                struct score r;

                colour = k % 3;
                r = one(m, (k / 3 - 1) * 200, 18, &f, 1);
                s.rows += r.rows;
                s.good += r.good;
                s.shifted += r.shifted;
                lost += rx.lost;
                starts += rx.starts;
            }
            printf("%-10s fade %2.0f s to %3.0f dB: %5.1f %% good, %3.1f %% shifted; %d starts, %d lost of 9\n",
                   m->name, len[q % 5], db[q / 5], 100.0 * s.good / s.rows, 100.0 * s.shifted / s.rows, starts, lost);
        }
    for (int i = 0; i < TM_N; i++)
        for (int q = 0; q < 4; q++) {
            static const double snr[] = { 30, 18, 12, 8 };
            struct score s = { 0, 0, 0 };
            double after = 0;
            int n = 0;

            for (int k = 0; k < 6; k++) {
                colour = k % 3;
                n += join_one(&tm[i], 0.2 + 0.0837 * k, (k % 3 - 1) * 200, snr[q], &s, &after);
            }
            printf("%-10s joined late at %2.0f dB: %d of 6, after %4.1f s; %5.1f %% good\n", tm[i].name, snr[q], n,
                   n ? after / n : 0, s.rows ? 100.0 * s.good / s.rows : 0);
        }
}

int main(int argc, char **argv)
{
    if (argc > 2 && !strcmp(argv[1], "false"))
        return false_starts(atoi(argv[2]), 1) != 0;
    if (argc > 1 && !strcmp(argv[1], "sweep")) {
        sweep();
        return 0;
    }
    test_resume();
    test_pass();
    test_never_back();
    test_new_vis();
    test_join();
    CHECK_EQ(false_starts(3, 0), 0);
    CHECK(sizeof(struct sstv_pd) < 16 * 1024);
    return check_done("sstv_fade");
}
