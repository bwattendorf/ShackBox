/* Encrypted DMR calls in the radio's own receiver (modes/dmr.c), which has
 * two listeners:
 *   the hotspot's tap (to a network, converted): never a frame of an
 *     encrypted call, whatever is lost of it, and nothing of any call until
 *     its own data say it is clear; then from the first burst received;
 *   the speaker: every call as it always was, until it is known to be
 *     encrypted; from there to its end nothing.
 * The bursts are made with our own layer 2 and given to the receiver as its
 * demodulator does; some calls go through the transmitter and the
 * demodulator too, with noise. */
#include <stdio.h>
#include <string.h>
#include "host.h"
#include "../modes/dmr.c"
#include "call_rx.h"
#include "../app/dv_set.h"

struct dv_rx_seen dv_rx_seen;
static struct settings saved;
void settings_get(struct settings *s) { *s = saved; }
int dv_sql_open(int dsql, const char *ur, const char *my, int flag1) { (void)dsql; (void)ur; (void)my; (void)flag1; return 1; }
void dv_set_read(int *dsql, char my[16]) { *dsql = 0; memset(my, 0, 16); }

/* the call display's last IDs, and every call's end */
static int ids_n, flags, begins, ends;
static uint32_t ids_src, ids_dst;
static int any_crypt;
int call_rx_post(int type, const uint8_t *p, int n)
{
    (void)type; (void)p; (void)n;
    return 1;
}
/* a frame's first byte says whose it is, 0xEE an encrypted call's */
#define CLEAR 0x11
#define ENC 0xEE
static int spk[256], spk_n;             /* the speaker's: given to the vocoder */
static int heard[256], total, last_i, order_bad, most;  /* the hotspot's: from the tap */
static int this_burst;
static void tap(int type, int a, uint32_t src, uint32_t dst, const uint8_t *d, int n)
{
    if (type == DV_TAP_BEGIN) {
        begins++;
        flags = 0;
    } else if (type == DV_TAP_END) {
        ends++;
    } else if (type == DV_TAP_IDS) {
        ids_n++;
        flags = a;
        any_crypt |= a & DV_F_CRYPT;
        ids_src = src;
        ids_dst = dst;
    } else if (type == DV_TAP_FRAME) {
        CHECK_EQ(a, 1);
        CHECK_EQ(n, 9);
        /* its own data said clear, or it was held from before they were doubted */
        CHECK(playing >= 0 && (slots[playing].crypt == 0 || (slots[playing].crypt < 0 && held.ok > 0)));
        heard[d[0]]++;
        total++;
        if (heard[d[0]] > 1 && d[1] != (uint8_t)(last_i + 1))
            order_bad++;
        last_i = d[1];
        if (++this_burst > most)
            most = this_burst;
    }
}
/* as app/voc_cmd.c's voice_in: the frame's copy to the tap, unless it is the
 * speaker's alone, then decoded */
static void vocoder(int codec, const uint8_t *b, int n)
{
    CHECK_EQ(codec, 1);
    CHECK_EQ(n, 9);
    CHECK(playing >= 0 && slots[playing].crypt != 1);           /* known to be encrypted: muted */
    dv_call_voice(codec, b, n);
    spk[b[0]]++;
    spk_n++;
}

/* ------------------------------------------------------ the bursts */
struct talk {
    int who;                            /* its frames' first byte */
    int flco;                           /* group 0, unit to unit 3 */
    int fid, options;                   /* as its LC says */
    uint32_t dst, src;
    int i;                              /* its next frame */
};
static const struct talk clear_ = { CLEAR, 0, 0, 0, 91, 1111, 0 }, enc_ = { ENC, 0, 0, 0x40, 91, 2222, 0 };

static void lc_of(const struct talk *t, uint8_t out[9])
{
    dmr_lc_make(out, (uint8_t)t->flco, (uint8_t)t->options, t->dst, t->src);
    out[1] = (uint8_t)t->fid;
}

/* 30 ms: a burst on the air, or nothing one can read (@b 0) */
static void air(const uint8_t *b, int sync)
{
    static int16_t zero[RATE * 30 / 1000];
    dmr_burst_t d;

    memset(&d, 0, sizeof d);
    d.sync = sync;
    if (b) {
        memcpy(d.bits, b, sizeof d.bits);
    } else {
        for (unsigned i = 0; i < sizeof d.bits; i++)
            d.bits[i] = (uint8_t)(0x35 * i + 0x9B);
        d.bits[13] ^= 0x01;             /* its EMB a wrong one, as 63 of 64 of noise's are */
        d.mse = 1000;
    }
    this_burst = 0;
    on_burst(0, &d);
    dmr_rx_samples(zero, RATE * 30 / 1000);
}

static int slot;                        /* the timeslot of the calls below: 0, 1 */
static int emb_bad;                     /* the EMB of the bursts below can not be read, the rest can */
/* a TDMA frame, 60 ms: @b on the timeslot, nothing on the other */
static void frame(const uint8_t *b, int sync)
{
    uint8_t x[DMR_BURST_BYTES], cc, pi, lcss;

    if (slot)
        air(0, DMR_SYNC_NONE);
    if (b && emb_bad) {
        memcpy(x, b, sizeof x);
        x[13] ^= 0x0D;                  /* bits 108 to 111, its first half */
        CHECK(!dmr_emb(x, &cc, &pi, &lcss));
        b = x;
    }
    air(b, sync);
    if (!slot)
        air(0, DMR_SYNC_NONE);
}
#define DATA_SYNC  (slot ? DMR_SYNC_TS2_DATA : DMR_SYNC_TS1_DATA)
#define VOICE_SYNC (slot ? DMR_SYNC_TS2_VOICE : DMR_SYNC_TS1_VOICE)

static void data(int dt, const uint8_t info[12])
{
    uint8_t b[DMR_BURST_BYTES];

    dmr_burst_data(b, info, 1, (uint8_t)dt, DATA_SYNC);
    frame(b, DATA_SYNC);
}
static void header(const struct talk *t)
{
    uint8_t l[9], full[12];

    lc_of(t, l);
    dmr_full_lc_make(l, DMR_MASK_VOICE_LC_HEADER, full);
    data(DMR_DT_VOICE_LC_HEADER, full);
}
static void terminator(const struct talk *t)
{
    uint8_t l[9], full[12];

    lc_of(t, l);
    dmr_full_lc_make(l, DMR_MASK_TERMINATOR_LC, full);
    data(DMR_DT_TERMINATOR_LC, full);
}
/* a PI header burst; @lost: what it holds does not match its CRC; @weak:
 * @wrong of 1000 of its bits wrong, the sync's apart */
