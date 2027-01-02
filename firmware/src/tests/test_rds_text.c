/* rds_text: what RDS shows of a noisy station (src/modes/rds.c, #279).
 *
 * The block code (26, 16) lets rds.c mend a burst of one or two wrong bits:
 * 51 of the 1024 check words then mean "mended", so a block that is rubbish
 * passes as mended about one time in twenty, and as clean one time in 1024.
 * Taken as true, those put wrong letters in the radio text. Checked here
 * with a made-up station: its groups (0A the name, 2A or 2B the text, 4A the
 * clock) are coded as IEC 62106 has it and sent, from a fixed seed a run,
 *   - bit by bit (differentially, as on the air) into rds.c's block sync,
 *     through a channel that errs: bits at random, and short fades. Its two
 *     rates are set so that the blocks come out as the radio of the report
 *     had them: 63 % good, 20 % mended, 17 % bad (964, 314, 257);
 *   - as the 6 kHz baseband the SHARC sends, with Gaussian noise, through
 *     the whole of rds.c.
 * Counted after every group: the letters shown that were not sent. Before
 * the fix, at the report's rates: wrong letters in all of 100 runs, 30 % of
 * the time, the PI wrong in all, the whole text after 11 s. The figures now
 * are printed.
 * Then the name (PS) of a station that scrolls it: nothing in RDS says which
 * of its four pairs of letters belong together, and pairs of different names
 * were shown as one ("Ba 1e - ", on a radio, 43 % of the blocks good). The
 * same station again, as its counters had it: 42 % good, 33 % mended, 26 %
 * bad, one group in three a name group, and block sync lost 61 times in 100
 * seconds, so long fades too, some of which cost a bit or add one. */
#include "rtos.h"
#include <math.h>
#include <stdio.h>
#include "lib.h"
#include "../modes/dsp_math.c"
#include "../modes/rds.c"

/* ------------------------------------------------------------ the station */

static const char ps_sent[] = "TEST  FM";
static const char rt_one[] = "Now playing: The Quick Brown Foxes - Over the Lazy Dog (live)   ";
static const char rt_two[] = "Next: a second text, all its letters other ones than before, yes";
static const char rt_short[] = "A short text, ended\r            ";    /* 2B: 32 characters */
static const char *rt_sent = rt_one;
static int ver_b;                       /* 2B groups, not 2A */
#define PI_SENT 0x5A3C
#define PTY_SENT 10

static unsigned long long seed;

static double uni(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return ((seed >> 11) + 0.5) / 9007199254740992.0;
}

/* the check word, by the polynomial's division written out bit by bit:
 * the test's own, not rds.c's */
static uint32_t coded(unsigned data, unsigned offset)
{
    unsigned s = 0;

    for (int k = 15; k >= 0; k--) {
        unsigned top = (s >> 9 & 1) ^ (data >> k & 1);

        s = s << 1 & 0x3FF;
        if (top)
            s ^= 0x1B9;                 /* x^8 + x^7 + x^5 + x^4 + x^3 + 1 */
    }
    return (uint32_t)data << 10 | (s ^ offset);
}

/* ------------------------------------------------------------ the channel */

static double p_random, p_fade;         /* a bit wrong at random; a fade starts at a bit */
static int fade_len, fade_left;
static int noise_only;                  /* no station: every bit a coin's toss */
static double bb_noise;                 /* not 0: as the baseband, noise of this much of the signal */
static int tx_last, rx_last;            /* the differential coder, the decoder */

static double gauss(void)
{
    double a = uni(), b = uni();

    return sqrt(-2.0 * log(a)) * cos(2.0 * M_PI * b);
}

/* a bit of the baseband: a biphase symbol, one turn of a sine, its carrier
 * 0.7 Hz off, in noise; 6000 samples a second */
static void send_baseband(int ch)
{
    static double t;                    /* of the next sample, in bits */
    static double ph = 1.0;

    for (; t < 1.0; t += 1187.5 / 6000.0) {
        double v = (ch ? 5000.0 : -5000.0) * sin(2.0 * M_PI * t);

        ph += 2.0 * M_PI * 0.7 / 6000.0;
        sample((float)(v * cos(ph) + 5000.0 * bb_noise * gauss()), (float)(v * sin(ph) + 5000.0 * bb_noise * gauss()));
    }
    t -= 1.0;
}

