/* SSTV receive, the PD, Scottie and Robot modes: see sstv_pd.h (the
 * format and its source) */
#include <string.h>
#include "sstv_pd.h"

/* Barber's tables (sstv_pd.h): VIS code, size, scan time */
static const struct sstv_pd_mode modes[] = {
    { 93, "PD50", 320, 256, 91520, SSTV_F_PD },
    { 99, "PD90", 320, 256, 170240, SSTV_F_PD },
    { 95, "PD120", 640, 496, 121600, SSTV_F_PD },
    { 98, "PD160", 512, 400, 195584, SSTV_F_PD },
    { 96, "PD180", 640, 496, 183040, SSTV_F_PD },
    { 97, "PD240", 640, 496, 244480, SSTV_F_PD },
    { 94, "PD290", 800, 616, 228800, SSTV_F_PD },
    { 60, "Scottie S1", 320, 256, 138240, SSTV_F_SCOTTIE },
    { 56, "Scottie S2", 320, 256, 88064, SSTV_F_SCOTTIE },
    { 76, "Scottie DX", 320, 256, 345600, SSTV_F_SCOTTIE },
    { 8, "Robot 36", 320, 240, 88000, SSTV_F_R36 },
    { 12, "Robot 72", 320, 240, 138000, SSTV_F_R72 },
};

/* the paper's timing sequences (sstv_pd.h), microseconds */
#define PD_SYNC_US    20000             /* PD: sync 1200 Hz, */
#define PD_PORCH_US   2080              /* ... porch 1500 Hz */
#define SC_SYNC_US    9000              /* Scottie: sync (and the first line's starting sync) 1200 Hz, */
#define SC_SEP_US     1500              /* ... separators and porch 1500 Hz */
#define RB_SYNC_US    9000              /* Robot: sync 1200 Hz, */
#define RB_PORCH_US   3000              /* ... porch 1500 Hz, */
#define RB_SEP_US     4500              /* ... the separator before a colour difference, */
#define RB_CPORCH_US  1500              /* ... and its porch */

enum { OUT_NONE, OUT_RGB, OUT_YC, OUT_YC2 };    /* a frame puts out nothing, a row of R G B or Y C, two rows of Y C */

#define RATE      12000
#define Q16_US(us) ((int64_t)(us) * (RATE << 4) * 4096 / 1000000)    /* microseconds to samples << 16 */
#define US_N(us)  ((int)((int64_t)(us) * RATE / 1000000))            /* microseconds to whole samples */

/* frequencies in quarter Hz */
#define F4(hz)    ((hz) * 4)
#define BLACK4    F4(1500)
#define SPAN4     F4(800)               /* 1500..2300 Hz: 0..255 */

#define BLK_N     12                    /* samples a block: 1 ms */
#define BIT_B     30                    /* a VIS bit, blocks */
#define VIS_TOL4  F4(60)                /* a bit within this of its tone */
#define LEAD_TOL4 F4(25)                /* the leader's two halves agree */
#define TUNE4     F4(250)               /* tuned this far off at most */
#define CAND_B    8                     /* the best place of a header seen, over this many ms */
#define AGAIN_B   100                   /* the next one this long after it: not the same one again */
#define W_FIRST   180                   /* the first sync looked for this far (samples) each side, */
#define W_NEXT    60                    /* ... the others */

/* the line clock (sstv_pd.h, FADES) */
#define CLK_N     6                     /* the syncs that make it a clock: before, the last sync found */
#define AGREE     (4 * 16)              /* a sync agrees with the one before within this, 1/16 sample */
#define W_CLK     8                     /* a sync looked for this far each side of the clock, and ... */
#define DRIFT_PPM 300                   /* ... before CLK_N: two clocks this far apart, each frame */

/* a picture joined late (sstv_pd.h, NO START HEARD) */
#define JOIN_AVG  8                     /* samples smoothed */
#define JOIN_LOW4 F4(1350)              /* under it: a sync */
#define JOIN_TOL  6                     /* samples: a sync from its place */
#define JOIN_OFF4 F4(100)               /* tuned this far off at most, */
#define JOIN_SAME4 F4(40)               /* ... the syncs of one run alike */

/* the mixer: 32767 cos(2 pi 1700 n / 12000), n 0..119 (17 turns in 120
 * samples); sin at n is cos at n + 90. Made by a script:
 * round(32767 * cos(2 * pi * 17 * n / 120)) */
static const int16_t mix_cos[120] = {
    32767, 20621, -6813, -29196, -29934, -8481, 19260, 32722, 21925, -5126, -28377, -30591,
    -10126, 17846, 32587, 23170, -3425, -27481, -31163, -11743, 16384, 32364, 24351, -1715,
    -26509, -31650, -13328, 14876, 32051, 25465, 0, -25465, -32051, -14876, 13328, 31650,
    26509, 1715, -24351, -32364, -16383, 11743, 31163, 27481, 3425, -23170, -32587, -17846,
    10126, 30591, 28377, 5126, -21925, -32722, -19260, 8481, 29934, 29196, 6813, -20621,
    -32767, -20621, 6813, 29196, 29934, 8481, -19260, -32722, -21925, 5126, 28377, 30591,
    10126, -17846, -32587, -23170, 3425, 27481, 31163, 11743, -16384, -32364, -24351, 1715,
    26509, 31650, 13328, -14876, -32051, -25465, 0, 25465, 32051, 14876, -13328, -31650,
    -26509, -1715, 24351, 32364, 16383, -11743, -31163, -27481, -3425, 23170, 32587, 17846,
    -10126, -30591, -28377, -5126, 21925, 32722, 19260, -8481, -29934, -29196, -6813, 20621,
};
#define MIX_HZ 1700

