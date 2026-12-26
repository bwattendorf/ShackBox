/* Encrypted DMR calls in the radio's own receiver (modes/dmr.c): never a
 * frame of one to the vocoder or to the hotspot's tap, whatever is lost of
 * it; a clear one is heard, from its header at once, joined late from the
 * first burst received once its own data say it is clear. The bursts are
 * made with our own layer 2 and given to the receiver as its demodulator
 * does; one call goes through the transmitter and the demodulator too. */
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
static void tap(int type, int a, uint32_t src, uint32_t dst, const uint8_t *d, int n)
{
    (void)d; (void)n;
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
    }
}

/* the vocoder: a frame's first byte says whose it is, 0xEE an encrypted call's */
#define CLEAR 0x11
#define CLEAR2 0x22
#define ENC 0xEE
static int heard[256], total, last_i, order_bad, most;
static int this_burst;
static void vocoder(int codec, const uint8_t *b, int n)
{
    CHECK_EQ(codec, 1);
    CHECK_EQ(n, 9);
    heard[b[0]]++;
    total++;
    if (heard[b[0]] > 1 && b[1] != (uint8_t)(last_i + 1))
        order_bad++;
    last_i = b[1];
    if (++this_burst > most)
        most = this_burst;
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
/* a TDMA frame, 60 ms: @b on the timeslot, nothing on the other */
static void frame(const uint8_t *b, int sync)
{
    if (slot)
        air(0, DMR_SYNC_NONE);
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
static void pi_header(void)
{
    static const uint8_t alg[10] = { 0x21, 0x10, 0x01, 1, 2, 3, 4, 0, 0, 91 };
    uint8_t out[12];

    dmr_crc_ccitt_make(alg, 0x6969, out);
    data(DMR_DT_PI_HEADER, out);
}
static void silence_(int frames)
{
    for (int i = 0; i < frames; i++)
        frame(0, DMR_SYNC_NONE);
}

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
        voice_part(&t, 1, 18, 0);
        terminator(&t);
        CHECK_EQ(heard[CLEAR], 54);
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
            int want = (30 - lc) * 3 + (bad ? 15 : 12);

            fresh();
            voice_part(&c, from, lc, first + 6 * bad);
            CHECK_EQ(total, 0);         /* not known yet */
            CHECK_EQ(begins, 1);        /* but shown */
            voice_part(&c, lc, 30, 0);
            CHECK(most <= 6);           /* what was held catches up a burst at a time */
            terminator(&c);
            CHECK_EQ(heard[CLEAR], want);
            CHECK_EQ(order_bad, 0);
            CHECK_EQ(flags, DV_F_GROUP);
            fresh();
            voice_part(&e, from, 30, first + 6 * bad);
            terminator(&e);
            CHECK_EQ(total, 0);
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
        CHECK_EQ(ends, 1);
    }
    {
        struct talk a = clear_;

        a.flco = 4;                     /* a talker alias block: no service options in it */
        fresh();
        voice_part(&a, 0, 30, 0);
        CHECK_EQ(total, 0);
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
                    CHECK_EQ(flags, DV_F_GROUP);
                }
                CHECK_EQ(heard[ENC], 0);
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
    CHECK_EQ(total, 30);
    voice_part(&t, 10, 11, 0);          /* the LC is whole: not this burst either */
    CHECK_EQ(total, 30);
    CHECK_EQ(flags, DV_F_GROUP | DV_F_CRYPT);
    voice_part(&t, 11, 30, 0);
    CHECK_EQ(total, 30);
    t.options = 0;                      /* and back: not to this call's end */
    voice_part(&t, 30, 48, 0);
    CHECK_EQ(total, 30);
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
        CHECK_EQ(any_crypt, 0);
    }
}

/* through the air: our own transmitter, its LC with the privacy bit or
 * without, the demodulator, the receiver; joined at any time */
static int16_t wave[LINK_TX_PER * LINK_AUDIO_RATE * 4];
static void t_air(void)
{
    for (int enc_on = 0; enc_on < 2; enc_on++) {
        int n = 0;

        saved.dmr_id = 1234567;
        dmr_tx_start();
        lc[2] = enc_on ? 0x40 : 0;
        dmr_emb_lc_make(lc, frags);
        seq = 0;
        make_burst();                   /* the first header again, with it */
        for (int i = 0; i < LINK_AUDIO_RATE * 4; i++) {
            if (i == LINK_AUDIO_RATE * 2)
                dmr_tx_stop();
            if (!dmr_tx_sample((int16_t)(i % 40 < 20 ? 4000 : -4000), &wave[n]))
                break;
            n += LINK_TX_PER;
        }
        for (int i = 0; i < n; i++)
            wave[i] = (int16_t)((float)wave[i] * (LINK_DEV_FULL / 32767.0f * LINK_DISC_PER_HZ));
        for (int from = 0; from < n / 2; from += RATE / 25) {   /* 40 ms later each time */
            fresh();
            for (int i = from; i < n; i += 256)
                dmr_rx_samples(&wave[i], n - i < 256 ? n - i : 256);
            if (enc_on) {
                CHECK_EQ(total, 0);
                CHECK_EQ(flags, DV_F_GROUP | DV_F_CRYPT);
            } else {
                int left = (n - from) / (RATE / 50);    /* 20 ms frames of the wave left */

                CHECK(total >= left - 36);
                CHECK_EQ(any_crypt, 0);
            }
        }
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
    t_both();
    t_data();
    t_air();
    return check_done("test_dmr_priv");
}