static uint32_t pi_x = 77;
static uint32_t pi_rnd(void) { pi_x = pi_x * 1103515245u + 12345u; return (pi_x >> 16) % 1000; }
static void pi_header_(int lost, int weak, uint32_t wrong)
{
    static const uint8_t alg[10] = { 0x21, 0x10, 0x01, 1, 2, 3, 4, 0, 0, 91 };
    uint8_t out[12], b[DMR_BURST_BYTES];

    dmr_crc_ccitt_make(alg, 0x6969, out);
    out[3] ^= (uint8_t)lost;
    dmr_burst_data(b, out, 1, DMR_DT_PI_HEADER, DATA_SYNC);
    for (int i = 0; weak && i < 264; i++)
        if ((i < 108 || i >= 156) && pi_rnd() < wrong)
            b[i >> 3] ^= (uint8_t)(0x80 >> (i & 7));
    frame(b, DATA_SYNC);
}
static void pi_header(void) { pi_header_(0, 0, 0); }
/* @t's voice LC header or terminator, its slot type misread as a PI header's */
static void not_pi(const struct talk *t, uint32_t mask)
{
    uint8_t l[9], full[12];

    lc_of(t, l);
    dmr_full_lc_make(l, mask, full);
    data(DMR_DT_PI_HEADER, full);
}
static void silence_(int frames)
{
    for (int i = 0; i < frames; i++)
        frame(0, DMR_SYNC_NONE);
}

static int damage;                      /* these bits of two bytes of each fragment wrong */
/* one voice burst at @v of the superframe; @readable 0: its embedded LC is not */
static void make_voice(struct talk *t, int v, int readable, uint8_t b[DMR_BURST_BYTES])
{
    static const uint8_t lcss[6] = { 0, DMR_LCSS_FIRST, DMR_LCSS_CONT, DMR_LCSS_CONT, DMR_LCSS_LAST, DMR_LCSS_SINGLE };
    uint8_t f[3][9], l[9], frag[4][4], none[4] = { 0 };

    for (int k = 0; k < 3; k++, t->i++) {
        memset(f[k], 0x5A, 9);
        f[k][0] = (uint8_t)t->who;
        f[k][1] = (uint8_t)t->i;
    }
    lc_of(t, l);
    dmr_emb_lc_make(l, frag);
    if (!readable)
        for (int k = 0; k < 4; k++)
            frag[k][0] ^= 0xFF, frag[k][2] ^= 0x3C;
    for (int k = 0; k < 4; k++)
        frag[k][0] ^= (uint8_t)damage, frag[k][3] ^= (uint8_t)damage;
    if (!v)
        dmr_burst_voice_sync(b, (const uint8_t(*)[9])f, VOICE_SYNC);
    else
        dmr_burst_voice_emb(b, (const uint8_t(*)[9])f, 1, 0, lcss[v], v < 5 ? frag[v - 1] : none);
}
static void voice_part(struct talk *t, int from, int to, int unreadable_to)
{
    uint8_t b[DMR_BURST_BYTES];

    for (int i = from; i < to; i++) {
        make_voice(t, i % 6, i >= unreadable_to, b);
        frame(b, i % 6 ? DMR_SYNC_NONE : VOICE_SYNC);
    }
}

static void fresh(void)
{
    dmr_rx_start();
    memset(heard, 0, sizeof heard);
    memset(spk, 0, sizeof spk);
    spk_n = 0;
    ids_n = flags = begins = ends = any_crypt = total = order_bad = most = 0;
    ids_src = ids_dst = 0;
}

/* a call from its header: every frame, in order, none later than its burst */
static void t_clear(void)
{
    for (int k = 0; k < 8; k++) {
        struct talk t = clear_;

        slot = k & 1;
        t.flco = k & 2 ? DMR_FLCO_UNIT : DMR_FLCO_GROUP;
        t.options = k & 4 ? 0xBF : 0;   /* emergency, broadcast, priority, the spare bits: not privacy */
        fresh();
        header(&t);
        header(&t);
        voice_part(&t, 0, 1, 0);
        CHECK_EQ(total, 3);             /* no delay: with its first burst */
        CHECK_EQ(spk_n, 3);
        voice_part(&t, 1, 18, 0);
        terminator(&t);
        CHECK_EQ(heard[CLEAR], 54);
        CHECK_EQ(spk[CLEAR], 54);
        CHECK_EQ(order_bad, 0);
        CHECK_EQ(most, 3);
        CHECK_EQ(flags, k & 2 ? 0 : DV_F_GROUP);
        CHECK_EQ(ids_src, 1111);
        CHECK_EQ(ids_dst, 91);
        CHECK_EQ(begins, 1);
        CHECK_EQ(ends, 1);
    }
}

/* encrypted: said by any one of the LC header, the embedded LC, a PI
 * header; group or private, either timeslot, whatever maker's feature set */
static void t_encrypted(void)
{
    static const uint8_t fids[] = { 0x00, 0x10, 0x68 };

    for (int k = 0; k < 4 * 3 * 4; k++) {
        struct talk t = enc_;
        int how = k & 3;                /* 0 the header, 1 a PI header alone, 2 no header, 3 both headers */

        slot = k >> 2 & 1;
        t.flco = k >> 3 & 1 ? DMR_FLCO_UNIT : DMR_FLCO_GROUP;
        t.fid = fids[k >> 4];
        if (how == 1)
            t.options = 0;              /* its LC says nothing of it */
        fresh();
        if (how != 2)
            header(&t);
        if (how & 1)
            pi_header();
        voice_part(&t, 0, 24, 0);
        CHECK_EQ(total, 0);
        CHECK_EQ(spk_n, how == 2 ? 12 : 0);     /* its bursts A to D, before E ends the LC that says it: 240 ms */
        CHECK_EQ(flags, (t.flco ? 0 : DV_F_GROUP) | DV_F_CRYPT);
        CHECK_EQ(ids_src, 2222);
        CHECK_EQ(begins, 1);
        terminator(&t);
        CHECK_EQ(ends, 1);
        CHECK_EQ(total, 0);
    }
    slot = 0;
}

/* joined late, at every place of the superframe; the embedded LC not
 * readable for some superframes. Clear: played once it is read, from the
 * first burst it followed or the last 360 ms before; encrypted: never */
