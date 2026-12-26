/* Encrypted DMR calls from a network (BrandMeister, FreeDMR, DMR+, TGIF: the
 * Homebrew protocol) through the hotspot's receive path (app/hs_net.c), no
 * socket: never a frame of one to the speaker or to the network -> RF
 * hooks, whatever is lost; shown as encrypted. A clear call is heard, from
 * its header with no delay, joined late from its last 360 ms. */
#include <stdio.h>
#include "host.h"
#include "rtos.h"
#include "../app/hs_net.c"
#include "dmr_l2.h"

struct gps_state gps;
int nt_talking(void) { return 0; }
const char *hs_card_dmr_own(const char *host) { (void)host; return 0; }
const char *hs_card_dmr_plain(void) { return 0; }
void log_secret(int slot, const char *t) { (void)slot; (void)t; }

#define CLEAR 0x11
#define ENC   0xEE
static uint32_t now = 1000, first_at;
static int heard[256], total, order_bad, last_i;
static void frame_out(const uint8_t *b)
{
    if (!total)
        first_at = now;
    if (heard[b[0]]++ && b[1] != (uint8_t)(last_i + 1))
        order_bad++;
    last_i = b[1];
    total++;
}
static void speaker(int codec, const uint8_t *b, int n)
{
    CHECK_EQ(codec, 1);
    CHECK_EQ(n, 9);
    frame_out(b);
}
void (*call_rx_frame)(int codec, const uint8_t *b, int n) = speaker;
static uint8_t ids[10];
static int ids_n, alive_n, ended_n;
int call_rx_post(int type, const uint8_t *p, int n)
{
    type &= ~CALL_POST_NET;
    if (type == CI_IDS && n == 10) {
        memcpy(ids, p, 10);
        ids_n++;
    }
    alive_n += type == CI_ALIVE;
    ended_n += type == CI_END;
    return 1;
}
int call_rx_active(void) { return 0; }
static uint32_t ids_src(void) { return (uint32_t)ids[2] << 16 | (uint32_t)ids[3] << 8 | ids[4]; }

/* the network -> RF hooks: @on_air 1 takes the frames, as when keyed */
static int h_begin, h_end, h_cut, h_may, may_ok = 1, on_air, after_cut;
static void hb(const char *call, uint32_t src, uint32_t dst, int priv) { (void)call; (void)src; (void)dst; (void)priv; h_begin++; after_cut = 0; }
static int hf(const uint8_t *f)
{
    if (!on_air)
        return 0;
    CHECK_EQ(h_end, h_begin - 1);
    after_cut += h_cut > 0;
    frame_out(f);
    return 1;
}
static void he(void) { h_end++; }
static void hc(void) { h_cut++; }
static int hm(int link, uint32_t stream, uint32_t t) { (void)link; (void)stream; (void)t; h_may++; return may_ok; }
static const struct hs_net_hooks hooks = { .begin = hb, .frame = hf, .end = he, .cut = hc, .may = hm };

static void run(int ms)
{
    for (int t = 0; t < ms; t += 5) {
        now += 5;
        hs_net_play(now);
    }
}

/* ------------------------------------------------------ the server */
static int lslot = 2;                   /* the link's timeslot */
struct talk {
    int who, options, priv, pi;         /* @pi: a PI header after its LC headers */
    uint32_t dst, src, stream;
    int slot, i;
};
static uint32_t next_stream = 0x1000;
static struct talk clear_call(void)
{
    struct talk t = { CLEAR, 0, 0, 0, 91, 1111, ++next_stream, 2, 0 };

    t.slot = lslot;
    return t;
}
static struct talk enc_call(void)
{
    struct talk t = { ENC, 0x40, 0, 0, 91, 2222, ++next_stream, 2, 0 };

    t.slot = lslot;
    return t;
}