/* the low-pass after the mixer: 31 taps, a Hamming-windowed sinc cut at
 * 1300 Hz, Q15 summing to 32768 (0 dB to 600 Hz, -4 at 1200, under -55 dB
 * from 2000 Hz: the mixer's image at -2800..-4000 Hz is gone) */
static const int16_t lpf[SSTV_PD_TAPS] = {
    -39, -7, 52, 139, 206, 162, -72, -477, -875, -959, -416, 899, 2826, 4898, 6498, 7098,
    6498, 4898, 2826, 899, -416, -959, -875, -477, -72, 162, 206, 139, 52, -7, -39,
};

/* 65536 / (2 pi) atan(i / 256), i 0..256: an eighth of a turn in 1/65536 turns */
static const int16_t atan_t[257] = {
    0, 41, 81, 122, 163, 204, 244, 285, 326, 367, 407, 448, 489, 529, 570, 610, 651, 692, 732,
    773, 813, 854, 894, 935, 975, 1015, 1056, 1096, 1136, 1177, 1217, 1257, 1297, 1337, 1377,
    1417, 1457, 1497, 1537, 1577, 1617, 1656, 1696, 1736, 1775, 1815, 1854, 1894, 1933, 1973,
    2012, 2051, 2090, 2129, 2168, 2207, 2246, 2285, 2324, 2363, 2401, 2440, 2478, 2517, 2555,
    2594, 2632, 2670, 2708, 2746, 2784, 2822, 2860, 2897, 2935, 2973, 3010, 3047, 3085, 3122,
    3159, 3196, 3233, 3270, 3307, 3344, 3380, 3417, 3453, 3490, 3526, 3562, 3599, 3635, 3670,
    3706, 3742, 3778, 3813, 3849, 3884, 3920, 3955, 3990, 4025, 4060, 4095, 4129, 4164, 4199,
    4233, 4267, 4302, 4336, 4370, 4404, 4438, 4471, 4505, 4539, 4572, 4605, 4639, 4672, 4705,
    4738, 4771, 4803, 4836, 4869, 4901, 4933, 4966, 4998, 5030, 5062, 5094, 5125, 5157, 5188,
    5220, 5251, 5282, 5313, 5344, 5375, 5406, 5437, 5467, 5498, 5528, 5559, 5589, 5619, 5649,
    5679, 5708, 5738, 5768, 5797, 5826, 5856, 5885, 5914, 5943, 5972, 6000, 6029, 6058, 6086,
    6114, 6142, 6171, 6199, 6227, 6254, 6282, 6310, 6337, 6365, 6392, 6419, 6446, 6473, 6500,
    6527, 6554, 6580, 6607, 6633, 6660, 6686, 6712, 6738, 6764, 6790, 6815, 6841, 6867, 6892,
    6917, 6943, 6968, 6993, 7018, 7043, 7068, 7092, 7117, 7141, 7166, 7190, 7214, 7238, 7262,
    7286, 7310, 7334, 7358, 7381, 7405, 7428, 7451, 7475, 7498, 7521, 7544, 7566, 7589, 7612,
    7635, 7657, 7679, 7702, 7724, 7746, 7768, 7790, 7812, 7834, 7856, 7877, 7899, 7920, 7942,
    7963, 7984, 8005, 8026, 8047, 8068, 8089, 8110, 8131, 8151, 8172, 8192,
};

const struct sstv_pd_mode *sstv_pd_mode(int vis)
{
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++)
        if (modes[i].vis == vis)
            return &modes[i];
    return 0;
}

int sstv_pd_rows(int vis)
{
    const struct sstv_pd_mode *m = sstv_pd_mode(vis);

    return m ? m->lines * SSTV_PD_W / m->w : 0;
}

static void scan_add(struct sstv_pd_lay *l, int kind, int32_t off_us, uint32_t len_us, int slot)
{
    struct sstv_pd_scan *s = &l->s[kind][l->n[kind]++];

    s->off_us = off_us;
    s->len_us = len_us;
    s->slot = (uint8_t)slot;
}

/* @m's frame, from the paper's timing sequences (sstv_pd.h); every offset
 * from the frame's sync's start */