static void t_late(void)
{
    for (int from = 0; from < 6; from++)
        for (int bad = 0; bad < 4; bad++) {
            struct talk c = clear_, e = enc_;
            int first = (from + 5) / 6 * 6, lc = first + 6 * bad + 4;   /* its first A; the burst that ends its first good LC */
            int want = (30 - lc) * 3 + (bad ? 18 : 12);

            fresh();
            voice_part(&c, from, lc, first + 6 * bad);
            CHECK_EQ(total, 0);         /* not known yet */
            CHECK_EQ(spk_n, (lc - first) * 3);  /* but on the speaker */
            CHECK_EQ(begins, 1);        /* but shown */
            voice_part(&c, lc, 30, 0);
            CHECK(most <= 6);           /* what was held catches up a burst at a time */
            terminator(&c);
            silence_(1);                /* the last of it catches up */
            CHECK_EQ(heard[CLEAR], want);
            CHECK_EQ(spk[CLEAR], (30 - first) * 3);     /* all of it from its first A */
            CHECK_EQ(order_bad, 0);
            CHECK_EQ(flags, DV_F_GROUP);
            fresh();
            voice_part(&e, from, 30, first + 6 * bad);
            terminator(&e);
            CHECK_EQ(total, 0);
            CHECK_EQ(spk_n, 12 + 18 * bad);     /* until it is known: 240 ms, and 360 for each LC not read */
            CHECK_EQ(flags, DV_F_GROUP | DV_F_CRYPT);
        }
    /* over before it was known: not played, and its terminator, which came
     * after it all, can not say "clear"; nor does another thing's LC */
    for (int n = 1; n < 5; n++) {
        struct talk c = clear_;

        fresh();
        voice_part(&c, 0, n, 0);
        terminator(&c);
        CHECK_EQ(total, 0);
        CHECK_EQ(spk_n, 3 * n);
        CHECK_EQ(ends, 1);
    }
    {
        struct talk a = clear_;

        a.flco = 4;                     /* a talker alias block: no service options in it */
        fresh();
        voice_part(&a, 0, 30, 0);
        CHECK_EQ(total, 0);
        CHECK_EQ(spk_n, 90);
    }
    /* ... but "encrypted" it can: shown so */
    {
        struct talk e = enc_;

        fresh();
        voice_part(&e, 0, 3, 0);
        CHECK_EQ(any_crypt, 0);
        terminator(&e);
        CHECK_EQ(total, 0);
        CHECK_EQ(flags, DV_F_GROUP | DV_F_CRYPT);
        CHECK_EQ(ends, 1);
    }
    /* over while what was held catches up: the rest of it at its end */
    {
        struct talk c = clear_;

        fresh();
        voice_part(&c, 0, 6, 0);
        terminator(&c);
        CHECK_EQ(heard[CLEAR], 18);
        CHECK_EQ(order_bad, 0);
    }
}

/* clear, its end lost, then an encrypted one: at every place, any pause,
 * its headers received or not. Clear must be said again. And the other way */
static void t_after(void)
{
    for (int stop = 1; stop <= 12; stop++)
        for (int pause = 1; pause <= 9; pause++)
            for (int h = 0; h < 4; h++) {       /* the second's headers: both lost, LC, PI, both */
                struct talk c = clear_, e = enc_;

                fresh();
                header(&c);
                voice_part(&c, 0, stop, 0);
                silence_(pause);
                if (h & 1)
                    header(&e);
                if (h & 2)
                    pi_header();
                voice_part(&e, 0, 20, h ? 12 : 0);
                CHECK_EQ(heard[CLEAR], stop * 3);
                CHECK_EQ(heard[ENC], 0);
                CHECK_EQ(spk[CLEAR], stop * 3);
                CHECK_EQ(spk[ENC], h ? 0 : 12);
                CHECK(any_crypt);
                fresh();
                header(&e);
                voice_part(&e, 0, stop, 0);
                silence_(pause);
                if (h & 1) {            /* a clear one with its header: heard, all of it */
                    header(&c);
                    c.i = 0;
                    voice_part(&c, 0, 12, 0);
                    CHECK_EQ(heard[CLEAR], 36);
                    CHECK_EQ(spk[CLEAR], 36);
                    CHECK_EQ(flags, DV_F_GROUP);
                }
                CHECK_EQ(heard[ENC], 0);
                CHECK_EQ(spk[ENC], 0);
            }
}

/* the answer changes during the call */
static void t_changes(void)
{
    struct talk t = clear_;
    int n;

    fresh();
    header(&t);
    voice_part(&t, 0, 6, 0);
    t.options = 0x40;
    voice_part(&t, 6, 10, 0);
    CHECK_EQ(total, 24);                /* burst C has the privacy bit: A and B are out, no more */
    CHECK_EQ(spk_n, 30);
    voice_part(&t, 10, 11, 0);          /* the LC is whole: known */
    CHECK_EQ(total, 24);
    CHECK_EQ(spk_n, 30);
    CHECK_EQ(flags, DV_F_GROUP | DV_F_CRYPT);
    voice_part(&t, 11, 30, 0);
    CHECK_EQ(total, 24);
    t.options = 0;                      /* and back: not to this call's end */
    voice_part(&t, 30, 48, 0);
    CHECK_EQ(total, 24);
    CHECK_EQ(spk_n, 30);
    terminator(&t);
    CHECK_EQ(ends, 1);
    t = clear_;                         /* the next call is its own */
    n = total;
    header(&t);
    voice_part(&t, 0, 6, 0);
    CHECK_EQ(total, n + 18);
    /* a PI header after the call's header; its voice then never begins */
    t = clear_;
    fresh();
    header(&t);
    pi_header();
    CHECK_EQ(flags, DV_F_GROUP | DV_F_CRYPT);   /* said at once: its IDs are known */
    CHECK_EQ(ids_src, 1111);
    voice_part(&t, 0, 12, 0);
    CHECK_EQ(total, 0);
    CHECK_EQ(spk_n, 0);
}

/* another station's encrypted call received right after a clear one, on its
 * very bursts, the end of the one and the header of the other lost, with up
 * to three unreadable frames between: a few frames of it can be out before a
 * fragment of its embedded LC tells it; an encrypted call by the same talker
 * has to come as far as burst C */
static uint32_t rnd_x = 5;
static uint32_t rnd(uint32_t n) { rnd_x = rnd_x * 1103515245u + 12345u; return (rnd_x >> 16) % n; }
static void t_adjoining(void)
{
    for (int quiet = 0; quiet <= 3; quiet++)
        for (int same = 0; same < 2; same++) {
            int cases = 0, worst = 0, sum = 0, n = 0;

            for (int stop = 1; stop <= 12; stop++)
                for (int at = 0; at < 6; at++)
                    for (int k = 0; k < 10; k++, n++) {
                        struct talk c = clear_, e = enc_;

                        if (k) {
                            c.src = 3100000 + rnd(90000);
                            e.src = 3100000 + rnd(90000);
                        }
                        if (same)
                            e.src = c.src;
                        fresh();
                        header(&c);
                        voice_part(&c, 0, stop, 0);
                        silence_(quiet);
                        voice_part(&e, at, at + 20, 0);
                        CHECK(heard[CLEAR] >= stop * 3);
                        CHECK(any_crypt);
                        cases += heard[ENC] > 0;
                        sum += heard[ENC];
                        worst = heard[ENC] > worst ? heard[ENC] : worst;
                    }
            printf("test_dmr_priv.c: encrypted %d frames after a clear call, %s: out in %d of %d, %d.%02d frames each, %d at most\n",
                   quiet, same ? "the same talker" : "another", cases, n, sum / n, sum * 100 / n % 100, worst);
            CHECK(worst <= (quiet < 2 ? 15 : 0));
            CHECK(sum <= (quiet == 0 ? 3 * n : quiet == 1 ? n : 0));
        }
    /* another clear one instead: nothing of either is lost */
    for (int stop = 1; stop <= 12; stop++) {
        struct talk c = clear_, d = clear_;

        d.src = 2222;
        fresh();
        header(&c);
        voice_part(&c, 0, stop, 0);
        voice_part(&d, stop % 6, 24, 0);
        terminator(&d);
        CHECK_EQ(total, (stop + 24 - stop % 6) * 3);
        CHECK_EQ(any_crypt, 0);
    }
}