static double p_long, p_slip;           /* a long fade starts at a bit; it costs a bit, or adds one */
static int long_len, long_left;

static void send_bit(int bit)
{
    int ch = tx_last ^= bit, wrong;

    if (bb_noise > 0.0) {
        send_baseband(ch);
        return;
    }

    if (long_left > 0 && --long_left == 0 && uni() < p_slip) {
        if (uni() < 0.5)
            return;
        bit_in(uni() < 0.5);
    } else if (p_long > 0.0 && long_left == 0 && uni() < p_long)
        long_left = 1 + (int)(uni() * 2.0 * long_len);
    if (fade_left == 0 && uni() < p_fade)
        fade_left = 1 + (int)(uni() * 2.0 * fade_len);
    if (noise_only || fade_left > 0 || long_left > 0)
        wrong = uni() < 0.5;
    else
        wrong = uni() < p_random;
    if (fade_left > 0)
        fade_left--;
    ch ^= wrong;
    bit_in(ch ^ rx_last);
    rx_last = ch;
}

static void send_group(unsigned b, unsigned c, unsigned d)
{
    uint32_t w[4] = { coded(PI_SENT, 0x0FC), coded(b, 0x198), coded(c, b >> 11 & 1 ? 0x350 : 0x168), coded(d, 0x1B4) };

    for (int k = 0; k < 4; k++)
        for (int j = 25; j >= 0; j--)
            send_bit((int)(w[k] >> j & 1));
}

static int g_ab;                        /* the text's A/B flag */

/* a name that scrolls: six of them in turn, each for @scroll groups (0: the
 * one name ps_sent). Blank pairs and a letter pair are common to several. */
static const char scroll_ps[6][9] = { "Radio   ", "  Test  ", "Playing ", "a Song  ", "by some ", "  Band  " };
static const char two_ps[2][9] = { "Station ", "The Long" };
static const char (*names_sent)[9] = scroll_ps;
static int names_n = 6;
static int scroll;
static int name_every = 2;              /* every so many'th group is a name group */
static int other_groups;                /* one in 20 is of another type (12A), anything in it */

static const char *name_at(int n)
{
    return scroll ? names_sent[n / scroll % names_n] : ps_sent;
}

/* group number @n of the station's round: name and text in turn (or a name
 * every third group, 3.8 a second: 4 is the least the standard has), the clock
 * once a minute (11.4 groups a second) */
static void station(int n)
{
    int name = n % name_every == 0, k = name ? n / name_every : n - n / name_every - 1;
    const unsigned char *t = (const unsigned char *)rt_sent, *p = (const unsigned char *)name_at(n);

    if (other_groups && uni() < 0.05)
        send_group(12u << 12 | PTY_SENT << 5 | (unsigned)(uni() * 32), (unsigned)(uni() * 65536),
                   (unsigned)(uni() * 65536));
    else if (n % 685 == 400)
        send_group(4u << 12 | PTY_SENT << 5 | 1, (61000u & 0x7FFF) << 1, 12u << 12 | 34 << 6);
    else if (!name && ver_b)
        send_group(2u << 12 | 1 << 11 | PTY_SENT << 5 | (unsigned)g_ab << 4 | (unsigned)(k & 15), PI_SENT,
                   (unsigned)t[2 * (k & 15)] << 8 | t[2 * (k & 15) + 1]);
    else if (!name)
        send_group(2u << 12 | PTY_SENT << 5 | (unsigned)g_ab << 4 | (unsigned)(k & 15),
                   (unsigned)t[4 * (k & 15)] << 8 | t[4 * (k & 15) + 1],
                   (unsigned)t[4 * (k & 15) + 2] << 8 | t[4 * (k & 15) + 3]);
    else
        send_group(0u << 12 | PTY_SENT << 5 | 1 << 3 | (unsigned)(k & 3), 0xE0E0,
                   (unsigned)p[2 * (k & 3)] << 8 | p[2 * (k & 3) + 1]);
}

/* ------------------------------------------------------------ what is shown */

struct seen {
    double good, mended, bad;           /* the blocks */
    double wrong_shown;                 /* groups with a wrong letter of the text on the screen */
    double wrong_most;                  /* the most wrong letters at once */
    double wrong_runs;                  /* runs that showed a wrong letter at all */
    double ps_runs, pi_runs, ct_runs, lost; /* the same for the name, the PI, the clock; the text wiped */
    double full, full_n;                /* seconds to the whole text, right */
    double ps_full;
};

