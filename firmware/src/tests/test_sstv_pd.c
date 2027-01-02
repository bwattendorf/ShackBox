/* sstv_pd.c: the PD modes' receiver, against an encoder written here, for
 * the tests only, from the same paper (JL Barber N7CXI, "Proposal for SSTV
 * Mode Specifications", Dayton 2000: the header and VIS, the PD timing
 * sequence, Appendix B's Y, R-Y, B-Y). Pictures sent and decoded back,
 * clean, with noise, off tune and with the sender's clock off (slant);
 * through the 16 kHz feed's resampler as on the radio; the VIS picking the
 * mode, and nothing started by other codes, bad parity or noise. */
#include <math.h>
#include <stdio.h>
#include "host.h"
#include "../app/sstv_pic.c"
#include "../app/sstv_pd.c"

/* ------------------------------------------------------------ the encoder (tests only) */

struct enc {
    double rate;                        /* samples a second */
    double clock;                       /* the sender's durations times this (1.002: 0.2 % slow) */
    double off;                         /* Hz added to every tone */
    double amp, sigma;                  /* the tone's amplitude, the noise's (Gaussian) */
    double t_end;                       /* where the tones so far end, seconds */
    double phase;
    long n;                             /* samples out */
    uint32_t rng;
    int16_t *out;
    long max;
};

static double gauss(struct enc *e)
{
    double u, v;

    do {
        e->rng = e->rng * 1103515245u + 12345u;
        u = ((e->rng >> 8) + 1) / 16777217.0;
        e->rng = e->rng * 1103515245u + 12345u;
        v = (e->rng >> 8) / 16777216.0;
    } while (u <= 0);
    return sqrt(-2 * log(u)) * cos(2 * M_PI * v);
}

/* @hz for @ms of the sender's time, phase-continuous */
static void tone(struct enc *e, double hz, double ms)
{
    e->t_end += ms / 1000 * e->clock;
    while (e->n < e->max && (double)e->n / e->rate < e->t_end) {
        double s = e->amp * sin(e->phase) + e->sigma * gauss(e);

        e->phase += 2 * M_PI * (hz + e->off) / e->rate;
        if (e->phase > 2 * M_PI)
            e->phase -= 2 * M_PI;
        e->out[e->n++] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
    }
}

/* noise alone for @ms */
static void quiet(struct enc *e, double ms)
{
    double a = e->amp;

    e->amp = 0;
    tone(e, 0, ms);
    e->amp = a;
}

/* the calibration header and VIS @code (7 bits, LSB first), parity even
 * unless @bad_parity */
static void header(struct enc *e, int code, int bad_parity)
{
    int ones = 0;

    tone(e, 1900, 300);
    tone(e, 1200, 10);
    tone(e, 1900, 300);
    tone(e, 1200, 30);
    for (int b = 0; b < 7; b++) {
        ones += code >> b & 1;
        tone(e, code >> b & 1 ? 1100 : 1300, 30);
    }
    tone(e, (ones & 1) ^ bad_parity ? 1100 : 1300, 30);
    tone(e, 1200, 30);
}

/* the test picture, @w x @h: colour bars over the top half, a grey ramp
 * under them on the left, a red-blue ramp on the right, and a dark
 * diagonal band (for slant) */
static void pixel(int x, int y, int w, int h, double *rgb)
{
    static const int bars[8][3] = {
        { 255, 255, 255 }, { 255, 255, 0 }, { 0, 255, 255 }, { 0, 255, 0 },
        { 255, 0, 255 }, { 255, 0, 0 }, { 0, 0, 255 }, { 0, 0, 0 },
    };
    int d = x * h / w - y;

    if (y < h / 2) {
        const int *c = bars[x * 8 / w];

        rgb[0] = c[0], rgb[1] = c[1], rgb[2] = c[2];
    } else if (x < w / 2) {
        rgb[0] = rgb[1] = rgb[2] = 255.0 * x / (w / 2);
    } else {
        rgb[0] = 255.0 * (y - h / 2) / (h - h / 2);
        rgb[1] = 64;
        rgb[2] = 255 - rgb[0];
    }
    if (d >= 0 && d < h / 16 && y >= h / 2)
        rgb[0] = rgb[1] = rgb[2] = 40;
}