/* a clear call that sends other things in its LC's place now and then (a
 * talker alias in blocks, its position): not a frame is lost, and once they
 * have been seen in it they do not hold it any more either. An encrypted
 * call's alias tells nothing: it is held as any that has not said */
static void alias_part(struct talk *t, int block, int first)
{
    static const uint8_t lcss[6] = { 0, DMR_LCSS_FIRST, DMR_LCSS_CONT, DMR_LCSS_CONT, DMR_LCSS_LAST, DMR_LCSS_SINGLE };
    uint8_t l[9] = { (uint8_t)(4 + block), 0, 0x4E, 0x30, 0x43, 0x41, 0x4C, (uint8_t)(0x4C + 7 * block), 0x20 }, frag[4][4];

    dmr_emb_lc_make(l, frag);
    for (int v = first; v < 6; v++) {
        uint8_t f[3][9], none[4] = { 0 }, b[DMR_BURST_BYTES];

        for (int k = 0; k < 3; k++, t->i++) {
            memset(f[k], 0x5A, 9);
            f[k][0] = (uint8_t)t->who;
            f[k][1] = (uint8_t)t->i;
        }
        if (v)
            dmr_burst_voice_emb(b, (const uint8_t(*)[9])f, 1, 0, lcss[v], v < 5 ? frag[v - 1] : none);
        else
            dmr_burst_voice_sync(b, (const uint8_t(*)[9])f, VOICE_SYNC);
        frame(b, v ? DMR_SYNC_NONE : VOICE_SYNC);
    }
}
static void t_alias(void)
{
    struct talk c = clear_, e = enc_;
    int want = 0;

    fresh();
    header(&c);
    for (int k = 0; k < 20; k++) {      /* its LC, a block, its LC, the next block... */
        if (k & 1)
            alias_part(&c, k / 2 % 5, 0);
        else
            voice_part(&c, 0, 6, 0);
        want += 18;
        if (k >= 13)                    /* all five seen: no hold, nothing late */
            CHECK_EQ(total, want);
    }
    terminator(&c);
    CHECK_EQ(total, want);
    CHECK_EQ(order_bad, 0);
    CHECK_EQ(any_crypt, 0);
    CHECK(most <= 6);
    /* encrypted at once after a clear one, an alias first */
    c = clear_;
    fresh();
    header(&c);
    voice_part(&c, 0, 6, 0);
    alias_part(&e, 0, 0);
    voice_part(&e, 0, 12, 0);
    CHECK_EQ(heard[CLEAR], 18);
    CHECK(heard[ENC] <= 3);             /* its burst A */
    CHECK(any_crypt);
    /* ... with the same talker's aliases, seen in his clear call: the very
     * same bits, nothing tells them before his LC. But not more of them in a
     * row than the clear call ever sent */
    for (int row = 1; row <= 4; row++)
        for (int n = 1; n <= 5; n++) {
            int out = 0;

            c = clear_;
            e = enc_;
            e.src = c.src;
            fresh();
            header(&c);
            for (int k = 0; k < 60; k++)
                if (k % (row + 1))
                    alias_part(&c, (k - 1 - k / (row + 1)) % 5, 0);
                else
                    voice_part(&c, 0, 6, 0);
            voice_part(&c, 0, 6, 0);
            for (int k = 0; k < n; k++)
                alias_part(&e, k, 0);
            out = heard[ENC];
            voice_part(&e, 0, 12, 0);
            CHECK(any_crypt);
            CHECK(heard[ENC] <= (n <= row ? n * 18 + 6 : row * 18 + 3));
            if (n == 5 || (row == 1 && n == 1))
                printf("test_dmr_priv.c: encrypted after his clear call with his aliases, %d in a row, now %d: %d frames out (%d before his LC)\n",
                       row, n, heard[ENC], out);
        }
}

/* a PI header is one whatever is left of what it holds: encrypted, to the
 * call's end. Only a burst that says it is one and holds a voice LC header
 * or a terminator is none (its slot type is misread): it mutes nothing for
 * good, what comes waits until the call's LC says what it is */
static void t_pi(void)
{
    enum { GOOD, BAD, HEADER, TERM };

    for (int what = GOOD; what <= TERM; what++)
        for (int hdr = 0; hdr < 2; hdr++)
            for (int e = 0; e < 2; e++)
                for (int at = 0; at <= 12; at += 3) {
                    struct talk t = e ? enc_ : clear_;

                    fresh();
                    if (hdr)
                        header(&t);
                    voice_part(&t, 0, at, 0);
                    if (what <= BAD)
                        pi_header_(what == BAD, 0, 0);
                    else
                        not_pi(&t, what == HEADER ? DMR_MASK_VOICE_LC_HEADER : DMR_MASK_TERMINATOR_LC);
                    voice_part(&t, 0, 18, 0);
                    terminator(&t);
                    CHECK_EQ(heard[ENC], 0);
                    if (what <= BAD || e) {
                        CHECK(any_crypt);
                        CHECK_EQ(heard[CLEAR], e ? 0 : hdr || at > 4 ? at * 3 : 0);
                        CHECK(e || spk[CLEAR] == at * 3);
                    } else {
                        CHECK_EQ(any_crypt, 0);
                        CHECK_EQ(heard[CLEAR], hdr || at > 4 ? (at + 18) * 3 : 54);
                        CHECK_EQ(spk[CLEAR], (at + 18) * 3);
                    }
                }
    /* misread before the voice: "clear" said by the header before it counts no more */
    for (int k = 0; k < 2; k++) {
        struct talk c = clear_, e = enc_;

        fresh();
        header(&c);
        not_pi(&e, k ? DMR_MASK_VOICE_LC_HEADER : DMR_MASK_TERMINATOR_LC);
        voice_part(&e, 0, 12, 0);
        CHECK_EQ(heard[ENC], 0);
    }
}

/* calls that only their PI header marks (their LC says nothing of it), its
 * bits wrong: how many of 2000 get out. (0, 0, 0, 5, 17, 33 when only the
 * slot type told a PI header; now one whose slot type is lost is known by
 * what it holds.) */
static void t_pi_weak(void)
{
    static const int most_out[6] = { 0, 0, 0, 0, 8, 19 };

    pi_x = 77;
    for (int per = 0; per < 6; per++) {
        int out = 0;

        for (int k = 0; k < 2000; k++) {
            struct talk e = enc_;

            e.options = 0;
            fresh();
            header(&e);
            pi_header_(0, 1, (uint32_t)per * 10);
            voice_part(&e, 0, 6, 0);
            terminator(&e);
            out += heard[ENC] > 0;
        }
        printf("test_dmr_priv.c: marked by a PI header alone, %d %% of its bits wrong: %d of 2000 calls out\n", per, out);
        CHECK(out <= most_out[per]);
    }
}