static void layout(const struct sstv_pd_mode *m, struct sstv_pd_lay *l)
{
    uint32_t s = m->scan_us;

    memset(l, 0, sizeof *l);
    l->lines_per = 1;
    l->kinds = 1;
    switch (m->family) {
    case SSTV_F_SCOTTIE:
        /* separator, green, separator, blue, SYNC, porch, red: the frame
         * is a line seen from its sync; the first line's starting sync and
         * its separator, green, separator and blue come before */
        l->sync_us = SC_SYNC_US;
        l->porch_us = SC_SEP_US;
        l->frame_us = 3 * SC_SEP_US + SC_SYNC_US + 3 * s;
        l->first_us = SC_SYNC_US + 2 * SC_SEP_US + 2 * s;
        l->lead = 1;
        scan_add(l, 0, -(int32_t)(SC_SEP_US + 2 * s), s, 1);   /* green */
        scan_add(l, 0, -(int32_t)s, s, 2);                      /* blue */
        scan_add(l, 0, SC_SYNC_US + SC_SEP_US, s, 0);           /* red */
        l->out[0] = OUT_RGB;
        break;
    case SSTV_F_R36:
        /* sync, porch, Y, separator, porch, R-Y (even lines) or B-Y (odd) */
        l->sync_us = RB_SYNC_US;
        l->porch_us = RB_PORCH_US;
        l->frame_us = RB_SYNC_US + RB_PORCH_US + s + RB_SEP_US + RB_CPORCH_US + s / 2;
        l->kinds = 2;
        scan_add(l, 0, RB_SYNC_US + RB_PORCH_US, s, 0);                                 /* Y, even */
        scan_add(l, 0, RB_SYNC_US + RB_PORCH_US + s + RB_SEP_US + RB_CPORCH_US, s / 2, 1);   /* R-Y */
        scan_add(l, 1, RB_SYNC_US + RB_PORCH_US, s, 3);                                 /* Y, odd */
        scan_add(l, 1, RB_SYNC_US + RB_PORCH_US + s + RB_SEP_US + RB_CPORCH_US, s / 2, 2);   /* B-Y */
        l->out[0] = OUT_NONE;
        l->out[1] = OUT_YC2;
        break;
    case SSTV_F_R72:
        /* sync, porch, Y, separator, porch, R-Y, separator, porch, B-Y */
        l->sync_us = RB_SYNC_US;
        l->porch_us = RB_PORCH_US;
        l->frame_us = RB_SYNC_US + RB_PORCH_US + s + 2 * (RB_SEP_US + RB_CPORCH_US + s / 2);
        scan_add(l, 0, RB_SYNC_US + RB_PORCH_US, s, 0);
        scan_add(l, 0, RB_SYNC_US + RB_PORCH_US + s + RB_SEP_US + RB_CPORCH_US, s / 2, 1);
        scan_add(l, 0, RB_SYNC_US + RB_PORCH_US + s + 2 * (RB_SEP_US + RB_CPORCH_US) + s / 2, s / 2, 2);
        l->out[0] = OUT_YC;
        break;
    default:
        /* PD, a pair of lines: sync, porch, Y0, R-Y, B-Y, Y1 */
        l->sync_us = PD_SYNC_US;
        l->porch_us = PD_PORCH_US;
        l->frame_us = PD_SYNC_US + PD_PORCH_US + 4 * s;
        l->lines_per = 2;
        for (int c = 0; c < 4; c++)
            scan_add(l, 0, (int32_t)(PD_SYNC_US + PD_PORCH_US + c * s), s, c);
        l->out[0] = OUT_YC2;
        break;
    }
}

int sstv_pd_tenths(int vis)
{
    const struct sstv_pd_mode *m = sstv_pd_mode(vis);
    struct sstv_pd_lay l;

    if (!m)
        return 0;
    layout(m, &l);
    return (int)(((uint64_t)(m->lines / l.lines_per) * l.frame_us + 50000) / 100000);
}

void sstv_pd_reset(struct sstv_pd *d)
{
    struct sstv_pd_cb cb = d->cb;

    memset(d, 0, sizeof *d);
    d->cb = cb;
}

void sstv_pd_init(struct sstv_pd *d, const struct sstv_pd_cb *cb)
{
    d->cb = *cb;
    sstv_pd_reset(d);
}

int sstv_pd_busy(const struct sstv_pd *d)
{
    return d->m != 0;
}

/* ------------------------------------------------------------ the frequency */

/* atan2(@y, @x) in 1/65536 turns, -32768..32768 */
static int32_t angle(int64_t y, int64_t x)
{
    uint64_t ax = x < 0 ? (uint64_t)-x : (uint64_t)x, ay = y < 0 ? (uint64_t)-y : (uint64_t)y;
    uint32_t lo, hi, r;
    int32_t a;

    while ((ax | ay) >> 15) {
        ax >>= 1;
        ay >>= 1;
    }
    if (!ax && !ay)
        return 0;
    lo = (uint32_t)(ax < ay ? ax : ay);
    hi = (uint32_t)(ax < ay ? ay : ax);
    r = (lo << 16) / hi;                /* 0..65536 */
    a = atan_t[r >> 8];
    if (r < 65536)
        a += (int32_t)(atan_t[(r >> 8) + 1] - atan_t[r >> 8]) * (int32_t)(r & 255) >> 8;
    if (ay > ax)
        a = 16384 - a;
    if (x < 0)
        a = 32768 - a;
    return y < 0 ? -a : a;
}

/* one sample in: its frequency (quarter Hz) out. Mixed down by 1700 Hz,
 * low-passed, and the phase step from the sample before. */
