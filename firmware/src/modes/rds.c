/* RDS, the ARM's part: from the SHARC's complex baseband of the 57 kHz
 * subcarrier (src/dsp/rds.c: 6000 samples a second, I and Q words tagged
 * RDS_TAG_I, RDS_TAG_Q) to the station's data (IEC 62106 / EN 50067).
 *
 * The subcarrier carries 1187.5 bit/s: each bit differentially coded
 * (the bit sent is the data bit XOR the one sent before), then as a
 * biphase symbol, a pair of chips of opposite sign at 2375 chips/s, on
 * a suppressed carrier (DSB-SC: BPSK of the chips). So:
 *
 *   1. AGC: the samples to about unit magnitude.
 *   2. A Costas loop: the carrier's phase (and the little offset there
 *      is: the station's 57 kHz and our clock are both crystals). Its
 *      180 degree ambiguity does not matter: step 5 is differential.
 *   3. The chip clock (2375 Hz, 2.53 samples a chip): locked to the zero
 *      crossings of the real part, which fall on chip edges; each chip is
 *      taken half a chip later, interpolated. (Integrating from edge to
 *      edge instead was worse on the radio: 32 % of the bits' chip pairs
 *      with the same sign against 17 %; the 2.4 kHz low-pass spreads each
 *      edge over much of a chip.)
 *   4. Chips into bits: a bit's two chips have opposite signs; pairs
 *      across a bit edge have the same sign half the time. Of the two
 *      ways to pair, the one with fewer same-sign pairs is taken.
 *   5. Differential decoding: the data bit is this bit XOR the last.
 *   6. Blocks: 26 bits, 16 of data and a 10-bit check word, the CRC of
 *      the data (g(x) = x^10 + x^8 + x^7 + x^5 + x^4 + x^3 + 1) XOR an
 *      offset word that names the block: A, B, C, C' or D. Sync is two
 *      named blocks a whole number of blocks apart, in order; it is lost
 *      after 8 bad blocks in the last 16. While in sync a block whose check
 *      is wrong is corrected if the error is a burst of FIX_MAX bits or
 *      fewer (the code corrects up to 5, EN 50067 annex B): the syndrome
 *      left over names the burst (fix[], made once).
 *   7. Groups (A B C D): A is the PI code; B the group's type, TP, PTY;
 *      0A/0B: two characters of the PS name (and TA, M/S); 2A: four of
 *      the radio text, 2B: two; 4A: the clock time.
 *   8. What is believed (#279): a mended block may be rubbish that looked
 *      like a short burst (FIX_MAX below), and a wrong block B puts right
 *      letters in the wrong place or wipes the text; and one rubbish
 *      block in 1024 even looks clean. So two of the text are shown at
 *      once only when their block and the group's B came clean after a
 *      second without a bad block (SURE_RUN); else when the same two
 *      came for the same place twice running. A new text (the A/B flag)
 *      likewise, one of the two clean. The PI, and TP with PTY, come
 *      eleven times a second: always twice running, one of the two
 *      clean. TA, M/S and the clock: clean only. What it costs and
 *      gains: tests/test_rds_text.c.
 *   9. The name is shown only whole, its four pairs from one moment
 *      (name_pair() below).
 *
 * scope_rx.c hands the words over in the dsp task, which has no VFP: there
 * rds_sample() only stores them in a ring (integers). The task "rds" (the
 * VFP's, portTASK_USES_FLOATING_POINT) takes them from there every 20 ms
 * and does all of the above (a few microseconds a sample), as refcal.c
 * does with its IQ. */
#include "FreeRTOS.h"
#include "task.h"
#include "dsp_math.h"
#include "rds.h"

#define FS_RDS 6000.0f
#define CHIPS 2375.0f
#define PI_F 3.14159265f

struct rds_state rds = { .pi = -1, .pty = -1, .rt_ab = -1 };
volatile int rds_want_clear = 1;     /* the first sample clears all */

/* ------------------------------------------------------------ the demodulator */