/* a call held on suspicion, and then a terminator: it says whose voice that
 * was only if it has the known clear LC and nothing of the voice looked like
 * the same talker's encrypted. And an alias is learnt from no LC that says
 * "encrypted" */
static void t_suspect(void)
{
    for (int same = 0; same < 2; same++)
        for (int n = 1; n <= 9; n++) {
            struct talk c = clear_, e = enc_, x = clear_;
            int out;

            if (same)
                e.src = c.src;
            else
                x.src = 3333;
            fresh();
            header(&c);
            voice_part(&c, 0, 6, 0);
            for (int i = 0; i < n; i++)
                if (i == 4) {           /* burst E not read: its LC never whole */
                    silence_(1);
                    e.i += 3;
                } else {
                    voice_part(&e, i, i + 1, 0);
                }
            out = heard[ENC];
            CHECK(out <= (same ? 6 : 9));
            terminator(&x);             /* the same talker's clear one, or a third station's */
            silence_(12);
            CHECK_EQ(heard[ENC], out);
            CHECK_EQ(heard[CLEAR], 18);
        }
    {
        struct talk c = clear_, e = enc_;

        e.src = c.src;
        fresh();
        header(&c);
        voice_part(&c, 0, 6, 0);
        alias_part(&c, 0, 0);           /* an alias it may have */
        voice_part(&c, 0, 6, 0);
        terminator(&c);
        silence_(4);
        header(&e);                     /* encrypted; then a clear header, nothing between */
        header(&c);
        voice_part(&c, 0, 6, 0);
        terminator(&c);
        CHECK_EQ(heard[CLEAR], 54);
        header(&c);
        voice_part(&c, 0, 6, 0);
        voice_part(&e, 0, 12, 0);
        CHECK(heard[ENC] <= 6);
    }
}

/* something that is no LC in its place, the same all along: still the call
 * its header said is clear, when its voice follows that burst for burst.
 * @kind 0: bits wrong; 1: nothing, as in burst F */
static void own_part(struct talk *t, int from, int to, int kind)
{
    for (int i = from; i < to; i++) {
        uint8_t f[3][9], none[4] = { 0 }, b[DMR_BURST_BYTES];

        if (!kind || i % 6 == 0) {
            voice_part(t, i, i + 1, 9999);
            continue;
        }
        for (int k = 0; k < 3; k++, t->i++) {
            memset(f[k], 0x5A, 9);
            f[k][0] = (uint8_t)t->who;
            f[k][1] = (uint8_t)t->i;
        }
        dmr_burst_voice_emb(b, (const uint8_t(*)[9])f, 1, 0, DMR_LCSS_SINGLE, none);
        frame(b, DMR_SYNC_NONE);
    }
}
static void t_own(void)
{
    int sum;

    for (int kind = 0; kind < 2; kind++) {
        for (int n = 12; n <= 120; n *= 2)
            for (int hdrs = 0; hdrs < 4; hdrs++) {
                struct talk t = clear_;

                fresh();
                for (int h = 0; h < hdrs; h++)
                    header(&t);
                own_part(&t, 0, n, kind);
                terminator(&t);
                silence_(12);
                CHECK_EQ(heard[CLEAR], hdrs ? n * 3 : 0);
                CHECK_EQ(spk[CLEAR], n * 3);
                CHECK_EQ(order_bad, 0);
                CHECK(most <= 9);
            }
        /* a burst not read among the headers, or before the voice: that may
         * have been a PI header, so no more than 13 bursts of it */
        for (int k = 0; k < 2; k++) {
            struct talk t = clear_;

            fresh();
            header(&t);
            silence_(1);
            if (k)
                header(&t);
            own_part(&t, 0, 60, kind);
            CHECK(heard[CLEAR] <= 39);
        }
        /* ... or during it: what is in the LC's place says nothing any more */
        {
            struct talk c = clear_, e = enc_;

            fresh();
            header(&c);
            own_part(&c, 0, 18, kind);
            silence_(2);
            own_part(&e, 0, 30, kind);
            CHECK_EQ(heard[CLEAR], 54);
            CHECK_EQ(heard[ENC], 0);
        }
        /* its real LC came since: what was there before counts no more */
        {
            struct talk c = clear_, e = enc_;

            fresh();
            header(&c);
            own_part(&c, 0, 12, kind);
            voice_part(&c, 12, 18, 0);
            own_part(&e, 0, 30, kind);
            CHECK_EQ(heard[CLEAR], 54);
            CHECK(heard[ENC] <= 6);
        }
        /* the EMB of one burst of its first superframe not read: nothing to
         * compare with */
        for (int v = 1; v < 6; v++) {
            struct talk c = clear_;

            fresh();
            header(&c);
            own_part(&c, 0, v, kind);
            emb_bad = 1;
            own_part(&c, v, v + 1, kind);
            emb_bad = 0;
            own_part(&c, v + 1, 60, kind);
            CHECK(heard[CLEAR] <= 39);
        }
        /* forgotten with a doubt, a burst lost in the same call */
        {
            struct talk c = clear_;

            fresh();
            header(&c);
            own_part(&c, 0, 18, kind);
            CHECK_EQ(slots[slot].own, OWN_KNOWN);
            silence_(1);
            own_part(&c, 0, 1, kind);
            CHECK_EQ(begins, 1);
            CHECK_EQ(slots[slot].own, OWN_NO);
        }
        /* an encrypted call straight after such a one: as after any other */
        sum = 0;
        for (int same = 0; same < 2; same++)
            for (int stop = 12; stop < 24; stop++)
                for (int at = 0; at < 6; at++) {
                    struct talk c = clear_, e = enc_;

                    if (same)
                        e.src = c.src;
                    fresh();
                    header(&c);
                    own_part(&c, 0, stop, kind);
                    voice_part(&e, at, at + 24, 0);
                    CHECK(any_crypt);
                    CHECK(heard[ENC] <= 15);
                    sum += heard[ENC];
                }
        printf("test_dmr_priv.c: encrypted straight after a clear call with no LC in its place (%d): %d.%02d frames on average\n",
               kind, sum / 144, sum * 100 / 144 % 100);
        CHECK(sum <= 144 * 3);
    }
    /* what repeats is the LC with the privacy bit, damaged the same way each
     * time so that it is never read: that is no clear call, whatever its
     * header said (a PI header before that one, lost) */
    for (int bit = 0; bit < 8; bit++) {
        struct talk e = enc_;

        if (bit == 1)                   /* row 1 holds the options */
            continue;
        e.options = 0;
        fresh();
        header(&e);
        e.options = 0x40;
        damage = 0x80 >> bit;
        voice_part(&e, 0, 60, 0);
        damage = 0;
        CHECK_EQ(any_crypt, 0);         /* it was not read */
        CHECK(heard[ENC] <= 6);
    }
}

/* a call over with much of it still held (its last LCs not read, its
 * terminator says it was clear): it goes out bit by bit, the converter never
 * has more at once than one burst's; a call that comes before that is done
 * loses nothing */