static int32_t freq4(struct sstv_pd *d, int16_t x)
{
    int32_t c = mix_cos[d->ph], s = mix_cos[d->ph < 30 ? d->ph + 90 : d->ph - 30];
    int32_t ai = 0, aq = 0, a;
    const int16_t *pi, *pq;

    d->ph = d->ph == 119 ? 0 : d->ph + 1;
    d->xn = d->xn ? d->xn - 1 : SSTV_PD_TAPS - 1;
    d->xi[d->xn] = d->xi[d->xn + SSTV_PD_TAPS] = (int16_t)(x * c >> 15);
    d->xq[d->xn] = d->xq[d->xn + SSTV_PD_TAPS] = (int16_t)(-(x * s) >> 15);
    pi = &d->xi[d->xn];
    pq = &d->xq[d->xn];
    for (int k = 0; k < SSTV_PD_TAPS; k++) {
        ai += lpf[k] * pi[k];
        aq += lpf[k] * pq[k];
    }
    ai >>= 8;                           /* 23 bits */
    aq >>= 8;
    a = angle((int64_t)d->li * aq - (int64_t)d->lq * ai, (int64_t)d->li * ai + (int64_t)d->lq * aq);
    d->li = ai;
    d->lq = aq;
    /* a turn a sample is 12000 Hz: 48000 quarter Hz per 65536 */
    return F4(MIX_HZ) + a * 375 / 512;
}

static int32_t ring(const struct sstv_pd *d, int64_t i)
{
    return d->f[(uint32_t)i & (SSTV_PD_RING - 1)];
}

/* ------------------------------------------------------------ the VIS */

/* the mean of blocks [@a, @b), quarter Hz */
static int32_t blk_mean(const struct sstv_pd *d, uint32_t a, uint32_t b)
{
    int32_t s = 0;

    for (uint32_t k = a; k < b; k++)
        s += d->blk[k & (SSTV_PD_BLKS - 1)];
    return s / (int32_t)(BLK_N * (b - a));
}

static int32_t absl(int32_t v)
{
    return v < 0 ? -v : v;
}

int sstv_pd_flags(const struct sstv_pd *d)
{
    return d->flags | (d->m && d->miss >= 2 ? SSTV_PD_MISSING : 0);
}

static void finish(struct sstv_pd *d, int lost)
{
    d->m = 0;
    d->cand = 0;
    if (d->cb.end)
        d->cb.end(lost);
}

/* a picture of @m about to come, all but where its first sync is; one
 * still coming in is over */
static void prepare(struct sstv_pd *d, const struct sstv_pd_mode *m)
{
    if (d->m)
        finish(d, !(d->flags & SSTV_PD_JOINED));
    d->m = m;
    d->cand = 0;
    d->flags = 0;
    memset(&d->c, 0, sizeof d->c);
    layout(d->m, &d->lay);
    d->sync_n = US_N(d->lay.sync_us);
    d->porch_n = US_N(d->lay.porch_us);
    d->nominal = d->period = Q16_US(d->lay.frame_us);
    d->frame = d->miss = d->acc_n = d->ev = d->px = 0;
    d->frames = d->m->lines / d->lay.lines_per;
    d->rows = d->m->lines * SSTV_PD_W / d->m->w;
}

/* a picture begins at the header's best place */
static void begin(struct sstv_pd *d)
{
    const struct sstv_pd_mode *m = sstv_pd_mode(d->cand_vis);

    if (!m) {
        d->cand = 0;
        return;
    }
    prepare(d, m);
    d->vis_from = d->nb + AGAIN_B;
    d->lead = d->lay.lead;
    d->pred = ((int64_t)d->cand_at * BLK_N << 16) + (d->lead ? 0 : Q16_US(d->lay.first_us));
    d->off4 = d->cand_off4;
    if (d->cb.start)
        d->cb.start(d->m->vis);
}

/* A header whose stop bit ended at the block boundary just reached? The
 * leader's last 90 ms (their mean is 1900 Hz: the tuning), then the start
 * bit, eight bits and the stop bit, each its middle 20 ms of 30. One of
 * our codes with even parity: the place with the least error over CAND_B
 * ms. */
static void vis(struct sstv_pd *d)
{
    uint32_t b = d->nb;
    int32_t l1, l2, off4, score = 0;
    int ones = 0, code = 0, ok = 1;

    if (b >= 400 && b >= d->vis_from) {
        l1 = blk_mean(d, b - 395, b - 350);
        l2 = blk_mean(d, b - 350, b - 305);
        off4 = (l1 + l2) / 2 - F4(1900);
        ok = absl(l1 - l2) <= LEAD_TOL4 && absl(off4) <= TUNE4;
        for (int j = 0; j < 10 && ok; j++) {
            uint32_t a = b - 10 * BIT_B + (uint32_t)j * BIT_B + 5;
            int32_t m = blk_mean(d, a, a + 20) - off4;

            if (j == 0 || j == 9) {
                ok = absl(m - F4(1200)) <= VIS_TOL4;
                score += absl(m - F4(1200));
            } else if (absl(m - F4(1100)) <= VIS_TOL4) {
                ones++;
                if (j < 8)
                    code |= 1 << (j - 1);
                score += absl(m - F4(1100));
            } else if (absl(m - F4(1300)) <= VIS_TOL4) {
                score += absl(m - F4(1300));
            } else {
                ok = 0;
            }
        }
        if (ok && !(ones & 1) && sstv_pd_mode(code)) {
            if (!d->cand) {
                d->cand = 1;
                d->cand_first = b;
                d->cand_score = 0x7FFFFFFF;
            }
            if (score < d->cand_score) {
                d->cand_score = score;
                d->cand_at = b;
                d->cand_vis = code;
                d->cand_off4 = off4;
            }
        }
    }
    if (d->cand && b >= d->cand_first + CAND_B)
        begin(d);
}