static int gap_ms = 60;                 /* the time a packet takes */
static void send_(const struct talk *t, const uint8_t *burst, int ft, int dt)
{
    uint8_t p[HBP_DMRD_LEN];
    struct hbp_dmrd d;

    memset(&d, 0, sizeof d);
    d.src = t->src;
    d.dst = t->dst;
    d.rptr = 3100001;
    d.slot = (uint8_t)t->slot;
    d.priv = (uint8_t)t->priv;
    d.frame_type = (uint8_t)ft;
    d.dtype = (uint8_t)dt;
    d.stream = t->stream;
    d.burst = burst;
    hs_net_datagram(p, hbp_dmrd(p, &d), now);
    run(gap_ms);
}
static void data(const struct talk *t, int dt, const uint8_t info[12])
{
    uint8_t b[DMR_BURST_BYTES];

    dmr_burst_data(b, info, 1, (uint8_t)dt, DMR_SYNC_BS_DATA);
    send_(t, b, HBP_FT_DATA_SYNC, dt);
}
static void lc_burst(const struct talk *t, int dt)
{
    uint8_t l[9], full[12];

    dmr_lc_make(l, t->priv ? DMR_FLCO_UNIT : DMR_FLCO_GROUP, (uint8_t)t->options, t->dst, t->src);
    dmr_full_lc_make(l, dt == DMR_DT_TERMINATOR_LC ? DMR_MASK_TERMINATOR_LC : DMR_MASK_VOICE_LC_HEADER, full);
    data(t, dt, full);
}
static void header(const struct talk *t) { lc_burst(t, DMR_DT_VOICE_LC_HEADER); }
static void terminator(const struct talk *t) { lc_burst(t, DMR_DT_TERMINATOR_LC); }
static void pi_header(const struct talk *t)
{
    static const uint8_t alg[10] = { 0x21, 0x10, 0x01, 1, 2, 3, 4, 0, 0, 91 };
    uint8_t out[12];

    dmr_crc_ccitt_make(alg, 0x6969, out);
    data(t, DMR_DT_PI_HEADER, out);
}
/* voice burst @v; its embedded LC @readable or not */
static void voice1(struct talk *t, int v, int readable)
{
    static const uint8_t lcss[6] = { 0, DMR_LCSS_FIRST, DMR_LCSS_CONT, DMR_LCSS_CONT, DMR_LCSS_LAST, DMR_LCSS_SINGLE };
    uint8_t f[3][9], l[9], frag[4][4], none[4] = { 0 }, b[DMR_BURST_BYTES];

    for (int k = 0; k < 3; k++, t->i++) {
        memset(f[k], 0x5A, 9);
        f[k][0] = (uint8_t)t->who;
        f[k][1] = (uint8_t)t->i;
    }
    dmr_lc_make(l, t->priv ? DMR_FLCO_UNIT : DMR_FLCO_GROUP, (uint8_t)t->options, t->dst, t->src);
    dmr_emb_lc_make(l, frag);
    if (!readable)
        for (int k = 0; k < 4; k++)
            frag[k][0] ^= 0xFF, frag[k][2] ^= 0x3C;
    if (!v)
        dmr_burst_voice_sync(b, (const uint8_t(*)[9])f, DMR_SYNC_BS_VOICE);
    else
        dmr_burst_voice_emb(b, (const uint8_t(*)[9])f, 1, 0, lcss[v], v < 5 ? frag[v - 1] : none);
    send_(t, b, v ? HBP_FT_VOICE : HBP_FT_VOICE_SYNC, v);
}
static void voice_(struct talk *t, int from, int to, int unreadable_to)
{
    for (int i = from; i < to; i++)
        voice1(t, i % 6, i >= unreadable_to);
}

static void zero(void)
{
    memset(heard, 0, sizeof heard);
    memset(ids, 0, sizeof ids);
    total = order_bad = ids_n = alive_n = ended_n = h_begin = h_end = h_cut = h_may = after_cut = 0;
}
/* the channel quiet, everything counted from 0 */
static void fresh(void)
{
    run(3000);
    CHECK_EQ(c.on, 0);
    CHECK_EQ(c.posting, 0);
    CHECK_EQ(h_end, h_begin);
    zero();
}
#define CHECK_SILENT() do { CHECK_EQ(total, 0); CHECK_EQ(h_begin, 0); } while (0)