static void t_end(void)
{
    int lost = 0;

    for (int pause = 0; pause <= 12; pause++) {
        struct talk c = clear_, d = clear_;

        d.src = 2222;
        d.who = 0x22;
        fresh();
        header(&c);
        voice_part(&c, 0, 6, 0);
        voice_part(&c, 6, 18, 9999);
        CHECK_EQ(heard[CLEAR], 21);
        terminator(&c);
        CHECK(heard[CLEAR] < 54);
        CHECK_EQ(ends, 0);
        silence_(pause);
        CHECK_EQ(ends, heard[CLEAR] == 54);
        CHECK(pause < 6 || heard[CLEAR] == 54);
        header(&d);
        CHECK_EQ(ends, 1);
        CHECK_EQ(begins, 2);
        CHECK_EQ(ids_src, 2222);
        lost += 54 - heard[CLEAR];
        CHECK(54 - heard[CLEAR] <= 21);
        voice_part(&d, 0, 12, 0);
        terminator(&d);
        CHECK_EQ(heard[0x22], 36);
        CHECK_EQ(ends, 2);
        CHECK(most <= 12);
    }
    printf("test_dmr_priv.c: 33 frames held at a call's end, the next call 0 to 720 ms after it: %d frames of 13 calls lost\n", lost);
    {                                   /* the receiver started again before that is done: nothing is left */
        struct talk c = clear_;

        fresh();
        header(&c);
        voice_part(&c, 0, 6, 0);
        voice_part(&c, 6, 18, 9999);
        terminator(&c);
        CHECK_EQ(closing, 1);
        fresh();
        CHECK_EQ(closing, 0);
        silence_(4);
        CHECK_EQ(total + begins + ends, 0);
    }
    for (int more = 0; more < 12; more++) {     /* its LC says it just before the end: 36 held then */
        struct talk c = clear_;

        fresh();
        header(&c);
        voice_part(&c, 0, 6, 0);
        voice_part(&c, 6, 18, 9999);
        voice_part(&c, 18, 23 + more, 0);
        terminator(&c);
        silence_(8);
        CHECK_EQ(ends, 1);
        CHECK(most <= 9);
        CHECK(heard[CLEAR] >= (23 + more) * 3 - 12);
    }
}

/* both timeslots at once: an encrypted call does not keep a clear one of the
 * other timeslot from being heard, and never comes back over it */
static void t_both(void)
{
    for (int k = 0; k < 4; k++) {       /* the clear one's header seen or not; which timeslot */
        struct talk c = clear_, e = enc_, *t[2];
        uint8_t b[DMR_BURST_BYTES], l[9], full[12];
        int cs = k & 1;

        t[cs] = &c;
        t[!cs] = &e;
        fresh();
        slot = !cs;
        header(&e);
        voice_part(&e, 0, 6, 0);
        CHECK_EQ(flags, DV_F_GROUP | DV_F_CRYPT);
        if (k & 2) {
            slot = cs;
            lc_of(&c, l);
            dmr_full_lc_make(l, DMR_MASK_VOICE_LC_HEADER, full);
            for (int s = 0; s < 2; s++) {
                if (s == cs) {
                    dmr_burst_data(b, full, 1, DMR_DT_VOICE_LC_HEADER, DATA_SYNC);
                    air(b, DATA_SYNC);
                } else {
                    slot = s;
                    make_voice(&e, 0, 1, b);
                    air(b, VOICE_SYNC);
                    slot = cs;
                }
            }
        }
        for (int i = k & 2 ? 1 : 0; i < 24; i++)
            for (int s = 0; s < 2; s++) {
                int v = s == cs && (k & 2) ? i - 1 : i;

                slot = s;
                make_voice(t[s], v % 6, 1, b);
                air(b, v % 6 ? DMR_SYNC_NONE : VOICE_SYNC);
            }
        CHECK_EQ(heard[ENC], 0);
        CHECK_EQ(spk[ENC], 0);
        CHECK_EQ(spk[CLEAR], heard[CLEAR]);
        CHECK(heard[CLEAR] >= (k & 2 ? 23 : 24 - 4) * 3);
        CHECK_EQ(flags, DV_F_GROUP);
        CHECK_EQ(ids_src, 1111);
    }
    slot = 0;
}

/* data, CSBKs and idle bursts: no call, as before; between a call's header
 * and its voice they change nothing */
static void t_data(void)
{
    static const int dt[] = { DMR_DT_CSBK, DMR_DT_DATA_HEADER, DMR_DT_RATE_12, DMR_DT_IDLE };
    static const uint8_t info[12] = { 0x40, 0x40, 0x40 };

    for (unsigned k = 0; k < sizeof dt / sizeof dt[0]; k++) {
        struct talk c = clear_;

        fresh();
        data(dt[k], info);
        CHECK_EQ(begins, 0);
        header(&c);
        data(dt[k], info);
        voice_part(&c, 0, 6, 0);
        CHECK_EQ(total, 18);
        CHECK_EQ(spk_n, 18);
        CHECK_EQ(any_crypt, 0);
    }
}

/* through the air: our own transmitter, its LC with the privacy bit or
 * without, as discriminator samples; how many */
#define AIR_S 30
static int16_t wave[LINK_TX_PER * LINK_AUDIO_RATE * AIR_S], noisy[LINK_TX_PER * LINK_AUDIO_RATE * AIR_S];
static int sent(int options, int seconds)
{
    int n = 0;

    saved.dmr_id = 1234567;
    dmr_tx_start();
    lc[2] = (uint8_t)options;
    dmr_emb_lc_make(lc, frags);
    seq = 0;
    make_burst();                       /* the first header again, with it */
    for (int i = 0; i < LINK_AUDIO_RATE * seconds; i++) {
        if (i == LINK_AUDIO_RATE * (seconds - 1))
            dmr_tx_stop();
        if (!dmr_tx_sample((int16_t)(i % 40 < 20 ? 4000 : -4000), &wave[n]))
            break;
        n += LINK_TX_PER;
    }
    for (int i = 0; i < n; i++)
        wave[i] = (int16_t)((float)wave[i] * (LINK_DEV_FULL / 32767.0f * LINK_DISC_PER_HZ));
    return n;
}
static void received(const int16_t *x, int from, int n)
{
    fresh();
    for (int i = from; i < n; i += 256)
        dmr_rx_samples(&x[i], n - i < 256 ? n - i : 256);
}

/* received whole, or from any time on */
static void t_air(void)
{
    for (int enc_on = 0; enc_on < 2; enc_on++) {
        int n = sent(enc_on ? 0x40 : 0, 3);

        for (int from = 0; from < n / 2; from += RATE / 25) {   /* 40 ms later each time */
            received(wave, from, n);
            if (enc_on) {
                CHECK_EQ(total, 0);
                CHECK(spk_n == 0 || spk_n == 12);
                CHECK_EQ(flags, DV_F_GROUP | DV_F_CRYPT);
            } else {
                int left = (n - from) / (RATE / 50);    /* 20 ms frames of the wave left */

                CHECK(total >= left - 36);
                CHECK(spk_n >= total);
                CHECK_EQ(any_crypt, 0);
            }
        }
    }
}