/* Appendix B, RGB to Y, R-Y, B-Y (0..255) */
static void to_yc(const double *c, double *y, double *ry, double *by)
{
    *y = 16.0 + .003906 * (65.738 * c[0] + 129.057 * c[1] + 25.064 * c[2]);
    *ry = 128.0 + .003906 * (112.439 * c[0] - 94.154 * c[1] - 18.285 * c[2]);
    *by = 128.0 + .003906 * (-37.945 * c[0] - 74.494 * c[1] + 112.439 * c[2]);
}

static double hz(double v)
{
    return 1500 + v * 3.1372549;
}

/* a PD picture: header, then per pair of lines sync, porch, Y, R-Y and
 * B-Y (the pair's averages), Y */
static void send_pd(struct enc *e, const struct sstv_pd_mode *m)
{
    double px = m->scan_us / 1000.0 / m->w;

    header(e, m->vis, 0);
    for (int k = 0; k < m->lines / 2; k++) {
        tone(e, 1200, 20.0);
        tone(e, 1500, 2.08);
        for (int c = 0; c < 4; c++) {
            for (int x = 0; x < m->w; x++) {
                double a[3], b[3], y0, ry0, by0, y1, ry1, by1, v;

                pixel(x, 2 * k, m->w, m->lines, a);
                pixel(x, 2 * k + 1, m->w, m->lines, b);
                to_yc(a, &y0, &ry0, &by0);
                to_yc(b, &y1, &ry1, &by1);
                v = c == 0 ? y0 : c == 1 ? (ry0 + ry1) / 2 : c == 2 ? (by0 + by1) / 2 : y1;
                tone(e, hz(v), px);
            }
        }
    }
}

static void enc_init(struct enc *e, int16_t *buf, long max, double rate)
{
    memset(e, 0, sizeof *e);
    e->rate = rate;
    e->clock = 1;
    e->amp = 8000;
    e->rng = 12345;
    e->out = buf;
    e->max = max;
}

/* SNR in 3 kHz: the tone's power over the noise's in 3 kHz (of rate / 2) */
static void enc_snr(struct enc *e, double db)
{
    e->sigma = e->amp / sqrt(2) / pow(10, db / 20) * sqrt(e->rate / 2 / 3000) ;
}

/* ------------------------------------------------------------ the receiver's side */

#define ROWS 256
static struct {
    int starts, ends, lost, vis, lines, last_y, in_order;
    uint8_t pic[ROWS][SSTV_PD_W * 3];
    int got[ROWS];
} rx;

static void on_start(int vis)
{
    rx.starts++;
    rx.vis = vis;
    rx.last_y = -1;
    rx.in_order = 1;
}

static void on_line(int y, const uint8_t *rgb)
{
    if (y < 0 || y >= ROWS)
        return;
    memcpy(rx.pic[y], rgb, SSTV_PD_W * 3);
    rx.got[y]++;
    rx.lines++;
    if (y != rx.last_y + 1)
        rx.in_order = 0;
    rx.last_y = y;
}

static void on_end(int lost)
{
    rx.ends++;
    rx.lost += lost;
}

static struct sstv_pd dec;
static const struct sstv_pd_cb cbs = { on_start, on_line, on_end };

static void rx_clear(void)
{
    memset(&rx, 0, sizeof rx);
    sstv_pd_init(&dec, &cbs);
}

static void feed(const int16_t *x, long n)
{
    for (long i = 0; i < n; i += 240)
        sstv_pd_push(&dec, x + i, (uint32_t)(n - i < 240 ? n - i : 240));
}

/* the mean |error| a channel over the picture's rows, against the test
 * picture box-averaged to 320 x rows */