/* ------------------------------------------------------ the calls */
static void t_clear(void)
{
    for (int k = 0; k < 16; k++) {
        struct talk t;
        uint32_t t0;

        lslot = k & 1 ? 1 : 2;
        nm->k[0].slot = (uint8_t)lslot;
        on_air = k >> 3 & 1;
        t = clear_call();
        t.priv = k >> 1 & 1;
        t.options = k & 4 ? 0xBF : 0;
        fresh();
        header(&t);
        header(&t);
        t0 = now;
        voice_(&t, 0, 18, 0);
        CHECK_EQ(first_at - t0, 65);    /* its second burst, as the jitter buffer always waits: nothing more */
        terminator(&t);
        run(500);
        CHECK_EQ(heard[CLEAR], 54);
        CHECK_EQ(order_bad, 0);
        CHECK_EQ(ids[1], t.priv ? 0 : CALL_GROUP);
        CHECK_EQ(ids_src(), 1111);
        CHECK_EQ(h_begin, 1);
        CHECK_EQ(h_end, 1);
        CHECK_EQ(h_cut, 0);
        CHECK_EQ(ended_n, 1);
    }
    lslot = nm->k[0].slot = 2;
    on_air = 0;
}

/* encrypted by its header, by a PI header alone, joined late, or all */
static void t_encrypted(void)
{
    for (int k = 0; k < 16; k++) {
        struct talk t = enc_call();
        int how = k & 3;

        t.priv = k >> 2 & 1;
        on_air = k >> 3 & 1;
        if (how == 1)
            t.options = 0;
        fresh();
        if (how != 2)
            header(&t);
        if (how & 1)
            pi_header(&t);
        voice_(&t, 0, 20, 0);
        CHECK_SILENT();
        CHECK_EQ(h_may, 0);             /* it asks for nothing, holds up nobody */
        CHECK_EQ(hs_net_call_voice(0), 0);
        CHECK_EQ(ids[1], (t.priv ? 0 : CALL_GROUP) | CALL_CRYPT);
        CHECK_EQ(ids_src(), 2222);
        terminator(&t);
        run(50);
        CHECK_EQ(ended_n, 1);
        CHECK_SILENT();
        run(2500);
        CHECK_SILENT();
        CHECK_EQ(ended_n, 1);
    }
    on_air = 0;
}

static void t_late(void)
{
    for (int from = 0; from < 6; from++)
        for (int bad = 0; bad < 3; bad++) {
            struct talk a = clear_call(), e = enc_call();
            /* the burst that ends the first whole embedded LC, and how many are held then */
            int lc = (from <= 1 ? 4 : 10) + 6 * bad, held = lc - from < 5 ? lc - from : 5;

            fresh();
            voice_(&a, from, lc, 6 * bad + (from <= 1 ? 0 : 6));
            CHECK_EQ(total, 0);
            CHECK_EQ(h_begin, 0);
            CHECK_EQ(alive_n > 0, lc - from >= 12);     /* shown, if that is long */
            voice_(&a, lc, 24, 0);
            terminator(&a);
            run(800);
            CHECK_EQ(heard[CLEAR], (24 - lc + held) * 3);
            CHECK_EQ(order_bad, 0);
            CHECK_EQ(h_begin, 1);
            CHECK_EQ(h_end, 1);
            CHECK_EQ(ids[1], CALL_GROUP);
            fresh();
            voice_(&e, from, 24, 6 * bad + (from <= 1 ? 0 : 6));
            terminator(&e);
            run(800);
            CHECK_SILENT();
            CHECK_EQ(ids[1], CALL_GROUP | CALL_CRYPT);
        }
    /* no word of it at all: shown, silent, whether it ends or stops */
    for (int k = 0; k < 2; k++)
        for (int n = 1; n < 30; n += 4) {
            struct talk a = clear_call();

            fresh();
            voice_(&a, 0, n, 99);
            if (k)
                terminator(&a);
            run(2500);
            CHECK_SILENT();
            CHECK_EQ(alive_n > 0, k || n >= 12);
            CHECK_EQ(ended_n, k || n >= 12);
            if (alive_n)
                CHECK_EQ(ids_src(), 1111);
        }
}