/* ------------------------------------------------------------ the picture */

static uint8_t clamp8(int32_t v)
{
    return (uint8_t)(v < 0 ? 0 : v > 255  ? 255 : v);
}

/* the paper's Appendix B, Y, R-Y, B-Y (0..255) to R, G, B: its factors
 * times 1000, over 256000, rounded */
static uint8_t yc(int32_t v)
{
    return clamp8((v + (v < 0 ? -128000 : 128000)) / 256000);
}

static void to_rgb(int y, int ry, int by, uint8_t *out)
{
    int32_t l = 298082 * (y - 16);

    out[0] = yc(l + 408583 * (ry - 128));
    out[1] = yc(l - 100291 * (by - 128) - 208120 * (ry - 128));
    out[2] = yc(l + 516411 * (by - 128));
}

/* the source rows gathered into acc[] out as their row of the picture */
static void flush(struct sstv_pd *d)
{
    int n = d->acc_n;

    if (!n)
        return;
    for (int i = 0; i < SSTV_PD_W * 3; i++)
        d->rgb[i] = (uint8_t)((d->acc[i] + n / 2) / n);
    d->acc_n = 0;
    if (d->cb.line)
        d->cb.line(d->acc_row, d->rgb);
}

/* source row @sy into the picture's rows: Y in @y with comp[]'s R-Y and
 * B-Y, or (@y 0: Scottie) comp[]'s R, G, B */
static void row(struct sstv_pd *d, int sy, const uint8_t *y)
{
    int dy = sy * d->rows / d->m->lines;
    uint8_t px[3];

    if (d->acc_n && dy != d->acc_row)
        flush(d);
    if (!d->acc_n)
        memset(d->acc, 0, sizeof d->acc);
    d->acc_row = dy;
    for (int x = 0; x < SSTV_PD_W; x++) {
        if (y) {
            to_rgb(y[x], d->comp[1][x], d->comp[2][x], px);
        } else {
            px[0] = d->comp[0][x];
            px[1] = d->comp[1][x];
            px[2] = d->comp[2][x];
        }
        d->acc[x * 3] += px[0];
        d->acc[x * 3 + 1] += px[1];
        d->acc[x * 3 + 2] += px[2];
    }
    d->acc_n++;
    if (sy == d->m->lines - 1)
        flush(d);
}

/* +1 a sample under the sync's threshold, else -1 */
static int low(const struct sstv_pd *d, int64_t i, int32_t thr)
{
    return ring(d, i) < thr ? 1 : -1;
}

/* A frame (a line, a pair for PD), a step at a time as its samples come:
 * its scans and its sync in time order. The sync looked for about where it
 * should be; a scan read a pixel at a time as soon as the pixel's samples
 * are in (so that only a sync's search is kept, whatever the scan's
 * length), each picture pixel the mean frequency over its part of the
 * scan; a scan after the sync placed from the sync found, one before it
 * (Scottie's green and blue) from where the syncs so far said it would
 * be. The sync's place: the most samples under 1350 Hz in its length, and
 * over it in the porch after, those counted PORCH_K times (the first sync
 * may follow the VIS's 1200 Hz stop bit: only its end, the porch, tells
 * where it is); the middle of a tie. */
#define PORCH_K   4

/* ------------------------------------------------------------ the line clock */

static int trained(const struct sstv_pd *d)
{
    return d->c.n >= CLK_N;
}

/* the clock's slope: what a frame lasts more than the nominal, samples << 16 */
static int64_t slope(const struct sstv_pd_clock *c)
{
    int64_t den = c->n * c->skk - c->sk * c->sk;

    return den > 0 ? (c->n * c->sky - c->sk * c->sy) * 4096 / den : 0;
}

/* where the clock has frame @k's sync, samples << 16 */
static int64_t clock_at(const struct sstv_pd *d, int k)
{
    const struct sstv_pd_clock *c = &d->c;

    return c->t0 + k * d->nominal + (c->sy * 4096 + slope(c) * (c->n * (int64_t)k - c->sk)) / c->n;
}

static void clock_add(struct sstv_pd_clock *c, int k, int y)
{
    c->sk += k;
    c->skk += (int64_t)k * k;
    c->sy += y;
    c->sky += (int64_t)k * y;
    c->n++;
    c->last = k;
}