static double picture_error(const struct sstv_pd_mode *m)
{
    int rows = sstv_pd_rows(m->vis);
    double sum = 0;
    long n = 0;

    for (int dy = 0; dy < rows; dy++) {
        int y0 = (dy * m->lines + rows - 1) / rows, y1 = ((dy + 1) * m->lines + rows - 1) / rows;

        for (int dx = 0; dx < SSTV_PD_W; dx++) {
            int x0 = dx * m->w / SSTV_PD_W, x1 = (dx + 1) * m->w / SSTV_PD_W;
            double want[3] = { 0, 0, 0 }, c[3];
            int k = 0;

            for (int y = y0; y < y1; y++)
                for (int x = x0; x < x1; x++, k++) {
                    pixel(x, y, m->w, m->lines, c);
                    for (int i = 0; i < 3; i++)
                        want[i] += c[i];
                }
            for (int i = 0; i < 3; i++) {
                sum += fabs(want[i] / k - rx.pic[dy][dx * 3 + i]);
                n++;
            }
        }
    }
    return sum / n;
}

static int16_t buf[300 * 16000 + 16000];
#define BUF_N ((long)(sizeof buf / sizeof buf[0]))

/* a picture of @vis sent and decoded: its mean error a channel (0..255),
 * or 999 if it did not come out whole */
static double round_trip(int vis, double snr, double off, double clock, int via16k)
{
    const struct sstv_pd_mode *m = sstv_pd_mode(vis);
    struct enc e;
    double err;

    enc_init(&e, buf, BUF_N, via16k ? 16000 : 12000);
    e.off = off;
    e.clock = clock;
    if (snr < 99)
        enc_snr(&e, snr);
    quiet(&e, 700);
    send_pd(&e, m);
    quiet(&e, 300);
    rx_clear();
    if (via16k) {
        static int16_t b12[BUF_N];
        struct sstv_rs r;
        long k = 0;
        int16_t y;

        sstv_rs_reset(&r);
        for (long i = 0; i < e.n; i++)
            if (sstv_rs_put(&r, buf[i], &y))
                b12[k++] = y;
        feed(b12, k);
    } else {
        feed(buf, e.n);
    }
    if (rx.starts != 1 || rx.ends != 1 || rx.lost || rx.vis != vis || !rx.in_order ||
        rx.lines != sstv_pd_rows(vis)) {
        printf("  %s snr %.0f off %.0f clock %.4f: starts %d ends %d lost %d vis %d lines %d of %d order %d\n",
               m->name, snr, off, clock, rx.starts, rx.ends, rx.lost, rx.vis, rx.lines, sstv_pd_rows(vis),
               rx.in_order);
        return 999;
    }
    err = picture_error(m);
    printf("  %s snr %s%.0f dB, %+.0f Hz, clock %+.2f %%%s: mean error %.1f of 255\n", m->name,
           snr < 99 ? "" : ">", snr < 99 ? snr : 99.0, off, (clock - 1) * 100, via16k ? ", 16 kHz feed" : "",
           err);
    return err;
}

/* ------------------------------------------------------------ the tests */

/* the table against the paper's own figures: its transmission times (which
 * the paper gives apart from the scan times) and sizes */
static void test_table(void)
{
    static const struct { int vis, tenths, w, h; } paper[] = {
        { 93, 497, 320, 256 }, { 99, 900, 320, 256 }, { 95, 1261, 640, 496 }, { 98, 1609, 512, 400 },
        { 96, 1871, 640, 496 }, { 97, 2480, 640, 496 }, { 94, 2887, 800, 616 },
    };

    for (unsigned i = 0; i < sizeof paper / sizeof paper[0]; i++) {
        const struct sstv_pd_mode *m = sstv_pd_mode(paper[i].vis);

        CHECK(m != 0);
        if (!m)
            continue;
        CHECK_EQ(sstv_pd_tenths(paper[i].vis), paper[i].tenths);
        CHECK_EQ(m->w, paper[i].w);
        CHECK_EQ(m->lines, paper[i].h);
        CHECK(sstv_pd_rows(paper[i].vis) <= SSTV_H);
        CHECK_EQ(sstv_pd_rows(paper[i].vis), paper[i].h * 320 / paper[i].w);
    }
    CHECK_EQ(sstv_pd_rows(95), 248);
    CHECK(!sstv_pd_mode(44));           /* Martin M1's: not ours */
    CHECK(!sstv_pd_mode(40));
    CHECK_EQ(sstv_pd_tenths(1), 0);
    CHECK_STR(sstv_pd_mode(95)->name, "PD120");
    /* the receiver keeps a scan of frequencies, not a pair of lines: it
     * comes from the heap beside SSTV's 164 kB picture (sstv_rx.c) */
    CHECK(SSTV_PD_RING > 244480 * 12 / 1000 * 102 / 100 + 1);     /* PD240's scan, the clock 2 % slow */
    CHECK(sizeof(struct sstv_pd) < 16 * 1024);
}