/* the same with noise, a 29 s call: the speaker plays what it always did,
 * to the frame (counted with the receiver of f2c184a7, which looked at no
 * privacy bit); the tap gets less of a weak one, and nothing of an encrypted
 * one ever, whatever clear call the receiver knew before */
static uint32_t noise_x;
static int noise(int level)             /* integers only: the same everywhere */
{
    int s = 0;

    for (int i = 0; i < 12; i++) {
        noise_x = noise_x * 1103515245u + 12345u;
        s += (int)(noise_x >> 16 & 0xFFF);
    }
    return (s - 12 * 2048) * level / 41;        /* 12 uniform ones: a deviation of 4096: ~ level * 100 */
}
static void add_noise(int n, int level)
{
    noise_x = 4711;
    for (int i = 0; i < n; i++) {
        int v = wave[i] + noise(level);

        noisy[i] = (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v);
    }
}
static void t_noise(void)
{
    static const struct { int level, before, tap_min; } t[] = {
        { 0, 1458, 1458 }, { 42, 1458, 1458 }, { 48, 1458, 1443 }, { 54, 1392, 0 }, { 60, 1143, 0 },
    };
    int n = sent(0, AIR_S), known;

    for (unsigned k = 0; k < sizeof t / sizeof t[0]; k++) {
        add_noise(n, t[k].level);
        received(noisy, 0, n);
        printf("test_dmr_priv.c: clear, noise %d: speaker %d frames (before %d), hotspot %d\n", t[k].level, spk_n, t[k].before,
               total);
        CHECK_EQ(spk_n, t[k].before);
        CHECK(total >= t[k].tap_min && total <= spk_n);
        CHECK_EQ(any_crypt, 0);
        known = total;                  /* with no speaker at all: the hotspot gets the same */
        dv_voice = 0;
        received(noisy, 0, n);
        dv_voice = vocoder;
        CHECK_EQ(total, known);
        CHECK_EQ(spk_n, 0);
    }
    /* its header not received: nothing to the hotspot before its LC says so (tap() above) */
    add_noise(n, 48);
    received(noisy, RATE / 4, n);
    CHECK(spk_n > 1300);
    CHECK(total < spk_n);
    n = sent(0x40, AIR_S);
    for (unsigned k = 0; k < sizeof t / sizeof t[0]; k++)
        for (int from = 0; from < 2; from++) {
            add_noise(n, t[k].level);
            fresh();
            known = 0;
            if (from) {                 /* a clear call of the same IDs known, this one's header lost */
                dmr_lc_make(slots[0].clear_lc, DMR_FLCO_GROUP, 0, TX_DST, TX_SRC);
                memcpy(slots[1].clear_lc, slots[0].clear_lc, 9);
                slots[0].known = slots[1].known = known = 1;
            }
            for (int i = from ? RATE / 4 : 0; i < n; i += 256)
                dmr_rx_samples(&noisy[i], n - i < 256 ? n - i : 256);
            printf("test_dmr_priv.c: encrypted, noise %d%s: speaker %d frames, hotspot %d\n", t[k].level,
                   known ? ", joined late" : "", spk_n, total);
            CHECK_EQ(total, 0);
        }
}

/* the LC alone: the bit, and what says nothing */
static void t_lc(void)
{
    uint8_t l[9];

    for (int flco = 0; flco < 64; flco++)
        for (int o = 0; o < 256; o++) {
            int says = flco == DMR_FLCO_GROUP || flco == DMR_FLCO_UNIT;

            dmr_lc_make(l, (uint8_t)flco, (uint8_t)o, 91, 1111);
            CHECK_EQ(dmr_lc_privacy(l), !says ? -1 : o & 0x40 ? 1 : 0);
            l[0] |= 0x80;               /* the Protect Flag */
            CHECK_EQ(dmr_lc_privacy(l), -1);
        }
}

/* a known LC with bits wrong is still it: not one more in the row of the
 * options than its code corrects, so never one with the privacy bit */
static void t_like(void)
{
    uint32_t r = 12345;

    for (int n = 0; n < 300; n++) {
        uint8_t l[9], x[9], f[4][4];
        dmr_emb_lc e;

        dmr_lc_make(l, n & 1 ? 3 : 0, (uint8_t)(n & 0x3F), 91 + (uint32_t)n, 3100000 + 7u * (uint32_t)n);
        for (int way = 0; way < 4; way++) {     /* itself; encrypted; another caller; too many errors */
            int wrong = way == 3 ? 21 : 20;

            memcpy(x, l, 9);
            if (way == 1)
                x[2] |= DMR_OPT_PRIVACY;
            if (way == 2)
                x[7] ^= 0xFF, x[8] ^= 0x5A;
            dmr_emb_lc_make(x, f);
            for (int e1 = 0; e1 < 17; e1++)     /* 16: none in the options' row */
                for (int e2 = e1; e2 < (way == 1 ? 17 : e1 + 1); e2++) {
                    int left = way ? 0 : wrong - 1;

                    memcpy(e.bits, f, 16);
                    if (e1 < 16)
                        e.bits[e1] ^= 0x40;
                    if (e2 < 16 && e2 != e1)
                        e.bits[e2] ^= 0x40;
                    for (int k = (int)(r >> 16 & 63); (left || way == 3) && k < 128; k += 5)
                        if (k % 8 != 1 && (way == 3 ? left < 20 : left > 0)) {
                            e.bits[k >> 3] ^= (uint8_t)(0x80 >> (k & 7));
                            left += way == 3 ? 1 : -1;
                        }
                    r = r * 1103515245u + 12345u;
                    if (way == 3 && left < 20)
                        continue;
                    CHECK_EQ(dmr_emb_lc_like(&e, l), way == 0 || (way == 3 && e1 == 16 && left <= 20));
                }
        }
    }
}

/* a repeater on the air: its colour code and each timeslot's use, for the
 * DMR page (dmr.h). Heard whatever the receive filters are; a radio's own
 * syncs are none */
static uint32_t cach_of(int slot2)
{
    uint8_t at, tc, lcss;

    for (uint32_t c = 0; c < 1u << 24; c++)
        if (dmr_tact(c, &at, &tc, &lcss) && tc == slot2)
            return c;
    CHECK(0);
    return 0;
}

static void rpt_air(const uint8_t *b, int sync, uint32_t cach)
{
    dmr_burst_t x;

    memset(&x, 0, sizeof x);
    memcpy(x.bits, b, sizeof x.bits);
    x.sync = sync;
    x.cach = cach;
    on_burst(0, &x);
}