static int16_t pend_i;
static int have_i;
static float lvl = 1000.0f;             /* 1. the AGC's mean magnitude */
static float theta, freq;               /* 2. the Costas loop, radians, radians a sample */
static float ph, dph = CHIPS / FS_RDS;  /* 3. the chip clock: phase (edges at whole numbers), its step */
static float r_prev;
static float c_prev;                    /* 4. the last chip */
static uint32_t chip_n;                 /*    chips taken */
static float same[2];                   /*    same-sign rates of the pairs starting at even / odd chips */
static int b_prev;                      /* 5. the last bit sent */

/* ------------------------------------------------------------ the blocks */

#define OFF_A  0x0FC
#define OFF_B  0x198
#define OFF_C  0x168
#define OFF_CP 0x350
#define OFF_D  0x1B4

static uint32_t reg;                    /* the last 26 bits */
static uint32_t nbit;                   /* bits since start */
static int last_t = -1;                 /* not synced: the last named block, */
static uint32_t last_at;                /* and where it ended */
static int expect;                      /* synced: the next block, 0..3 = A..D */
static int in_block;                    /*         its bits so far */
static uint16_t hist;                   /*         the last 16 blocks, bit set: bad */
static unsigned good_run;               /*         blocks since the last bad one (or sync) */
static uint16_t blk[4];                 /* this group's blocks */
static unsigned blk_ok;                 /*          which are good, bits 0..3 */
static unsigned blk_mend;               /*          which of those were mended */
static int blk_cp;                      /*          C was C' */

/* The longest burst mended. The code corrects 5, but 416 of the 1024
 * syndromes then mean a burst: random rubbish would pass as mended 40 % of
 * the time. With 2, 51 of them: 5 %. (A bit wrong on the air is two wrong
 * after the differential decoding, so 1 would mend next to nothing.) */
#define FIX_MAX 2
#define SURE_RUN 46                     /* blocks without a bad one: 1 s */
static uint32_t fix[1024];              /* syndrome -> the burst it means, 0 none */
static int fix_ready;

static unsigned crc10(unsigned data)
{
    uint32_t r = (uint32_t)data << 10;

    for (int bit = 25; bit >= 10; bit--)
        if (r & 1u << bit)
            r ^= 0x5B9u << (bit - 10);
    return r & 0x3FF;
}

/* the offset word the 26 bits carry */
static unsigned syndrome(uint32_t w)
{
    return crc10(w >> 10 & 0xFFFF) ^ (w & 0x3FF);
}

/* every burst of 1..5 bits (first and last set) at every place in the 26
 * bits, by its syndrome; the first one found keeps a syndrome */
static void make_fix(void)
{
    for (int len = 1; len <= FIX_MAX; len++)
        for (unsigned mid = 0; mid < (len > 2 ? 1u << (len - 2) : 1u); mid++) {
            uint32_t pat = len == 1 ? 1 : (1u | mid << 1 | 1u << (len - 1));

            for (int at = 0; at + len <= 26; at++) {
                uint32_t e = pat << at;
                unsigned syn = syndrome(e);

                if (!fix[syn])
                    fix[syn] = e;
            }
        }
    fix_ready = 1;
}

static const unsigned offsets[4] = { OFF_A, OFF_B, OFF_C, OFF_D };

/* the block @w corrected to type @t (C: C or C'), 0 if it cannot be */
static int correct(uint32_t *w, int t, int *cp)
{
    unsigned s = syndrome(*w);

    if (!fix_ready)
        make_fix();
    for (int k = 0; k < (t == 2 ? 2 : 1); k++) {
        unsigned off = k ? OFF_CP : offsets[t];
        uint32_t e = fix[s ^ off];

        if (e) {
            *w ^= e;
            *cp = k;
            return 1;
        }
    }
    return 0;
}

/* 0..3 for A, B, C (or C': *cp set), D; -1 if none */
static int block_type(unsigned s, int *cp)
{
    *cp = 0;
    switch (s) {
    case OFF_A:  return 0;
    case OFF_B:  return 1;
    case OFF_C:  return 2;
    case OFF_CP: *cp = 1; return 2;
    case OFF_D:  return 3;
    default:     return -1;
    }
}

