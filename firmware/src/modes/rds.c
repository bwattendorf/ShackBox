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
 *   9. The name is shown only whole, its four pairs known to belong
 *      together (name_pair() below); and the name groups' blocks that
 *      cannot be mended are compared with what was sent before
 *      (known_word()).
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
 * the same four places, and nothing says which pairs are of one name. So
 * for each place the pairs that came lately are kept (PS_KEPT), and for
 * any two of different places whether they were ever there together: one
 * came, then the other, then the first again, the same, with no sign of a
 * change between. They need not all be seen so in one showing of the name:
 * on a noisy station each pair comes once or twice while a name stands,
 * and the names come round again. A name is shown when its four pairs were
 * each seen with each other one, and two of them have just come, after
 * anything that is not in it.
 *   A pair counts when it came twice, the same (once is enough after a
 * second without a bad block, 8.), its place clean in one of them: a blank
 * pair in the wrong place looks right. Another pair in a place, clean, is a
 * sign of a change. The first and the second time must be closer together
 * than a whole short name lasts, which could have come and gone unseen. A
 * pair that was only told (known_word() below) may be a new one a few bits
 * from an old: it is no proof the first again, nor between, but when it has
 * come twice.
 *   And a few bits wrong make one pair into another that looks right, the
 * same one each time ("ST" into "3d", two bits): a pair so close to one that
 * came far more often is taken for that, wrong; and so is any that came
 * seldom beside the others of its place.
 *   Until the next name is known the last one stays. */
#define PS_GAP 1780                     /* bits: 1.5 s; the slowest round of four takes 1.05 */
#define PS_JUST 2612                    /* 2.2 s: "just come" */
#define PS_KEPT 12                      /* pairs of one place */
#define PS_MANY 64                      /* times */
static struct ps_pair {
    uint32_t last;                      /* when it came last, in rds.bits */
    uint16_t two;                       /* the pair */
    uint16_t with[4];                   /* the pairs of each other place it was seen with, a bit each */
    uint8_t n;                          /* times it came; halved, all of the place, when one has PS_MANY */
    uint8_t stands : 1;                 /* no change seen since it came last */
    uint8_t placed : 1;                 /* since then, or then, its place came clean */
    uint8_t clean : 1;                  /* it came clean last */
    uint8_t firm : 1;                   /* since it stands it came otherwise than told, or twice */
    uint8_t sure : 1;                   /* it was believed at once */
} ps_pair[4][PS_KEPT];

/* The name groups' blocks say the same again and again: block B is one of
 * four words (TP, PTY and the switches seldom change), block D a pair that
 * came before. So a block too bad to mend is still told if it is a few bits
 * off one of those, and not nearly as close to another. 1 random block in
 * 10,000 is three bits or fewer wrong on the air from a given word. Three
 * for B, where the four are all there is and 5 or more apart; two for D,
 * which may be a pair not seen before, a few bits from one that was. */
#define KNOWN_B 3
#define KNOWN_D 2
static uint32_t blk_raw[4];             /* this group's blocks as they came, 0 none */
static uint16_t ps_b[4];                /* the name groups' block B, by place, */
static unsigned ps_b_have;              /* which came */

static uint32_t block_of(uint16_t data, int t)
{
    return (uint32_t)data << 10 | (crc10(data) ^ offsets[t]);
}

/* the bits wrong on the air for the decoded bits @e to be wrong: each makes
 * two (the differential decoding), the one before the block perhaps one */
static int bits_wrong(uint32_t e)
{
    int off = 0, n = 0;

    for (int k = 25; k >= 0; k--) {
        off ^= e >> k & 1;
        n += off;
    }
    return n < 26 - n ? n : 26 - n;
}

/* which of the @n words @w the block @raw is, with @bits wrong at most, -1
 * none; @apart: how much further the next must be */
static int known_word(uint32_t raw, const uint32_t *w, int n, int bits, int apart)
{
    int best = 99, next = 99, which = -1;

    for (int k = 0; raw && k < n; k++) {
        int e = w[k] ? bits_wrong(raw ^ w[k]) : 99;

        if (e < best) {
            next = best;
            best = e;
            which = k;
        } else if (e < next)
            next = e;
    }
    return best <= bits && next >= best + apart ? which : -1;
}