#define GROUP_S (104.0 / 1187.5)

static int wrong_letters(const char *shown, const char *sent, int n)
{
    int k, w = 0;

    for (k = 0; k < n && shown[k]; k++)
        w += shown[k] != ' ' && shown[k] != sent[k];
    return w;
}

static void run(struct seen *s, unsigned long long sd, double seconds)
{
    int wiped = 0, ab_was = -1, full = 0, ps_full = 0, ps_bad = 0, pi_bad = 0, ct_bad = 0, most = 0, shown = 0, n = (int)(seconds / GROUP_S);

    seed = sd * 0x9E3779B97F4A7C15ull + 88172645463325252ull;
    memset(&rds, 0, sizeof rds);
    do_clear();
    hist = 0;
    fade_left = 0;
    g_ab = 0;
    for (int k = 0; k < n; k++) {
        int w;

        station(k);
        w = wrong_letters(rds.rt, rt_sent, 64);
        if (w > most)
            most = w;
        shown += w > 0;
        ps_bad |= wrong_letters(rds.ps, ps_sent, 8) > 0;
        pi_bad |= rds.pi >= 0 && rds.pi != PI_SENT;
        ct_bad |= rds.ct_valid && (rds.ct_hour != 12 || rds.ct_min != 34);
        if (!full && !memcmp(rds.rt, rt_sent, 64))
            full = k + 1;
        wiped += ab_was == g_ab && rds.rt_ab != g_ab;
        ab_was = rds.rt_ab;
        if (!ps_full && !memcmp(rds.ps, ps_sent, 8))
            ps_full = k + 1;
    }
    s->good += rds.blocks_ok;
    s->mended += rds.blocks_fixed;
    s->bad += rds.blocks_bad;
    s->wrong_shown += shown;
    s->wrong_most = most > s->wrong_most ? most : s->wrong_most;
    s->wrong_runs += most > 0;
    s->ps_runs += ps_bad;
    s->pi_runs += pi_bad;
    s->ct_runs += ct_bad;
    s->lost += wiped;
    if (full)
        s->full += full * GROUP_S, s->full_n += 1;
    s->ps_full += (ps_full ? ps_full : n) * GROUP_S;
}

static void many(const char *name, int runs, double seconds, struct seen *s)
{
    double all;

    memset(s, 0, sizeof *s);
    for (int k = 1; k <= runs; k++)
        run(s, (unsigned long long)k, seconds);
    all = s->good + s->mended + s->bad + 1e-9;
    printf("%s, %d runs of %.0f s: blocks %.1f %% good, %.1f mended, %.1f bad; runs with wrong text %.0f (most %.0f "
           "letters), %.2f %% of the time, text wiped %.0f, wrong name %.0f, PI %.0f, clock %.0f; "
           "full text after %.1f s (%.0f runs), name %.1f s\n",
           name, runs, seconds, 100 * s->good / all, 100 * s->mended / all, 100 * s->bad / all, s->wrong_runs,
           s->wrong_most, 100 * s->wrong_shown / (runs * seconds / GROUP_S), s->lost, s->ps_runs, s->pi_runs, s->ct_runs,
           s->full_n > 0 ? s->full / s->full_n : 0, s->full_n, s->ps_full / runs);
}

/* The name, group after group: what is on the screen must be one of the
 * names sent, never pairs of letters of different ones */
struct names {
    double good, mended, bad;
    double mixed, mixed_runs, groups;   /* groups with a mixture shown; runs with any */
    double first;                       /* seconds to the first name, mean; runs without one: */
    double none, late;                  /* ... without one in the first 80 s */
    double syncs;                       /* in 100 s */
    double right;                       /* groups with a name that is right shown */
    double sent, shown;                 /* names sent; shown before the next but one came */
};