/* ------------------------------------------------------------ the groups */

static char rds_char(unsigned c)
{
    return c >= 0x20 && c < 0x7F ? (char)c : '?';
}

/* the date of modified Julian day @mjd (EN 50067 annex G) */
static void mjd_date(long mjd, int *y, int *m, int *d)
{
    int yp = (int)((mjd - 15078.2f) / 365.25f);
    int mp = (int)((mjd - 14956.1f - (int)(yp * 365.25f)) / 30.6001f);
    int k = mp == 14 || mp == 15;

    *d = (int)(mjd - 14956 - (int)(yp * 365.25f) - (int)(mp * 30.6001f));
    *y = yp + k + 1900;
    *m = mp - 1 - k * 12;
}

/* What came last, clean or mended, to tell what comes twice running (8.) */
static int pi_last, head_last, ab_last; /* the PI; TP and PTY; the text's A/B flag; -1 none */
static int pi_clean, head_clean, ab_clean;      /* ... that one came clean */
static uint16_t rt_last[32];            /* two characters each */
static uint32_t rt_came;                /* a bit for each that came */

/* two characters @two for place @at: to be shown? @sure: at once */
static int believed(uint16_t *last, uint32_t *came, int at, uint16_t two, int sure)
{
    int again = (*came >> at & 1) && last[at] == two;

    last[at] = two;
    *came |= 1u << at;
    return sure || again;
}

/* 9. The name. Many stations scroll it: another name every few seconds, in
 * the same four places, and nothing says which pairs are of one name. So a
 * name is shown only when its four pairs were there at one moment: each
 * came twice, the same, the place (block B) clean in one of them (a blank
 * pair in the wrong place looks right; once is enough after a second
 * without a bad block, 8.), and the latest of their first times is no
 * later than the earliest of their last times. Between two alike a pair is
 * taken to have stood all along; not over a gap in which a whole short name could have come and
 * gone unseen. A pair that came clean and is another than before says that
 * the name changed: all four start again. Until the next name is whole the
 * last whole one stays. */
#define PS_GAP 2612                     /* bits: 2.2 s, two rounds of the slowest name (4 pairs a second) */
#define PS_GAP_FIXED 5938               /* 5 s, while no change was seen: most names stand still */
#define PS_SCROLLS 71250                /* a minute: for so long after a change */
static int ps_scrolls;                  /* a change was seen, */
static uint32_t ps_change;              /* then */
static struct {
    uint16_t two;                       /* the pair */
    uint8_t n;                          /* 0 none, 1 came, 2 to be believed */
    uint8_t placed;                     /* its place came clean */
    uint32_t first, last;               /* when, in rds.bits */
} ps_pair[4];

/* two letters @two for place @seg; @placed: block B was clean; @clean: both
 * were; @sure: and 8. believes them at once */
static void name_pair(int seg, uint16_t two, int placed, int clean, int sure)
{
    uint32_t now = rds.bits, first = ~0u, last = 0;     /* the latest first, the earliest last: how long ago */
    uint32_t gap = ps_scrolls && now - ps_change < PS_SCROLLS ? PS_GAP : PS_GAP_FIXED;
    char name[8];

    if (ps_pair[seg].n && ps_pair[seg].two == two && now - ps_pair[seg].last <= gap) {
        ps_pair[seg].placed |= placed;
        ps_pair[seg].n = ps_pair[seg].placed ? 2 : 1;
    } else {
        if (clean && ps_pair[seg].n && ps_pair[seg].two != two) {
            for (int k = 0; k < 4; k++)
                ps_pair[k].n = 0;
            ps_scrolls = 1;
            ps_change = now;
        }
        ps_pair[seg].two = two;
        ps_pair[seg].n = sure ? 2 : 1;
        ps_pair[seg].placed = (uint8_t)placed;
        ps_pair[seg].first = now;
    }
    ps_pair[seg].last = now;
    for (int k = 0; k < 4; k++) {
        if (ps_pair[k].n < 2)
            return;
        if (now - ps_pair[k].first < first)
            first = now - ps_pair[k].first;
        if (now - ps_pair[k].last > last)
            last = now - ps_pair[k].last;
        name[2 * k] = rds_char(ps_pair[k].two >> 8);
        name[2 * k + 1] = rds_char(ps_pair[k].two & 0xFF);
    }
    if (first < last)
        return;
    taskENTER_CRITICAL();               /* the screen's task never sees half of each */
    for (int k = 0; k < 8; k++)
        rds.ps[k] = name[k];
    rds.ps_have = 15;
    taskEXIT_CRITICAL();
}