/* clear, its end lost, then encrypted; and the other way: at every place,
 * the headers seen or not; a new stream, or the same one again */
static void t_after(void)
{
    enum { NEW_STREAM, NO_STREAM, SAME_STREAM, SAME_CALLER, WAYS };

    for (int way = 0; way < WAYS; way++)
        for (int stop = 1; stop <= 12; stop++)
            for (int pause = 0; pause <= 900; pause += pause ? 300 : 120)
                for (int h = 0; h < 2; h++) {
                    struct talk a = clear_call(), e = enc_call();

                    on_air = stop & 1;
                    if (way == NO_STREAM)
                        a.stream = e.stream = 0;
                    if (way >= SAME_STREAM)
                        e.stream = a.stream;
                    if (way == SAME_CALLER) {
                        e.src = a.src;
                        if (pause < 200 && !h)
                            continue;   /* nothing at all tells them apart until burst C: t_same */
                    }
                    fresh();
                    header(&a);
                    voice_(&a, 0, stop, 0);
                    run(pause);
                    if (h)
                        header(&e);
                    voice_(&e, 0, 20, 0);
                    terminator(&e);
                    run(1500);
                    CHECK_EQ(heard[ENC], 0);
                    CHECK_EQ(h_begin, 1);
                    if (way == NEW_STREAM && pause < 900) {
                        CHECK(heard[CLEAR] == stop * 3);
                        CHECK_EQ(order_bad, 0);
                    }
                    /* the other way: the clear one is heard */
                    a = clear_call();
                    e = enc_call();
                    if (way == NO_STREAM)
                        a.stream = e.stream = 0;
                    if (way >= SAME_STREAM)
                        e.stream = a.stream;
                    if (way == SAME_CALLER)
                        e.src = a.src;
                    fresh();
                    header(&e);
                    voice_(&e, 0, stop, 0);
                    run(pause);
                    if (h)
                        header(&a);
                    voice_(&a, 0, 20, 0);
                    terminator(&a);
                    run(1500);
                    CHECK_EQ(heard[ENC], 0);
                    if (way != SAME_CALLER)
                        CHECK_EQ(heard[CLEAR], 60);
                    else if (h && pause + 60 >= 200)
                        CHECK_EQ(heard[CLEAR], 60);
                }
    on_air = 0;
}

/* the same talker again, in the same stream or with none numbered, encrypted
 * this time, the end and the header between them lost, no pause: the first
 * thing that tells is the second fragment of its embedded LC, in burst C.
 * A and B are out by then, not a frame more. With no stream number a voice
 * burst out of its place, or 200 ms with none, tells it at once: nothing is out */
static void t_same(void)
{
    int seen[2] = { 0 };

    for (int none = 0; none < 2; none++)
        for (int stop = 1; stop <= 12; stop++)
            for (int at = 0; at < 6; at++)
                for (int pause = 0; pause <= 360; pause += pause < 120 ? 60 : 120) {
                    struct talk a = clear_call(), e = enc_call();
                    int same_place = (stop + 5) % 6 + 1 == (at ? at : 6);
                    int most = at ? 12 : 6;

                    if (none && (!same_place || pause >= 240))
                        most = 0;       /* out of its place, or 200 ms with no packet */

                    e.src = a.src;
                    if (none)
                        a.stream = 0;
                    e.stream = a.stream;
                    on_air = stop & 1;
                    fresh();
                    header(&a);
                    voice_(&a, 0, stop, 0);
                    run(pause);
                    voice_(&e, at, at + 20, 0);
                    CHECK_EQ(ids[1], CALL_GROUP | CALL_CRYPT);
                    terminator(&e);
                    run(1500);
                    CHECK(heard[ENC] <= most);
                    if (heard[ENC] > seen[none])
                        seen[none] = heard[ENC];
                    CHECK(heard[CLEAR] >= (none ? stop * 3 - 9 : stop * 3));
                }
    /* with no stream number and 200 ms with no packet, nor when its LC's
     * place holds nothing of use: that is no word of its being clear */
    for (int stop = 1; stop <= 12; stop++)
        for (int pause = 180; pause <= 1200; pause += 60) {
            struct talk a = clear_call(), e = enc_call();

            e.src = a.src;
            a.stream = e.stream = 0;
            on_air = stop & 1;
            fresh();
            header(&a);
            voice_(&a, 0, stop, 0);
            run(pause);
            voice_(&e, stop % 6, stop % 6 + 20, 99);
            run(1500);
            CHECK_EQ(heard[ENC], 0);
        }
    printf("the same talker encrypted at once after a clear call, no end, no header: %d frames of it heard at most, %d with no stream number\n",
           seen[0], seen[1]);
    on_air = 0;
}