static void names(const char *what, int runs, double seconds, struct names *s)
{
    int n = (int)(seconds / GROUP_S), got = 0;
    double all;

    memset(s, 0, sizeof *s);
    for (int r = 1; r <= runs; r++) {
        int first = 0, mixed = 0, seen = -1;

        seed = (unsigned long long)r * 0x9E3779B97F4A7C15ull + 88172645463325252ull;
        memset(&rds, 0, sizeof rds);
        do_clear();
        hist = 0;
        fade_left = long_left = 0;
        for (int k = 0; k < n; k++) {
            int ok = 0, now = scroll ? k / scroll : 0;

            station(k);
            for (int f = 0; f < names_n; f++)
                ok |= !memcmp(rds.ps, scroll ? names_sent[f] : ps_sent, 8);
            s->right += rds.ps_have && ok;
            if (!rds.ps_have)
                ok = 1;                 /* nothing shown */
            else if (ok && !first)
                first = k + 1;
            mixed += !ok;
            /* this name, or the one before: shown in time? */
            for (int f = now - 1 > seen ? now - 1 : seen + 1; scroll && f >= 0 && f <= now; f++)
                if (!memcmp(rds.ps, names_sent[f % names_n], 8)) {
                    seen = f;
                    s->shown += 1;
                }
        }
        s->sent += scroll ? (n - 1) / scroll + 1 : 1;
        s->mixed += mixed;
        s->mixed_runs += mixed > 0;
        s->groups += n;
        if (first)
            s->first += first * GROUP_S, got++;
        s->late += !first || first * GROUP_S > 80.0;
        s->syncs += rds.syncs * 100.0 / seconds / runs;
        s->good += rds.blocks_ok;
        s->mended += rds.blocks_fixed;
        s->bad += rds.blocks_bad;
    }
    s->none = runs - got;
    s->first = got ? s->first / got : 0.0;
    all = s->good + s->mended + s->bad + 1e-9;
    printf("name, %s, %d runs of %.0f s: blocks %.0f %% good, %.0f mended, %.0f bad; a mixture shown in %.0f runs, "
           "%.2f %% of the time; the first after %.1f s (%.0f runs without, %.0f in 80 s)", what, runs, seconds, 100 * s->good / all,
           100 * s->mended / all, 100 * s->bad / all, s->mixed_runs, 100 * s->mixed / s->groups, s->first, s->none, s->late);
    if (scroll)
        printf("; %.0f %% of the names shown", 100 * s->shown / s->sent);
    printf("\n");
}

/* is the text shown @t's first @n letters, and no more? */
static int is_text(const char *t, int n)
{
    return !memcmp(rds.rt, t, (unsigned)n) && (n == 64 || rds.rt[n] == 0);
}

/* a text, then another (the A/B flag turned), groups decoded from @sd:
 * letters of the first must never show among the second's. The seconds to
 * the whole second text, 0 if it never came */
static double text_change(unsigned long long sd, int *mixed)
{
    int k, at = 0;

    seed = sd * 0x9E3779B97F4A7C15ull + 88172645463325252ull;
    do_clear();
    hist = 0;
    fade_left = 0;
    rt_sent = rt_one;
    for (k = 0; k < 700; k++)
        station(k);
    CHECK(is_text(rt_one, 64));
    rt_sent = rt_two;
    g_ab = 1;
    for (k = 0; k < 900; k++) {
        station(k);
        if (rds.rt_ab == 1) {
            *mixed += wrong_letters(rds.rt, rt_two, 64) > 0;
            if (!at && is_text(rt_two, 64))
                at = k + 1;
        }
    }
    rt_sent = rt_one;
    g_ab = 0;
    return at * GROUP_S;
}