static void group(void)
{
    uint16_t b = blk[1], c = blk[2], d = blk[3];
    int type, ver, head, clean_b = !(blk_mend & 2), sure_b = clean_b && good_run >= SURE_RUN;

    if ((blk_ok & 1) || ((blk_ok & 4) && blk_cp)) {
        int pi = blk_ok & 1 ? blk[0] : c;       /* C' repeats the PI */
        int clean = !(blk_mend & (blk_ok & 1 ? 1 : 4));

        if (pi == pi_last && (clean || pi_clean))
            rds.pi = pi;
        pi_last = pi;
        pi_clean = clean;
    }
    if (!(blk_ok & 2))
        return;                         /* no B: the type is not known */
    type = b >> 12;
    ver = b >> 11 & 1;
    rds.groups++;
    rds.group_count[2 * type + ver]++;
    head = b >> 5 & 0x3F;
    if (head == head_last && (clean_b || head_clean)) {
        rds.tp = head >> 5;
        rds.pty = head & 0x1F;
    }
    head_last = head;
    head_clean = clean_b;
    if (type == 0) {                    /* 0A, 0B: the PS name */
        int seg = b & 3;

        if (clean_b) {
            rds.ta = b >> 4 & 1;
            rds.ms = b >> 3 & 1;
        }
        if (blk_ok & 8)
            name_pair(seg, d, clean_b, clean_b && !(blk_mend & 8), sure_b && !(blk_mend & 8));
    } else if (type == 2) {             /* 2A, 2B: the radio text */
        int ab = b >> 4 & 1, addr = b & 0xF;
        int sure = sure_b || (ab == ab_last && (clean_b || ab_clean));

        ab_last = ab;
        ab_clean = clean_b;
        if (ab != rds.rt_ab) {          /* a new text: start again */
            if (!sure)
                return;
            for (int i = 0; i < 64; i++)
                rds.rt[i] = ' ';
            rds.rt[64] = 0;
            rds.rt_ab = ab;
            rt_came = 0;
        }
        /* 2A: C and D, four characters; 2B: D alone, two */
        for (int k = ver ? 3 : 2; k <= 3; k++) {
            int at = ver ? addr : 2 * addr + k - 2;
            uint16_t two = blk[k];

            if (!(blk_ok & 1u << k) || (k == 2 && blk_cp) ||
                !believed(rt_last, &rt_came, at, two, sure_b && !(blk_mend & 1u << k)))
                continue;
            if (two >> 8 == 0x0D) {     /* the end of the text */
                rds.rt[2 * at] = 0;
                break;
            }
            rds.rt[2 * at] = rds_char(two >> 8);
            if ((two & 0xFF) == 0x0D) {
                rds.rt[2 * at + 1] = 0;
                break;
            }
            rds.rt[2 * at + 1] = rds_char(two & 0xFF);
        }
    } else if (type == 4 && !ver && !blk_cp && (blk_ok & 12) == 12 && !(blk_mend & 14)) {      /* 4A: the clock */
        long mjd = (long)(b & 3) << 15 | c >> 1;
        int utc = (((c & 1) << 4 | d >> 12) & 0x1F) * 60 + (d >> 6 & 0x3F);
        int off = (d & 0x1F) * 30 * (d & 0x20 ? -1 : 1);
        int t = utc + off;

        if (utc >= 24 * 60)
            return;
        while (t < 0)
            t += 24 * 60, mjd--;
        while (t >= 24 * 60)
            t -= 24 * 60, mjd++;
        mjd_date(mjd, &rds.ct_year, &rds.ct_mon, &rds.ct_day);
        rds.ct_hour = t / 60;
        rds.ct_min = t % 60;
        rds.ct_valid = 1;
    }
}