static void test_clean(void)
{
    CHECK(round_trip(95, 100, 0, 1, 0) < 8);
    CHECK(round_trip(99, 100, 0, 1, 0) < 8);
    CHECK(round_trip(96, 100, 0, 1, 0) < 8);
}

/* the rest of the family: the same code, other rows of the table */
static void test_family(void)
{
    CHECK(round_trip(93, 100, 0, 1, 0) < 10);
    CHECK(round_trip(98, 100, 0, 1, 0) < 8);
    CHECK(round_trip(97, 100, 0, 1, 0) < 8);
    CHECK(round_trip(94, 100, 0, 1, 0) < 8);
}

/* noise, tuning and a sender's clock off: the picture still there */
static void test_hard(void)
{
    double clean = round_trip(95, 100, 0, 1, 0);

    CHECK(round_trip(95, 20, 0, 1, 0) < 14);
    CHECK(round_trip(95, 100, 80, 1, 0) < 9);
    CHECK(round_trip(95, 100, -120, 1, 0) < 9);
    CHECK(round_trip(95, 100, 0, 1.003, 0) < 4);        /* 0.3 %: about 6 without the scans scaled */
    CHECK(round_trip(95, 100, 0, 0.997, 0) < 4);
    CHECK(round_trip(95, 15, 50, 1.002, 0) < 25);
    CHECK(round_trip(99, 15, -50, 0.998, 0) < 25);
    CHECK(round_trip(96, 15, 30, 1.001, 0) < 25);
    /* noise makes it worse, not better: the error measure means something */
    CHECK(round_trip(95, 12, 0, 1, 0) > clean);
}

/* as on the radio: the 16 kHz feed through sstv_pic.c's resampler */
static void test_feed(void)
{
    CHECK(round_trip(95, 100, 0, 1, 1) < 8);
    CHECK(round_trip(95, 18, -60, 1.002, 1) < 18);
}

/* the slant measured: the diagonal band's left edge, in rows from the
 * middle to the bottom, where it was sent (within 2 pixels) */
static int band_x(int dy)
{
    for (int x = SSTV_PD_W / 2 + 4; x < SSTV_PD_W; x++) {
        const uint8_t *p = &rx.pic[dy][x * 3];

        if (p[0] < 70 && p[1] < 70 && p[2] < 70)
            return x;
    }
    return -1;
}

static void test_slant(void)
{
    const struct sstv_pd_mode *m = sstv_pd_mode(95);

    for (int i = 0; i < 2; i++) {
        double clock = i ? 1.004 : 0.996;

        round_trip(95, 100, 0, clock, 0);
        for (int dy = 140; dy < 248; dy += 50) {      /* the band right of the grey ramp */
            int want = dy * m->lines / 248 * SSTV_PD_W / m->lines, got = band_x(dy);

            CHECK(got >= want - 2 && got <= want + 2);
            if (got < want - 2 || got > want + 2)
                printf("  slant %+.1f %%: row %d band at %d, want %d\n", (clock - 1) * 100, dy, got, want);
        }
    }
}