int main(void)
{
    struct seen s;
    double all, sum = 0.0;
    int mixed = 0, k;

    /* no error: all there and right, the text in one round and a second */
    many("clean", 1, 135, &s);
    CHECK_EQ(s.mended + s.bad, 0);
    CHECK_EQ(s.full_n, 1);
    CHECK(s.full <= 32 * GROUP_S + 1.2);
    CHECK_EQ(s.wrong_runs + s.ps_runs + s.pi_runs + s.ct_runs + s.lost, 0);
    CHECK_EQ(rds.pi, PI_SENT);
    CHECK_EQ(rds.pty, PTY_SENT);
    CHECK_EQ(rds.ms, 1);
    CHECK_EQ(rds.ct_valid, 1);
    CHECK_STR(rds.ps, ps_sent);

    /* the report's noisy station */
    p_random = 0.010;
    p_fade = 0.0055;
    fade_len = 10;
    many("noisy", 100, 135, &s);
    all = s.good + s.mended + s.bad;
    CHECK(fabs(s.good / all - 0.63) < 0.03);
    CHECK(fabs(s.mended / all - 0.20) < 0.03);
    CHECK(fabs(s.bad / all - 0.17) < 0.03);
    CHECK_EQ(s.wrong_runs, 0);          /* no wrong letter in the text, */
    CHECK_EQ(s.ps_runs, 0);             /* nor in the name, */
    CHECK_EQ(s.pi_runs, 0);
    CHECK_EQ(s.ct_runs, 0);
    CHECK_EQ(s.lost, 0);                /* nor the text wiped for nothing */
    CHECK_EQ(s.full_n, 100);            /* and the whole text still comes: */
    CHECK(s.full / s.full_n < 20.0);    /* on average 16.5 s (11.0 before) */

    /* few errors, now and then a fade: a letter is taken at once there */
    p_random = p_fade = 0.0005;
    fade_len = 8;
    many("good, fades", 100, 135, &s);
    CHECK(s.wrong_runs <= 2);           /* (rubbish that looks clean: 1 block in 1024 of it) */
    CHECK_EQ(s.ps_runs + s.pi_runs + s.ct_runs + s.lost, 0);
    CHECK_EQ(s.full_n, 100);
    CHECK(s.full / s.full_n < 8.0);

    /* bits at random alone, a third of the blocks mended: mending still
     * brings the text (at the report's rates it would take 30 s without) */
    p_random = 0.02;
    p_fade = 0.0;
    many("mended", 50, 135, &s);
    CHECK(s.mended > 0.3 * (s.good + s.mended + s.bad));
    CHECK_EQ(s.wrong_runs + s.ps_runs + s.pi_runs + s.ct_runs + s.lost, 0);
    CHECK_EQ(s.full_n, 50);
    CHECK(s.full / s.full_n < 18.0);

    /* no station: nothing is made up of the noise */
    noise_only = 1;
    many("no station", 20, 600, &s);
    CHECK_EQ(s.wrong_runs + s.ps_runs + s.pi_runs + s.ct_runs, 0);
    noise_only = 0;

    /* the whole receiver, from the baseband, in noise */
    bb_noise = 0.60;
    many("baseband in noise", 20, 135, &s);
    CHECK(s.mended > 0.1 * (s.good + s.mended + s.bad));
    CHECK_EQ(s.wrong_runs + s.ps_runs + s.pi_runs + s.ct_runs + s.lost, 0);
    CHECK_EQ(s.full_n, 20);
    CHECK(s.full / s.full_n < 10.0);
    bb_noise = 0.0;

    /* a new text, clean and on the noisy station */
    p_random = p_fade = 0.0;
    sum = text_change(1, &mixed);
    printf("a new text, clean: whole after %.1f s\n", sum);
    CHECK_EQ(mixed, 0);
    CHECK(sum > 0.0 && sum < 4.0);
    p_random = 0.010;
    p_fade = 0.0055;
    fade_len = 10;
    for (sum = 0.0, k = 1; k <= 20; k++) {
        double t = text_change((unsigned long long)k, &mixed);

        CHECK(t > 0.0);
        sum += t;
    }
    printf("a new text, noisy: whole after %.1f s, groups with a wrong letter %d\n", sum / 20, mixed);
    CHECK_EQ(mixed, 0);
    CHECK(sum / 20 < 20.0);

    /* the name: at the error rate of the radio that showed mixtures (43 %
     * good, 31 % mended, 25 % bad), names of 3 and 5 s, changed anywhere in
     * a round of the four pairs: never a mixture, but names still come */
    {
        struct names m;

        p_random = 0.019;
        p_fade = 0.0075;
        fade_len = 10;
        scroll = 34;
        names("scrolling, 3 s each, very noisy", 100, 120, &m);
        all = m.good + m.mended + m.bad;
        CHECK(fabs(m.good / all - 0.43) < 0.05);
        CHECK(fabs(m.mended / all - 0.31) < 0.05);
        CHECK(fabs(m.bad / all - 0.25) < 0.03);
        CHECK_EQ(m.mixed, 0);
        CHECK(m.shown > 0.1 * m.sent);
        scroll = 57;
        names("scrolling, 5 s each, very noisy", 100, 120, &m);
        CHECK_EQ(m.mixed, 0);
        CHECK(m.shown > 0.3 * m.sent);
        name_every = 3;
        names("the same, 3.8 pairs a second", 100, 120, &m);
        CHECK_EQ(m.mixed, 0);
        /* a name that stands still: whole when it comes, and it comes */
        scroll = 0;
        names("fixed, 3.8 pairs a second, very noisy", 100, 120, &m);
        CHECK_EQ(m.mixed, 0);
        CHECK_EQ(m.none, 0);
        CHECK(m.first < 20.0);
        name_every = 2;
        names("fixed, very noisy", 100, 120, &m);
        CHECK_EQ(m.mixed, 0);
        CHECK_EQ(m.none, 0);
        CHECK(m.first < 8.0);
        /* and a clean station, and one with a fade now and then */
        p_random = p_fade = 0.0;
        names("fixed, clean", 1, 120, &m);
        CHECK_EQ(m.mixed, 0);
        CHECK(m.first < 2.0);
        for (scroll = 23; scroll <= 34; scroll += 11)
            for (name_every = 2; name_every <= 3; name_every++) {
                char what[64];

                snprintf(what, sizeof what, "scrolling, %.0f s each, every %d. group, clean", scroll * GROUP_S, name_every);
                names(what, 1, 120, &m);
                CHECK_EQ(m.mixed, 0);
                CHECK(m.shown >= m.sent - 1);           /* every one (the last may be cut short) */
            }
        name_every = 2;
        scroll = 34;
        p_random = p_fade = 0.0005;
        fade_len = 8;
        names("scrolling, 3 s each, good, fades", 100, 120, &m);
        CHECK_EQ(m.mixed, 0);
        CHECK(m.shown > 0.95 * m.sent);

        /* the station as the radio counted it. Names of 3 s: 65 of 100 runs
         * had none in 80 s, as the radio had none, while each pair had to
         * come twice in one showing and the bad blocks were left out */
        p_random = 0.025;
        p_fade = 0.002;
        fade_len = 10;
        p_long = 0.0009;
        long_len = 100;
        p_slip = 0.5;
        other_groups = 1;
        name_every = 3;
        scroll = 34;
        names("as counted on the radio, 3 s each", 100, 120, &m);
        all = m.good + m.mended + m.bad;
        CHECK(fabs(m.good / all - 0.416) < 0.03);
        CHECK(fabs(m.mended / all - 0.328) < 0.03);
        CHECK(fabs(m.bad / all - 0.256) < 0.03);
        CHECK(fabs(m.syncs - 61) < 12);
        CHECK(m.mixed < 0.01 * m.right);
        CHECK(m.late <= 5);
        CHECK(m.first < 35.0);
        CHECK(m.shown > 0.35 * m.sent);
        scroll = 57;
        names("the same, 5 s each", 100, 120, &m);
        CHECK(m.mixed < 0.01 * m.right);
        CHECK(m.late <= 3);
        CHECK(m.first < 28.0);
        scroll = 91;
        names("the same, 8 s each", 100, 120, &m);
        CHECK(m.mixed < 0.01 * m.right);
        CHECK(m.late <= 3);
        CHECK(m.first < 25.0);
        scroll = 17;
        names("the same, 1.5 s each", 100, 120, &m);
        CHECK(m.mixed < 0.01 * m.right);
        /* two names in turn: what came before and after one was gone */
        names_sent = two_ps;
        names_n = 2;
        names("the same, two names, 1.5 s each", 100, 120, &m);
        CHECK(m.mixed < 0.01 * m.right);
        scroll = 34;
        names("the same, two names, 3 s each", 100, 120, &m);
        CHECK(m.mixed < 0.01 * m.right);
        CHECK(m.late <= 3);
        scroll = 0;
        names("the same, a name that stands still", 100, 120, &m);
        CHECK(m.mixed < 0.01 * m.right);
        CHECK_EQ(m.none, 0);
        CHECK(m.first < 15.0);
        names_sent = scroll_ps;
        names_n = 6;
        other_groups = 0;
        p_long = p_slip = 0.0;
        fade_left = long_left = 0;
    }

    /* 2B groups, and a text that ends with a carriage return */
    do_clear();
    p_random = p_fade = 0.0;
    fade_left = 0;
    rt_sent = rt_short;
    ver_b = 1;
    for (k = 0; k < 80; k++)
        station(k);
    CHECK(is_text(rt_short, 19));
    CHECK_EQ(rds.pi, PI_SENT);
    return check_done("rds_text");
}