static void bit_in(int bit)
{
    int t, cp;

    rds.bits++;
    reg = (reg << 1 | (unsigned)bit) & 0x3FFFFFF;
    nbit++;
    if (!rds.synced) {
        if (nbit < 26)
            return;
        t = block_type(syndrome(reg), &cp);
        if (t < 0)
            return;
        if (last_t >= 0 && (nbit - last_at) % 26 == 0 && nbit - last_at <= 26 * 8 &&
            (last_t + (nbit - last_at) / 26) % 4 == (unsigned)t) {
            rds.synced = 1;
            rds.syncs++;
            hist = 0;
            good_run = 0;
            in_block = 0;
            expect = (t + 1) % 4;
            blk_ok = blk_mend = 0;
            if (t == 3) {
                ;                       /* a group starts with the next block */
            } else {
                blk[t] = reg >> 10 & 0xFFFF;    /* this group's, from here */
                blk_ok = 1u << t;
                blk_cp = cp;
            }
        }
        last_t = t;
        last_at = nbit;
        return;
    }
    if (++in_block < 26)
        return;
    in_block = 0;
    t = block_type(syndrome(reg), &cp);
    hist <<= 1;
    good_run++;
    if (t == expect) {
        blk[t] = reg >> 10 & 0xFFFF;
        blk_ok |= 1u << t;
        if (t == 2)
            blk_cp = cp;
        rds.blocks_ok++;
    } else {
        uint32_t w = reg;

        if (correct(&w, expect, &cp)) {         /* a short burst: mended */
            blk[expect] = w >> 10 & 0xFFFF;
            blk_ok |= 1u << expect;
            blk_mend |= 1u << expect;
            if (expect == 2)
                blk_cp = cp;
            rds.blocks_fixed++;
        } else {
            hist |= 1;
            good_run = 0;
            rds.blocks_bad++;
        }
    }
    if (expect == 3) {                  /* the group is complete */
        group();
        blk_ok = blk_mend = 0;
        blk_cp = 0;
    }
    expect = (expect + 1) % 4;
    {
        int bad = 0;

        for (uint16_t h = hist; h; h &= h - 1)
            bad++;
        if (bad >= 8) {                 /* lost: search again */
            rds.synced = 0;
            last_t = -1;
        }
    }
}

/* ------------------------------------------------------------ chips and bits */

static void chip_in(float c)
{
    int par = (int)((chip_n - 1) & 1);  /* the parity of c_prev's chip */

    if (chip_n > 0) {
        int s = (c > 0.0f) == (c_prev > 0.0f);

        same[par] += 0.02f * ((float)s - same[par]);
        int al = same[0] <= same[1] ? 0 : 1;
        static int al_last;

        if (al != al_last) {
            al_last = al;
            rds.align_flips++;
        }
        rds.same0 = same[0];
        rds.same1 = same[1];
        if (par == al) {                /* c_prev starts a bit */
            int b = c_prev - c > 0.0f;

            bit_in(b ^ b_prev);
            b_prev = b;
        }
    }
    c_prev = c;
    chip_n++;
}