static void t_repeater(void)
{
    static const uint8_t none[12], quiet[3][9];
    const uint32_t cach[2] = { cach_of(0), cach_of(1) };
    struct talk a = clear_;
    uint8_t idle[DMR_BURST_BYTES], head[DMR_BURST_BYTES], v[DMR_BURST_BYTES], csbk[DMR_BURST_BYTES], lc9[9], full[12];
    const struct dv_filter was = dv_filter;

    fresh();
    memset(&dmr_stats, 0, sizeof dmr_stats);
    lc_of(&a, lc9);
    dmr_full_lc_make(lc9, DMR_MASK_VOICE_LC_HEADER, full);
    dmr_burst_data(idle, none, 7, DMR_DT_IDLE, DMR_SYNC_BS_DATA);
    dmr_burst_data(csbk, none, 7, DMR_DT_CSBK, DMR_SYNC_BS_DATA);
    dmr_burst_data(head, full, 7, DMR_DT_VOICE_LC_HEADER, DMR_SYNC_BS_DATA);
    dmr_burst_voice_sync(v, quiet, DMR_SYNC_BS_VOICE);
    CHECK_EQ(dmr_stats.rpt_cc1, 0);
    dv_filter.dmr_cc = 1;                       /* not its colour code, one slot only: heard all the same */
    dv_filter.dmr_ts = 1;
    rpt_air(idle, DMR_SYNC_BS_DATA, cach[0]);
    CHECK_EQ(dmr_stats.rpt_bursts, 1);
    CHECK_EQ(dmr_stats.rpt_cc1, 8);
    CHECK_EQ(dmr_stats.rpt_use[0], DMR_RPT_FREE);
    CHECK_EQ(dmr_stats.rpt_use[1], DMR_RPT_UNKNOWN);
    rpt_air(head, DMR_SYNC_BS_DATA, cach[1]);
    CHECK_EQ(dmr_stats.rpt_use[0], DMR_RPT_FREE);
    CHECK_EQ(dmr_stats.rpt_use[1], DMR_RPT_USED);
    rpt_air(v, DMR_SYNC_BS_VOICE, cach[0]);
    CHECK_EQ(dmr_stats.rpt_use[0], DMR_RPT_USED);
    rpt_air(csbk, DMR_SYNC_BS_DATA, cach[1]);   /* a control block: no call begun, none ended */
    CHECK_EQ(dmr_stats.rpt_use[1], DMR_RPT_USED);
    dmr_full_lc_make(lc9, DMR_MASK_TERMINATOR_LC, full);
    dmr_burst_data(head, full, 7, DMR_DT_TERMINATOR_LC, DMR_SYNC_BS_DATA);
    rpt_air(head, DMR_SYNC_BS_DATA, cach[0]);
    CHECK_EQ(dmr_stats.rpt_use[0], DMR_RPT_FREE);
    CHECK_EQ(dmr_stats.direct_bursts, 0);
    CHECK_EQ(dmr_stats.rpt_bursts, 5);
    /* radios: direct mode's syncs and a mobile's */
    rpt_air(idle, DMR_SYNC_MS_DATA, 0);
    rpt_air(v, DMR_SYNC_TS2_VOICE, 0);
    rpt_air(v, DMR_SYNC_NONE, 0);
    CHECK_EQ(dmr_stats.direct_bursts, 2);
    CHECK_EQ(dmr_stats.rpt_bursts, 5);
    dv_filter = was;
    fresh();
}

/* what the call alert is told of beside the call shown: dv_call_paged() */
static int paged(uint32_t *src, uint32_t *dst, int *fl)
{
    struct dv_page p;
    int n = 0;

    while (dv_call_paged(&p)) {
        CHECK_EQ(p.mode, DV_MODE_DMR);
        *src = p.src;
        *dst = p.dst;
        *fl = p.flags;
        n++;
    }
    return n;
}

static void t_page(void)
{
    struct talk a = clear_, b = clear_;
    uint8_t req[10] = { 0x84, 0, 0, 0, 0, 0x12, 0x34, 0, 0x56, 0x78 }, info[12];
    uint32_t src = 0, dst = 0;
    int fl = 0;

    /* the presence check: told of, no call begun, nothing played or shown */
    fresh();
    while (paged(&src, &dst, &fl))
        ;
    dmr_crc_ccitt_make(req, DMR_MASK_CSBK, info);
    data(DMR_DT_CSBK, info);
    CHECK_EQ(paged(&src, &dst, &fl), 1);
    CHECK_EQ(dst, 0x1234);
    CHECK_EQ(src, 0x5678);
    CHECK_EQ(fl, 0);
    CHECK_EQ(begins, 0);
    CHECK_EQ(spk_n, 0);
    info[6] ^= 1;                       /* its CRC wrong */
    data(DMR_DT_CSBK, info);
    CHECK_EQ(paged(&src, &dst, &fl), 0);
    for (int k = 0; k < 4; k++) {       /* another opcode, a maker's own, protected, not the last block */
        uint8_t q[10];

        memcpy(q, req, sizeof q);
        if (k == 1)
            q[1] = 0x10;
        else
            q[0] = k == 0 ? 0x85 : k == 2 ? 0xC4 : 0x04;
        dmr_crc_ccitt_make(q, DMR_MASK_CSBK, info);
        data(DMR_DT_CSBK, info);
        CHECK_EQ(paged(&src, &dst, &fl), 0);
    }
    /* a private call that is played: the call display's, not here */
    fresh();
    a.flco = DMR_FLCO_UNIT;
    a.dst = 4321;
    header(&a);
    voice_part(&a, 0, 12, 0);
    CHECK_EQ(ids_dst, 4321);
    CHECK_EQ(paged(&src, &dst, &fl), 0);
    terminator(&a);
    /* the same with a talk group filter: not played, told of */
    fresh();
    dv_filter.dmr_tg = 91;
    a.i = 0;
    header(&a);
    voice_part(&a, 0, 12, 0);
    dv_filter.dmr_tg = 0;
    CHECK_EQ(begins, 0);
    CHECK(paged(&src, &dst, &fl) >= 1);
    CHECK_EQ(dst, 4321);
    CHECK_EQ(src, a.src);
    /* on the timeslot that is not played */
    fresh();
    header(&b);
    slot = 1;
    a.i = 0;
    header(&a);
    slot = 0;
    CHECK_EQ(ids_dst, b.dst);
    CHECK_EQ(paged(&src, &dst, &fl), 1);
    CHECK_EQ(dst, 4321);
    /* ... and a group call there: nobody's page */
    fresh();
    header(&b);
    slot = 1;
    b.dst = 92;
    header(&b);
    slot = 0;
    CHECK_EQ(paged(&src, &dst, &fl), 0);
    /* the ring full: the rest dropped, nothing written past it */
    for (int k = 0; k < 40; k++)
        dv_call_page(DV_MODE_DMR, 0, (uint32_t)k, 1);
    CHECK_EQ(paged(&src, &dst, &fl), 8);
    CHECK_EQ(src, 7);
}

int main(void)
{
#ifndef OLD
    t_lc();
    t_like();
#endif
    dv_voice = vocoder;
    dv_call_tap = tap;
    t_clear();
    t_encrypted();
    t_late();
    t_after();
    t_changes();
    t_adjoining();
    t_alias();
    t_pi();
    t_pi_weak();
    t_suspect();
    t_own();
    t_end();
    t_both();
    t_data();
    t_air();
    t_noise();
    t_repeater();
    t_page();
    return check_done("test_dmr_priv");
}