/* frame @k's sync found at @t: into the clock with the next, if they agree */
static void clock_hit(struct sstv_pd *d, int k, int64_t t)
{
    struct sstv_pd_clock *c = &d->c;
    int64_t want;
    int y, dy, lim = AGREE;

    if (!c->n && !c->pend)
        c->t0 = t - k * d->nominal;
    y = (int)((t - c->t0 - k * d->nominal) >> 12);
    dy = y - c->py;
    want = trained(d) ? slope(c) >> 12 : 0;
    if (!trained(d))                    /* the sender's clock not known yet: 0.5 % */
        lim += (int)((d->nominal / 200) >> 12);
    if (c->pend && c->pk == k - 1 && dy - want <= lim && want - dy <= lim) {
        c->run++;
        if (!(d->flags & SSTV_PD_GONE) || c->run > 2)   /* two of noise agree too often */
            clock_add(c, c->pk, c->py);
    } else {
        c->run = 1;
    }
    c->pk = k;
    c->py = y;
    c->pend = 1;
}

/* how far each side of its place a sync is looked for, samples: the more
 * the longer it is since one was heard */
static int search_w(const struct sstv_pd *d)
{
    int64_t w;
    int since = d->frame - d->c.last;

    if (!d->frame)
        return W_FIRST;
    if (trained(d))                     /* the slope is good to a few samples over n^1.5 frames */
        w = W_CLK + 14 * since / d->c.n;
    else
        w = W_NEXT + (d->c.n ? since * (d->nominal / 1000000 * DRIFT_PPM) >> 16 : 0);
    return w > W_FIRST ? W_FIRST : (int)w;
}

/* this frame's scans: of its kind, how many, and how many before the sync */
static const struct sstv_pd_scan *scans(const struct sstv_pd *d, int *n, int *before)
{
    int k = d->frame % d->lay.kinds, b = 0;

    *n = d->lay.n[k];
    while (b < *n && d->lay.s[k][b].off_us < 0)
        b++;
    *before = b;
    return d->lay.s[k];
}

/* the best place of a sync within @w samples of @p0: how good (half of
 * sync_n + PORCH_K * porch_n or more: a sync), and where in *@at */
static int find_sync(const struct sstv_pd *d, int64_t p0, int w, int64_t *at)
{
    int sn = d->sync_n, pn = d->porch_n, sc = 0, po = 0, best, run_end = 0;
    int64_t s = p0 - w, best_s = s;
    int32_t thr = F4(1350) + d->off4;

    for (int i = 0; i < sn; i++)
        sc += low(d, s + i, thr);
    for (int i = 0; i < pn; i++)
        po -= low(d, s + sn + i, thr);
    best = sc + PORCH_K * po;
    for (s = p0 - w + 1; s <= p0 + w; s++) {
        int edge = low(d, s + sn - 1, thr);

        sc += edge - low(d, s - 1, thr);
        po += edge - low(d, s + sn + pn - 1, thr);
        if (sc + PORCH_K * po > best) {
            best = sc + PORCH_K * po;
            best_s = s;
            run_end = 0;
        } else if (sc + PORCH_K * po == best && s == best_s + run_end + 1) {
            run_end++;
        }
    }
    *at = best_s + run_end / 2;
    return best;
}

/* a sync not where the clock expects it: BACK_ELSE of them running, each a
 * frame after the one before, and the clock is set anew by them (audio
 * dropped, or the clock was wrong). 1 if so */
#define BACK_ELSE 4
static int elsewhere(struct sstv_pd *d, int64_t t)
{
    struct sstv_pd_clock *c = &d->c;
    int y = (int)((t - c->t0 - d->frame * d->nominal) >> 12), dy = y - c->ay - (int)(slope(c) >> 12);

    c->arun = c->arun && c->ak == d->frame - 1 && dy <= AGREE && dy >= -AGREE ? c->arun + 1 : 1;
    c->ak = d->frame;
    c->ay = y;
    if (c->arun < BACK_ELSE)
        return 0;
    memset(c, 0, sizeof *c);
    return 1;
}

/* the tuning followed by the tone of the sync at @s (only syncs that agree
 * are asked: noise would lead it away) */
static void tune(struct sstv_pd *d, int64_t s)
{
    int32_t sum = 0;

    for (int i = 24; i < d->sync_n - 24; i++)
        sum += ring(d, s + i);
    sum /= d->sync_n - 48;
    if (absl(sum - F4(1200) - d->off4) < F4(100))
        d->off4 += (sum - F4(1200) - d->off4) / 8;
}

static void sync_step(struct sstv_pd *d)
{
    int w = search_w(d), whole = d->sync_n + PORCH_K * d->porch_n, best;
    int64_t p0 = (d->pred + 32768) >> 16, best_s, t = d->pred;

    best = find_sync(d, p0, w, &best_s);
    if (best >= whole / 2) {
        t = best_s << 16;
    } else {
        d->miss++;
    }
    d->t = t;
    if (d->lead) {                      /* Scottie's starting sync: the first line placed from it */
        d->lead = 0;
        d->pred = t + Q16_US(d->lay.first_us);
        return;
    }
    if (best >= whole * 5 / 8) {
        clock_hit(d, d->frame, t);
        if (d->c.run >= SSTV_PD_BACK)
            tune(d, best_s);
        if (d->c.run >= 2 && !(d->flags & SSTV_PD_GONE))
            d->miss = 0;
        if (d->c.run >= SSTV_PD_BACK && d->flags & SSTV_PD_GONE) {
            d->flags = (d->flags & ~SSTV_PD_GONE) | SSTV_PD_RESUMED;
            d->miss = 0;
        }
    } else {
        d->c.run = d->c.pend = 0;
        if (trained(d) && w < W_NEXT && find_sync(d, p0, W_NEXT, &best_s) >= whole * 3 / 4 &&
            elsewhere(d, best_s << 16)) {
            d->t = best_s << 16;
            clock_hit(d, d->frame, d->t);
        }
    }
    if (d->miss >= SSTV_PD_MISS)
        d->flags |= SSTV_PD_GONE;
    if (trained(d))
        d->period = d->nominal + slope(&d->c);
    d->ev++;
}