static void sample(float i, float q)
{
    float m, co, si, r, x, e;
    float p0, p1;

    rds.samples++;
    m = sqrt_(i * i + q * q);           /* 1. the AGC */
    lvl += 0.001f * (m - lvl);
    if (lvl < 1.0f)
        lvl = 1.0f;
    i /= lvl;
    q /= lvl;
    rds.level = lvl;

    co = cos_(theta);                   /* 2. the Costas loop */
    si = sin_(theta);
    r = i * co + q * si;
    x = q * co - i * si;
    e = r * x;
    if (e > 1.0f)
        e = 1.0f;
    else if (e < -1.0f)
        e = -1.0f;
    freq += 0.00002f * e;            /* narrow: the offset is a hertz or so */
    if (freq > 0.05f)
        freq = 0.05f;
    else if (freq < -0.05f)
        freq = -0.05f;
    theta += freq + 0.006f * e;
    while (theta > PI_F)
        theta -= 2.0f * PI_F;
    while (theta < -PI_F)
        theta += 2.0f * PI_F;
    rds.freq_hz = freq * FS_RDS / (2.0f * PI_F);
    rds.pi_pow += 0.001f * (r * r - rds.pi_pow);
    rds.pq_pow += 0.001f * (x * x - rds.pq_pow);
    rds.chip_hz = dph * FS_RDS;

    p0 = ph;                            /* 3. the chip clock over this sample */
    p1 = ph + dph;
    if ((r_prev > 0.0f) != (r > 0.0f) && r_prev != r) {        /* a zero crossing: a chip edge */
        float u = r_prev / (r_prev - r);
        float px = p0 + u * dph;
        float err = px - (float)(int)(px + 0.5f);              /* off the nearest edge */

        p1 -= 0.02f * err;
        dph -= 0.00005f * err * (CHIPS / FS_RDS);
    }
    if (p0 < 0.5f && p1 >= 0.5f) {      /* a chip's middle: take it */
        float u = (0.5f - p0) / (p1 - p0);

        chip_in(r_prev + u * (r - r_prev));
    }
    if (p1 >= 1.0f) {
        p1 -= 1.0f;
        if (p1 >= 0.5f)                 /* (the step back past a middle) */
            p1 = 0.49f;
    }
    if (p1 < 0.0f)
        p1 += 1.0f;
    ph = p1;
    r_prev = r;
}

/* ------------------------------------------------------------ the interface */

void rds_clear(void)
{
    rds_want_clear = 1;
}

static void do_clear(void)
{
    rds_want_clear = 0;
    rds.pi = -1;
    rds.pty = -1;
    rds.tp = rds.ta = rds.ms = 0;
    for (int i = 0; i < 8; i++)
        rds.ps[i] = ' ';
    rds.ps[8] = 0;
    rds.ps_have = 0;
    rds.rt[0] = 0;
    rds.rt_ab = -1;
    pi_last = head_last = ab_last = -1;
    rt_came = 0;
    for (int k = 0; k < 4; k++)
        ps_pair[k].n = 0;
    ps_scrolls = 0;
    rds.ct_valid = 0;
    rds.synced = 0;
    last_t = -1;
    theta = freq = 0.0f;
    dph = CHIPS / FS_RDS;
}

#define RING 1024                       /* samples: 170 ms */
static int16_t ring_i[RING], ring_q[RING];
static volatile uint32_t n_in;          /* samples stored */
static uint32_t n_out;                  /* samples decoded */

/* the dsp task: integers only */
void rds_sample(int tag, int16_t s)
{
    if (tag == RDS_TAG_I) {
        pend_i = s;
        have_i = 1;
    } else if (have_i) {
        uint32_t n = n_in;

        ring_i[n % RING] = pend_i;
        ring_q[n % RING] = s;
        n_in = n + 1;
        have_i = 0;
    }
}

static void rds_task(void *arg)
{
    (void)arg;
    portTASK_USES_FLOATING_POINT();
    for (;;) {
        uint32_t n = n_in;

        vTaskDelay(pdMS_TO_TICKS(20));
        if (rds_want_clear)
            do_clear();
        if (n - n_out > RING)           /* fell behind: from what is left */
            n_out = n - RING;
        while (n_out != n) {
            sample((float)ring_i[n_out % RING], (float)ring_q[n_out % RING]);
            n_out++;
        }
    }
}

void rds_start(void)
{
    xTaskCreate(rds_task, "rds", 1024, 0, 1, 0);
}