/* ... and then not the end of that call but of a clear one, its headers lost
 * too: it does not make clear what looked encrypted, however much of it came,
 * its LC never whole */
static void t_suspect(void)
{
    for (int none = 0; none < 2; none++)
        for (int n = 3; n <= 24; n++) {
            struct talk a = clear_call(), e = enc_call();

            e.src = a.src;
            if (none)
                a.stream = 0;
            e.stream = a.stream;
            on_air = n & 1;
            fresh();
            header(&a);
            voice_(&a, 0, 6, 0);
            for (int i = 0; i < n; i++)
                if (i % 6 == 4) {
                    e.i += 3;
                    if (none)
                        voice1(&e, 4, 0);       /* its place, not its LC */
                    else
                        run(60);
                } else {
                    voice1(&e, i % 6, 1);
                }
            terminator(&a);
            run(1500);
            CHECK(heard[ENC] <= 6);
            CHECK_EQ(heard[CLEAR], 18);
        }
    on_air = 0;
}

/* a numbered stream that only stalls loses nothing, whatever its server puts
 * into the embedded LC (nothing of use, a talker alias), and one with no
 * stall is not held for that; encrypted after the stall: still nothing */
static void alias(struct talk *t, int from, int to)
{
    static const uint8_t lcss[6] = { 0, DMR_LCSS_FIRST, DMR_LCSS_CONT, DMR_LCSS_CONT, DMR_LCSS_LAST, DMR_LCSS_SINGLE };

    for (int i = from; i < to; i++) {
        uint8_t f[3][9], l[9] = { (uint8_t)(4 + i / 6 % 4), 0, 0x4E, 0x30, 0x43, 0x41, 0x4C, 0x4C, 0x20 }, frag[4][4],
            none[4] = { 0 }, b[DMR_BURST_BYTES];

        for (int k = 0; k < 3; k++, t->i++) {
            memset(f[k], 0x5A, 9);
            f[k][0] = (uint8_t)t->who;
            f[k][1] = (uint8_t)t->i;
        }
        dmr_emb_lc_make(l, frag);
        if (i % 6)
            dmr_burst_voice_emb(b, (const uint8_t(*)[9])f, 1, 0, lcss[i % 6], i % 6 < 5 ? frag[i % 6 - 1] : none);
        else
            dmr_burst_voice_sync(b, (const uint8_t(*)[9])f, DMR_SYNC_BS_VOICE);
        send_(t, b, i % 6 ? HBP_FT_VOICE : HBP_FT_VOICE_SYNC, i % 6);
    }
}
static void t_stall(void)
{
    for (int kind = 0; kind < 3; kind++)        /* its LC; nothing of use; an alias */
        for (int stop = 1; stop <= 12; stop++)
            for (int ms = 0; ms <= 480; ms += ms ? 60 : 240)
                for (int end = 1; end < 14; end += 4) {
                    struct talk a = clear_call();

                    fresh();
                    header(&a);
                    for (int part = 0; part < 2; part++) {
                        int from = part ? stop : 0, to = part ? stop + end : stop;

                        if (kind == 2)
                            alias(&a, from, to);
                        else
                            voice_(&a, from, to, kind ? 99 : 0);
                        if (!part)
                            run(ms);
                    }
                    terminator(&a);
                    run(1500);
                    CHECK_EQ(heard[CLEAR], (stop + end) * 3);
                    CHECK_EQ(order_bad, 0);
                    CHECK_EQ(h_begin, 1);
                }
}