/* pixel @x's start in scan @s (x = SSTV_PD_W: its end), samples << 16:
 * the sender's clock as the syncs have measured it, the scan as much
 * longer or shorter as the frame (the slant within a line) */
static int64_t scan_at(const struct sstv_pd *d, const struct sstv_pd_scan *s, int x)
{
    int64_t at = (s->off_us < 0 ? d->pred : d->t) + Q16_US(s->off_us) * d->period / d->nominal;

    return at + x * (Q16_US(s->len_us) * d->period / d->nominal) / SSTV_PD_W;
}

/* the next pixel of scan @s, its samples all in */
static void pixel_step(struct sstv_pd *d, const struct sstv_pd_scan *s)
{
    int32_t lo = BLACK4 - F4(100) + d->off4, hi = BLACK4 + SPAN4 + F4(100) + d->off4;
    int x = d->px;
    int64_t a = (scan_at(d, s, x) + 32768) >> 16, b = (scan_at(d, s, x + 1) + 32768) >> 16;
    int32_t sum = 0, v;

    if (b <= a)
        b = a + 1;
    for (int64_t i = a; i < b; i++) {
        int32_t f = ring(d, i);         /* a click (noise) counts no more than the band's edge */

        sum += f < lo ? lo : f > hi ? hi : f;
    }
    v = sum / (int32_t)(b - a) - BLACK4 - d->off4;
    d->comp[s->slot][x] = v <= 0 ? 0 : clamp8((v * 255 + SPAN4 / 2) / SPAN4);
    if (++d->px == SSTV_PD_W) {
        d->px = 0;
        d->ev++;
    }
}

/* the frame done: its rows out, the next frame's looked for */
static void frame_done(struct sstv_pd *d)
{
    int line = d->frame * d->lay.lines_per;

    switch (d->lay.out[d->frame % d->lay.kinds]) {
    case OUT_YC2:                       /* PD's pair; Robot 36's even line and this, the odd */
        line += d->lay.lines_per - 2;
        row(d, line, d->comp[0]);
        row(d, line + 1, d->comp[3]);
        break;
    case OUT_YC:
        row(d, line, d->comp[0]);
        break;
    case OUT_RGB:
        row(d, line, 0);
        break;
    default:
        break;
    }
    d->frame++;
    if (trained(d))
        d->pred = clock_at(d, d->frame);
    else if (d->c.pend || !d->c.n)      /* from the sync just found (or none yet) */
        d->pred = d->t + d->period;
    else
        d->pred += d->period;
    d->ev = 0;
    if (d->frame >= d->frames) {
        /* joined late, its end was before the last row's time: no sign of a loss */
        finish(d, (d->flags & (SSTV_PD_GONE | SSTV_PD_RESUMED | SSTV_PD_JOINED)) == SSTV_PD_GONE);
    } else if (d->flags & SSTV_PD_GONE && !d->c.n) {
        flush(d);                       /* never more than the VIS */
        finish(d, 1);
    }
}

/* ------------------------------------------------------------ joined late */

/* the run of syncs in j.e[] is @m's: as many as it takes, each in its place */
static int run_of(const struct sstv_pd *d, const struct sstv_pd_mode *m, const struct sstv_pd_lay *l)
{
    const struct sstv_pd_join *j = &d->j;
    int need = m->family == SSTV_F_R36 ? SSTV_PD_RUN36 : SSTV_PD_RUN;
    int64_t t = Q16_US(l->frame_us), mean;

    if (j->kind != (l->sync_us == PD_SYNC_US) || j->n < need)
        return 0;
    mean = ((j->e[0] - j->e[need - 1]) << 16) / (need - 1);
    if (mean - t > t / 1000 + 32768 || t - mean > t / 1000 + 32768)
        return 0;
    for (int i = 1; i < need; i++) {
        int64_t at = ((j->e[0] - j->e[i]) << 16) - i * mean;

        if (at > JOIN_TOL << 16 || at < -(JOIN_TOL << 16) || absl(j->off4[i] - j->off4[0]) > JOIN_SAME4)
            return 0;
    }
    if (m->family == SSTV_F_R36)        /* its separators 1500 and 2300 Hz by turns */
        for (int i = 1; i < need - 1; i++)
            if (absl(j->sep4[i] - j->sep4[i - 1]) < F4(400) ||
                (i > 1 && (j->sep4[i] > j->sep4[i - 1]) == (j->sep4[i - 1] > j->sep4[i - 2])))
                return 0;
    return need;
}

/* a picture already on its way: the frame of the sync just heard is our
 * frame 0, or the next one (@next: Scottie's, as half of this line has gone
 * by; Robot 36's, if this line is an odd one: the one before it was even),
 * the clock set by the syncs heard */