/* is block B one of the name groups'? Then it is as good as clean */
static int name_place(void)
{
    uint32_t w[4];
    int k;

    if (blk_ok & 2) {
        k = blk[1] & 3;
        if (blk[1] >> 12)
            return 0;
        if (!(blk_mend & 2)) {
            ps_b[k] = blk[1];
            ps_b_have |= 1u << k;
        }
        return (ps_b_have >> k & 1) && ps_b[k] == blk[1];
    }
    for (k = 0; k < 4; k++)
        w[k] = ps_b_have >> k & 1 ? block_of(ps_b[k], 1) : 0;
    k = known_word(blk_raw[1], w, 4, KNOWN_B, 2);
    if (k < 0)
        return 0;
    blk[1] = ps_b[k];
    return 1;
}

/* the place of a pair not kept yet: a free one, else the oldest that came
 * only once, else the oldest */
static int ps_new(int seg, uint32_t now)
{
    int k = -1;

    for (int pass = 0; pass < 3 && k < 0; pass++) {
        uint32_t age = pass == 1 ? PS_GAP : 0;

        for (int i = 0; i < PS_KEPT; i++) {
            struct ps_pair *p = &ps_pair[seg][i];

            if (!p->n)
                return i;
            if (pass && (pass == 2 || p->n == 1) && now - p->last >= age) {
                age = now - p->last;
                k = i;
            }
        }
    }
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < PS_KEPT; i++)
            ps_pair[j][i].with[seg] &= (uint16_t)~(1u << k);
    return k;
}

/* does pair @p of place @seg count? */
static int ps_counts(int seg, const struct ps_pair *p)
{
    for (int i = 0; i < PS_KEPT && !p->sure; i++) {
        const struct ps_pair *q = &ps_pair[seg][i];

        if (q->n > 16 * p->n ||
            (q->n > 4 * p->n && bits_wrong(block_of(p->two, 3) ^ block_of(q->two, 3)) <= 4))
            return 0;
    }
    return p->n > 1;
}

/* how many pairs of the name @at (one of each place) have just come, after
 * any that is not in it; 0 if they are not known to belong together */
static int ps_score(const int *at, uint32_t now)
{
    uint32_t other = ~0u;
    int n = 0;

    for (int j = 1; j < 4; j++)
        for (int k = 0; k < j; k++)
            if (!(ps_pair[j][at[j]].with[k] >> at[k] & 1))
                return 0;
    for (int j = 0; j < 4; j++) {
        if (!ps_counts(j, &ps_pair[j][at[j]]))
            return 0;
        for (int i = 0; i < PS_KEPT; i++) {
            const struct ps_pair *p = &ps_pair[j][i];

            if (i != at[j] && (p->n > 1 || (p->n && p->clean)) && now - p->last < other)
                other = now - p->last;
        }
    }
    for (int j = 0; j < 4; j++) {
        uint32_t ago = now - ps_pair[j][at[j]].last;

        n += ago < other && ago <= PS_JUST;
    }
    return n;
}

/* two letters @two for place @seg; @placed: block B was clean; @clean: both
 * were; @sure: and 8. believes them at once; @told: known_word() had them */