/* the answer changes in the middle: nothing more of it, the sending ended
 * through the hooks as P25's; never back to clear */
static void t_changes(void)
{
    for (on_air = 0; on_air < 2; on_air++) {
        struct talk t = clear_call();
        int n;

        fresh();
        header(&t);
        voice_(&t, 0, 6, 0);
        t.options = 0x40;
        voice_(&t, 6, 10, 0);
        n = total;
        CHECK(n > 18 && n <= 30);
        voice_(&t, 10, 11, 0);
        CHECK_EQ(total, n);
        CHECK_EQ(h_cut, 1);
        CHECK_EQ(h_end, 1);
        CHECK_EQ(ids[1], CALL_GROUP | CALL_CRYPT);
        t.options = 0;
        voice_(&t, 11, 40, 0);
        CHECK_EQ(total, n);
        terminator(&t);
        run(200);
        CHECK_EQ(ended_n, 1);
        CHECK_EQ(after_cut, 0);
        /* by a PI header; by the terminator, its voice still in the buffer */
        for (int k = 0; k < 2; k++) {
            t = clear_call();
            fresh();
            header(&t);
            voice_(&t, 0, 6, 0);
            n = total;
            t.options = 0x40;
            if (k)
                terminator(&t);
            else
                pi_header(&t);
            CHECK(total <= n);
            voice_(&t, 0, k ? 0 : 6, 0);
            run(1500);
            CHECK_EQ(total, n);
            CHECK_EQ(h_begin, 1);
            CHECK_EQ(h_end, 1);
        }
        /* a PI header between the call's header and its voice: it never began */
        t = clear_call();
        fresh();
        header(&t);
        CHECK_EQ(h_begin, 0);
        pi_header(&t);
        voice_(&t, 0, 12, 0);
        CHECK_SILENT();
        CHECK_EQ(ids[1], CALL_GROUP | CALL_CRYPT);
    }
    on_air = 0;
}

/* two streams at once, packet by packet: the clear one is heard, whichever
 * came first; two encrypted: one stays shown. The other timeslot's: nothing */
static void t_two(void)
{
    for (int k = 0; k < 4; k++) {
        struct talk a = clear_call(), e = enc_call();

        fresh();
        gap_ms = 30;
        if (k & 1)
            header(&a), header(&e);
        else
            header(&e), header(&a);
        for (int i = 0; i < 24; i++) {
            voice1(&e, i % 6, 1);
            voice1(&a, i % 6, 1);
        }
        terminator(&a);
        run(600);
        CHECK_EQ(heard[ENC], 0);
        CHECK_EQ(heard[CLEAR], 72);
        CHECK_EQ(h_begin, 1);
    }
    {
        struct talk a = enc_call(), b = enc_call(), other = enc_call(), c1 = clear_call(), c2 = clear_call();

        b.src = 3333;
        fresh();
        for (int i = 0; i < 24; i++) {
            voice1(&a, i % 6, 1);
            voice1(&b, i % 6, 1);
        }
        CHECK_SILENT();
        CHECK(ids_n <= 1);
        CHECK(ended_n == 0);
        fresh();                        /* both joined late: the second waits for the first one's word */
        gap_ms = 30;
        a = enc_call();
        for (int i = 0; i < 24; i++) {
            voice1(&a, i % 6, 1);
            voice1(&c2, i % 6, 1);
        }
        terminator(&c2);
        run(800);
        CHECK_EQ(heard[ENC], 0);
        CHECK_EQ(heard[CLEAR], (24 - 10 + 5) * 3);
        gap_ms = 60;
        fresh();
        other.slot = 1;
        gap_ms = 30;
        header(&other);
        header(&c1);
        for (int i = 0; i < 12; i++) {
            voice1(&other, i % 6, 1);
            voice1(&c1, i % 6, 1);
        }
        terminator(&c1);
        run(600);
        CHECK_EQ(heard[CLEAR], 36);
        CHECK_EQ(heard[ENC], 0);
        CHECK_EQ(ids[1], CALL_GROUP);
    }
    gap_ms = 60;
}