static void join(struct sstv_pd *d)
{
    struct sstv_pd_join *j = &d->j;
    struct sstv_pd_lay l;
    int n = 0, next = 0;

    if (d->m && !(d->flags & SSTV_PD_GONE))
        return;
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        layout(&modes[i], &l);
        if (!(n = run_of(d, &modes[i], &l)))
            continue;
        next = l.s[0][0].off_us < 0 || (modes[i].family == SSTV_F_R36 && j->sep4[0] < j->sep4[1]);
        prepare(d, &modes[i]);
        break;
    }
    if (!n)
        return;
    d->flags = SSTV_PD_JOINED;
    d->lead = 0;
    d->off4 = j->off4[0];
    d->c.t0 = ((j->e[0] - d->sync_n) << 16) + next * d->nominal;
    for (int i = n - 1; i >= 0; i--)
        clock_add(&d->c, -next - i,
                  (int)((((j->e[i] - d->sync_n) << 16) - d->c.t0 + (next + i) * d->nominal) >> 12));
    d->pred = clock_at(d, 0);
    j->n = 0;
    if (d->cb.start)
        d->cb.start(d->m->vis);
}

/* the newest frequency, sample @d->n - 1, looked at for syncs */
static void pulses(struct sstv_pd *d, int32_t f)
{
    struct sstv_pd_join *j = &d->j;
    int64_t i = d->n - 1, at = i - j->end;
    int32_t avg;

    j->sum += f - (d->n > JOIN_AVG ? ring(d, i - JOIN_AVG) : 0);
    avg = j->sum / JOIN_AVG;
    if (avg < JOIN_LOW4) {
        if (!j->from) {
            j->from = i;
            j->tone = j->tones = 0;
        } else if (i - j->from > 24) {  /* the average's own edge gone by */
            j->tone += f;
            j->tones++;
        }
        return;
    }
    if (j->from) {
        int len = (int)(i - j->from), kind = len > US_N(RB_SYNC_US) + 24, want = US_N(kind ? PD_SYNC_US : RB_SYNC_US);

        j->from = 0;
        if (len <= 24) {                /* a click */
            j->odd += len;
            return;
        }
        if (len < want - 24 || len > want + 24 || (j->n && kind != j->kind))
            j->n = 0;                   /* not a sync, or another's: the run is over */
        if (len >= want - 24 && len <= want + 24) {
            if (j->odd > at / 8)
                j->n = 0;               /* too much since that no picture sends */
            for (int k = SSTV_PD_RUN36 - 1; k > 0; k--) {
                j->e[k] = j->e[k - 1];
                j->off4[k] = j->off4[k - 1];
                j->sep4[k] = j->sep4[k - 1];
            }
            j->kind = kind;
            j->e[0] = i - JOIN_AVG / 2;
            j->off4[0] = (int16_t)(j->tone / (j->tones ? j->tones : 1) - F4(1200));
            j->sep4[0] = (int16_t)(j->seps ? j->sep / j->seps : 0);
            if (j->n < SSTV_PD_RUN36)
                j->n++;
            if (absl(j->off4[0]) > JOIN_OFF4)
                j->n = 0;
        }
        j->end = i - JOIN_AVG / 2;
        j->odd = j->sep = j->seps = 0;
        if (j->n >= SSTV_PD_RUN)
            join(d);
        return;
    }
    if (avg > F4(2450))
        j->odd++;
    /* Robot 36's separator, between its Y and its colour difference */
    if (at >= US_N(RB_PORCH_US + 88000) + JOIN_AVG && at < US_N(RB_PORCH_US + 88000 + RB_SEP_US) - JOIN_AVG) {
        j->sep += f;
        j->seps++;
    }
}

/* the frame's next step, if its samples are all in: the sync's latest
 * place and its porch, or the scan's next pixel */
static int step(struct sstv_pd *d)
{
    int n, before, e = d->ev;
    const struct sstv_pd_scan *s = scans(d, &n, &before);

    if (d->lead || e == before) {
        if (d->n <= ((d->pred + 32768) >> 16) + search_w(d) + d->sync_n + d->porch_n)
            return 0;
        sync_step(d);
        return 1;
    }
    if (e == n + 1) {
        frame_done(d);
        return 1;
    }
    s += e < before ? e : e - 1;
    if (d->n <= (scan_at(d, s, d->px + 1) + 32768) >> 16)
        return 0;
    pixel_step(d, s);
    return 1;
}

void sstv_pd_push(struct sstv_pd *d, const int16_t *x, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        int32_t f = freq4(d, x[i]);

        d->f[(uint32_t)d->n & (SSTV_PD_RING - 1)] = (int16_t)(f < -32768 ? -32768 : f > 32767 ? 32767 : f);
        d->n++;
        pulses(d, f);
        d->blk_sum += f;
        if (d->n % BLK_N == 0) {
            d->blk[d->nb & (SSTV_PD_BLKS - 1)] = d->blk_sum;
            d->blk_sum = 0;
            d->nb++;
            vis(d);                     /* during a picture too: a new one may begin in a fade */
        }
        while (d->m && step(d))
            ;
    }
}