/* headers that are not a PD picture start nothing */
static void test_vis(void)
{
    struct enc e;

    /* Martin M1's code (44): left to the other decoder */
    enc_init(&e, buf, BUF_N, 12000);
    quiet(&e, 500);
    header(&e, 44, 0);
    tone(&e, 1500, 3000);
    rx_clear();
    feed(buf, e.n);
    CHECK_EQ(rx.starts, 0);

    /* PD120's code with the parity wrong */
    enc_init(&e, buf, BUF_N, 12000);
    quiet(&e, 500);
    header(&e, 95, 1);
    tone(&e, 1500, 3000);
    rx_clear();
    feed(buf, e.n);
    CHECK_EQ(rx.starts, 0);

    /* each PD code: its mode (and the picture's first lines), the header 100 Hz high */
    for (int vis = 93; vis <= 99; vis++) {
        enc_init(&e, buf, BUF_N, 12000);
        e.off = 100;
        quiet(&e, 500);
        header(&e, vis, 0);
        tone(&e, 1500, 2000);
        rx_clear();
        feed(buf, e.n);
        CHECK_EQ(rx.starts, 1);
        CHECK_EQ(rx.vis, vis);
        CHECK(sstv_pd_busy(&dec));
    }

    /* noise alone, two minutes: nothing */
    enc_init(&e, buf, BUF_N, 12000);
    enc_snr(&e, 0);
    quiet(&e, 120000);
    rx_clear();
    feed(buf, e.n);
    CHECK_EQ(rx.starts, 0);
}

/* a header and then nothing: started, then lost, and looking again */
static void test_lost(void)
{
    struct enc e;

    enc_init(&e, buf, BUF_N, 12000);
    enc_snr(&e, 20);
    quiet(&e, 500);
    header(&e, 95, 0);
    quiet(&e, 8000);
    rx_clear();
    feed(buf, e.n);
    CHECK_EQ(rx.starts, 1);
    CHECK_EQ(rx.ends, 1);
    CHECK_EQ(rx.lost, 1);
    CHECK(!sstv_pd_busy(&dec));
    CHECK(rx.lines < 20);
}

/* two pictures in a row, PD90 then PD120: both, whole */
static void test_two(void)
{
    struct enc e;

    enc_init(&e, buf, BUF_N, 12000);
    enc_snr(&e, 25);
    quiet(&e, 500);
    send_pd(&e, sstv_pd_mode(99));
    quiet(&e, 1000);
    send_pd(&e, sstv_pd_mode(95));
    quiet(&e, 300);
    rx_clear();
    feed(buf, e.n);
    CHECK_EQ(rx.starts, 2);
    CHECK_EQ(rx.ends, 2);
    CHECK_EQ(rx.lost, 0);
    CHECK_EQ(rx.vis, 95);
    CHECK_EQ(rx.lines, 256 + 248);
    CHECK(picture_error(sstv_pd_mode(95)) < 12);
}

/* reset part way: looking anew, and the rest of that picture is joined late
 * (test_sstv_fade.c), as one of its own */
static void test_reset(void)
{
    struct enc e;

    enc_init(&e, buf, BUF_N, 12000);
    quiet(&e, 500);
    send_pd(&e, sstv_pd_mode(95));
    rx_clear();
    feed(buf, e.n / 2);
    CHECK_EQ(rx.starts, 1);
    CHECK(rx.lines > 50);
    sstv_pd_reset(&dec);
    CHECK(!sstv_pd_busy(&dec));
    rx.lines = 0;
    feed(buf + e.n / 2, e.n - e.n / 2);
    CHECK_EQ(rx.starts, 2);
    CHECK_EQ(rx.vis, 95);
    CHECK(sstv_pd_flags(&dec) & SSTV_PD_JOINED);
    CHECK(rx.lines > 100 && rx.lines < 125);
    CHECK_EQ(rx.ends, 0);
}

int main(void)
{
    test_table();
    test_clean();
    test_family();
    test_hard();
    test_feed();
    test_slant();
    test_vis();
    test_lost();
    test_two();
    test_reset();
    return check_done("sstv_pd");
}