static void name_pair(int seg, uint16_t two, int placed, int clean, int sure, int told)
{
    uint32_t now = rds.bits;
    struct ps_pair *p;
    int me = -1, change = 0, most = 0, alike = 0, name[4] = { 0, 0, 0, 0 };

    for (int i = 0; i < PS_KEPT; i++) {
        p = &ps_pair[seg][i];
        if (p->n && p->two == two)
            me = i;
        else if (p->n && p->stands && clean)
            change = 1;
    }
    if (change)
        for (int k = 0; k < 4 * PS_KEPT; k++)
            ps_pair[k / PS_KEPT][k % PS_KEPT].stands = 0;
    if (me < 0) {
        me = ps_new(seg, now);
        ps_pair[seg][me] = (struct ps_pair){ .two = two };
    }
    p = &ps_pair[seg][me];
    if (!p->stands || now - p->last > PS_GAP)
        p->placed = p->firm = 0;
    else {                              /* it stood since: with all that came meanwhile */
        p->firm = 1;
        for (int k = 0; k < 4 * PS_KEPT; k++) {
            struct ps_pair *q = &ps_pair[k / PS_KEPT][k % PS_KEPT];

            if (!told && (p->placed || placed) && k / PS_KEPT != seg && q->n && q->stands && q->placed && q->firm &&
                now - q->last < now - p->last) {
                p->with[k / PS_KEPT] |= (uint16_t)(1u << k % PS_KEPT);
                q->with[seg] |= (uint16_t)(1u << me);
            }
        }
    }
    p->firm |= !told;
    p->placed |= placed != 0;
    p->stands = 1;
    p->clean = clean != 0;
    p->sure |= sure != 0;
    p->n += p->n || !sure ? 1 : 2;
    if (p->n >= PS_MANY)
        for (int i = 0; i < PS_KEPT; i++)
            ps_pair[seg][i].n = (uint8_t)((ps_pair[seg][i].n + 1) / 2);
    p->last = now;

    /* the name it is of: the one with most pairs just come, if one alone has */
    for (int k = 0; k < PS_KEPT * PS_KEPT * PS_KEPT; k++) {
        int at[4], n;

        at[seg] = me;
        at[(seg + 1) % 4] = k % PS_KEPT;
        at[(seg + 2) % 4] = k / PS_KEPT % PS_KEPT;
        at[(seg + 3) % 4] = k / PS_KEPT / PS_KEPT;
        n = ps_score(at, now);
        alike = n > most ? 0 : alike + (n == most);
        if (n > most) {
            most = n;
            for (int j = 0; j < 4; j++)
                name[j] = at[j];
        }
    }
    if (most < 2 || alike)
        return;
    taskENTER_CRITICAL();               /* the screen's task never sees half of each */
    for (int j = 0; j < 4; j++) {
        rds.ps[2 * j] = rds_char(ps_pair[j][name[j]].two >> 8);
        rds.ps[2 * j + 1] = rds_char(ps_pair[j][name[j]].two & 0xFF);
    }
    rds.ps_have = 15;
    taskEXIT_CRITICAL();
}

/* a name group, its block B in blk[1]; @known: B is one of the four words */
static void name_group(int known, int clean_b, int sure_b)
{
    int seg = blk[1] & 3, how = !(blk_ok & 8) ? RDS_TOLD : blk_mend & 8 ? RDS_MENDED : RDS_CLEAN;

    if (how == RDS_TOLD) {              /* D cannot be mended: a pair that came before? */
        uint32_t w[PS_KEPT];
        int k;

        for (k = 0; k < PS_KEPT; k++)
            w[k] = ps_pair[seg][k].n > 1 ? block_of(ps_pair[seg][k].two, 3) : 0;
        k = known_word(blk_raw[3], w, PS_KEPT, KNOWN_D, 3);
        if (k < 0)
            return;
        blk[3] = ps_pair[seg][k].two;
    }
    rds.pairs[rds.pair_count++ % RDS_PAIRS] = (struct rds_pair){
        rds.bits, blk[3], (uint8_t)seg,
        (uint8_t)(clean_b ? RDS_CLEAN : !(blk_ok & 2) ? RDS_TOLD : known ? RDS_KNOWN : RDS_MENDED), (uint8_t)how };
    name_pair(seg, blk[3], known || clean_b, (known || clean_b) && how == RDS_CLEAN, sure_b && how == RDS_CLEAN,
              how == RDS_TOLD);
}

static void group(void)
{
    uint16_t b = blk[1], c = blk[2], d = blk[3];
    int type, ver, head, known = name_place(), clean_b = !(blk_mend & 2), sure_b = clean_b && good_run >= SURE_RUN;

    if ((blk_ok & 1) || ((blk_ok & 4) && blk_cp)) {
        int pi = blk_ok & 1 ? blk[0] : c;       /* C' repeats the PI */
        int clean = !(blk_mend & (blk_ok & 1 ? 1 : 4));

        if (pi == pi_last && (clean || pi_clean))
            rds.pi = pi;
        pi_last = pi;
        pi_clean = clean;
    }
    if (!(blk_ok & 2)) {                /* no B: the type is not known, */
        if (known)                      /* but for a name group */
            name_group(1, 0, 0);
        return;
    }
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
        if (clean_b) {
            rds.ta = b >> 4 & 1;
            rds.ms = b >> 3 & 1;
        }
        name_group(known, clean_b, sure_b);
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
            for (int k = 0; k < 4; k++)
                blk_raw[k] = 0;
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
    blk_raw[expect] = reg;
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
        for (int k = 0; k < 4; k++)
            blk_raw[k] = 0;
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
        for (int i = 0; i < PS_KEPT; i++)
            ps_pair[k][i].n = 0;
    ps_b_have = 0;
    rds.pair_count = 0;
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