/* not voice: no call, and nothing to one; a packet late or lost: heard on */
static void t_others(void)
{
    static const int dt[] = { DMR_DT_CSBK, DMR_DT_DATA_HEADER, DMR_DT_RATE_12, DMR_DT_IDLE };
    static const uint8_t info[12] = { 0x40, 0x40, 0x40 };

    for (unsigned k = 0; k < sizeof dt / sizeof dt[0]; k++) {
        struct talk a = clear_call();

        fresh();
        data(&a, dt[k], info);
        data(&a, dt[k], info);
        CHECK_SILENT();
        CHECK_EQ(alive_n, 0);
        header(&a);
        data(&a, dt[k], info);
        voice_(&a, 0, 12, 0);
        terminator(&a);
        run(500);
        CHECK_EQ(heard[CLEAR], 36);
        CHECK_EQ(ids[1], CALL_GROUP);
    }
    /* a stream with its number: one packet lost costs that one alone */
    for (int lost = 1; lost < 17; lost++) {
        struct talk a = clear_call();

        fresh();
        header(&a);
        voice_(&a, 0, lost, 0);
        run(60);
        a.i += 3;
        voice_(&a, lost + 1, 18, 0);
        terminator(&a);
        run(800);
        CHECK_EQ(heard[CLEAR], 51);
    }
    /* turned away: nothing of it, now or when the channel is free again but
       what comes then */
    {
        struct talk a = clear_call();

        fresh();
        may_ok = 0;
        header(&a);
        voice_(&a, 0, 12, 0);
        CHECK(h_may > 0);
        CHECK_SILENT();
        may_ok = 1;
        voice_(&a, 12, 18, 0);
        terminator(&a);
        run(500);
        CHECK_EQ(heard[CLEAR], 18);
    }
}

/* calls of both kinds at random, one after another, packets lost at random:
 * not one encrypted frame, ever */
static uint32_t rnd_x = 777;
static uint32_t rnd(uint32_t n) { rnd_x = rnd_x * 1103515245u + 12345u; return (rnd_x >> 16) % n; }
static void t_random(void)
{
    int calls[2] = { 0 };

    fresh();
    for (int k = 0; k < 1500; k++) {
        int e = (int)rnd(2), loss = (int)rnd(40), from = rnd(3) ? 0 : (int)rnd(12), n = from + 1 + (int)rnd(30);
        struct talk t = e ? enc_call() : clear_call();

        t.src += rnd(3);
        if (!rnd(4))
            t.stream = 0;
        on_air = (int)rnd(2);
        calls[e]++;
        if (!from && rnd(100) >= (uint32_t)loss)
            header(&t);
        for (int i = from; i < n; i++)
            if (rnd(100) >= (uint32_t)loss)
                voice1(&t, i % 6, 1);
            else
                run(60);
        if (rnd(100) >= (uint32_t)loss && rnd(2))
            terminator(&t);
        if (e)
            CHECK_EQ(heard[ENC], 0);
        run((int)rnd(5) * 100);
    }
    CHECK_EQ(heard[ENC], 0);
    CHECK(heard[CLEAR] > 5000);
    printf("%d clear and %d encrypted calls at random, packets lost: %d clear frames heard, 0 of the others\n", calls[0],
           calls[1], heard[CLEAR]);
    on_air = 0;
    fresh();
}

int main(void)
{
    CHECK_EQ(hs_net_init(), 0);
    hs_net_hooks = &hooks;
    nm->k[0].net = HSN_DMR;
    nm->k[0].slot = 2;
    nm->k[0].hb.state = HBL_LINKED;
    nm->k[0].hb.id = 3100001;
    t_clear();
    t_encrypted();
    t_late();
    t_after();
    t_same();
    t_suspect();
    t_stall();
    t_changes();
    t_two();
    t_others();
    t_random();
    return check_done("test_dmr_net");
}
