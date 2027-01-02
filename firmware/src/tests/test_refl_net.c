/* P25 and NXDN reflectors through the hotspot's receive path (app/hs_net.c)
 * with the library's own parsers, no socket: the frames the speaker gets,
 * who is shown, the network -> RF hooks, encrypted and broken calls, and
 * NXDN with no voice until a layout is known. */
#include <stdio.h>
#include "host.h"
#include "rtos.h"
#include "imbe.h"
#include "../app/hs_net.c"
#include "../app/hs_relay.h"
#include "tx_guard.h"
#include "../app/hs_air.h"
#include "../app/hs_xcode.h"

#ifdef HSN_NO_LIB
int main(void)
{
    printf("test_refl_net: skipped (no shackbox-modes PC build)\n");
    CHECK(1);
    return check_done("test_refl_net");
}
#else

struct gps_state gps;
int nt_talking(void) { return 0; }
const char *hs_card_dmr_own(const char *host) { (void)host; return 0; }
const char *hs_card_dmr_plain(void) { return 0; }
void log_secret(int slot, const char *t) { (void)slot; (void)t; }

static uint32_t now = 1000;
static int spk_n, spk_codec, spk_len;
static uint8_t spk[400][18];
static void speaker(int codec, const uint8_t *b, int n)
{
    spk_codec = codec;
    spk_len = n;
    if (spk_n < 400 && n <= 18)
        memcpy(spk[spk_n], b, (unsigned)n);
    spk_n++;
}
void (*call_rx_frame)(int codec, const uint8_t *b, int n) = speaker;
static uint8_t ids[10];
static int ids_n, ended_n;
int call_rx_post(int type, const uint8_t *p, int n)
{
    CHECK(type & CALL_POST_NET);
    type &= ~CALL_POST_NET;
    if (type == CI_IDS && n == 10) {
        memcpy(ids, p, 10);
        ids_n++;
    }
    ended_n += type == CI_END;
    return 1;
}
int call_rx_active(void) { return 0; }

/* the network -> RF hooks, counted */
static int h_begin, h_frames, h_end, h_take, h_cut;
static uint32_t h_src, h_dst;
static void hb(const char *call, uint32_t src, uint32_t dst, int priv)
{
    (void)call;
    CHECK_EQ(priv, 0);
    h_begin++;
    h_src = src;
    h_dst = dst;
}
static int hf(const uint8_t *f) { (void)f; h_frames++; return h_take; }
static int h_at_end;                    /* the frames the hook had been given at the end */
static void he(void) { h_end++; h_at_end = h_frames; }
static void hc(void) { CHECK_EQ(h_end, h_begin - 1); h_cut++; }     /* before the end */
static const struct hs_net_hooks hooks = { .begin = hb, .frame = hf, .end = he, .cut = hc };

static void zero(void)
{
    spk_n = ids_n = ended_n = h_begin = h_frames = h_end = h_cut = 0;
    memset(ids, 0, sizeof ids);
}

static void run(int ms)
{
    for (int t = 0; t < ms; t += 5) {
        now += 5;
        hs_net_play(now);
    }
}

static uint8_t v_of(int i, int k) { return (uint8_t)(i * 7 + k * 3 + 1); }

/* frames [from, to) of a P25 call by @src to @tg, 20 ms each; @skip a
 * place left out, @svc the service options' encrypted bit, @alg what the
 * algorithm record says (0x80 clear); the two records that tell are lost
 * before frame @lost */
static void p25_said(int from, int to, uint32_t src, uint32_t tg, int svc, int alg, int lost)
{
    uint8_t v[11], p[32];

    for (int i = from; i < to; i++) {
        int n;

        for (int k = 0; k < 11; k++)
            v[k] = v_of(i, k);
        n = sbx_p25_build(i % 18, v, src, tg, p, sizeof p);
        if (i % 18 == 2 && svc)
            p[3] |= 0x40;
        if (i % 18 == 14)
            p[1] = (uint8_t)alg;
        if (i >= lost || (i % 18 != 2 && i % 18 != 14))
            hs_net_datagram(p, n, now);
        run(20);
    }
}

/* ... all encrypted (both records say it) or all clear */
static void p25_part(int from, int to, uint32_t src, uint32_t tg, int crypt)
{
    p25_said(from, to, src, tg, crypt, crypt ? 0xAA : 0x80, 0);
}

static void p25_edge(int what)
{
    uint8_t p[32];
    int n = sbx_p25_build(what, 0, 0, 0, p, sizeof p);

    hs_net_datagram(p, n, now);
}

static void link(int net, int tg)
{
    struct settings s;
    const char *why;
    uint8_t out[HS_NET_OUT_MAX];
    uint32_t at;
    int n;

    memset(&s, 0, sizeof s);
    s.hsx_net = (uint8_t)net;
    s.hsx_tg = (uint16_t)tg;
    hs_net_configure(net, &s, "N0CALL", 1, &why);
    CHECK_EQ(why[0], 0);
    n = hs_net_step(now, 1, out);
    if (hs_net_link(&why, &at) != 2)
        hs_net_datagram(out, n, now);   /* the reflector's answer: the poll back */
    CHECK_EQ(hs_net_link(&why, &at), 2);
}

/* the speaker's frame @i is the P25 frame @want, its error correction put back */
static int is_frame(int i, int want)
{
    uint8_t v[11], f[18];

    for (int k = 0; k < 11; k++)
        v[k] = v_of(want, k);
    hs_imbe_unpack(v, f);
    return !memcmp(spk[i], f, 18);
}

/* a call is played, or sent to RF, only once its algorithm record has said
 * clear (0x80): not on the service options alone, not when nobody said */
static void t_unsaid(void)
{
    static const struct { int from, n, svc, alg, lost, sound, crypt; } t[] = {
        { 3, 11, 1, 0xAA, 0, 0, 0 },    /* joined after the one record, over before the other */
        { 15, 5, 1, 0xAA, 0, 0, 0 },
        { 15, 5, 0, 0x80, 0, 0, 0 },    /* perhaps clear: nobody said it */
        { 0, 10, 0, 0x80, 0, 0, 0 },
        { 0, 14, 0, 0x80, 0, 0, 0 },
        { 0, 15, 0, 0x80, 0, 15, 0 },   /* its algorithm said: the whole of it */
        { 0, 60, 0, 0xAA, 0, 0, 1 },    /* the service options lie */
        { 0, 60, 0, 0x00, 0, 0, 1 },    /* only 0x80 is clear */
        { 0, 60, 0, 0x81, 0, 0, 1 },
        { 0, 60, 1, 0x80, 0, 0, 1 },    /* one of the two says encrypted */
        { 0, 60, 1, 0xAA, 18, 0, 1 },   /* the first superframe's two records lost */
        { 7, 60, 1, 0xAA, 36, 0, 1 },
        { 3, 40, 0, 0x80, 0, 40, 0 },
        { 15, 40, 0, 0x80, 0, 40, 0 },  /* the longest wait: a superframe */
    };
    int start;

    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        zero();
        p25_said(t[i].from, t[i].from + t[i].n, 4242, 10200, t[i].svc, t[i].alg, t[i].lost);
        p25_edge(18);
        run(2500);
        if (spk_n != t[i].sound || h_frames != t[i].sound)
            printf("t_unsaid %u: %d frames to the speaker, %d to the hook, %d wanted\n", i, spk_n, h_frames, t[i].sound);
        CHECK_EQ(spk_n, t[i].sound);
        CHECK_EQ(h_frames, t[i].sound);
        CHECK_EQ(h_begin, t[i].sound > 0);
        CHECK_EQ(h_end, h_begin);
        if (h_end)
            CHECK_EQ(h_at_end, t[i].sound);     /* the end after the last frame, not before */
        CHECK_EQ(ended_n, 1);           /* who is talking: always shown */
        if (t[i].from != 15 || t[i].n > 5)      /* (its talker's name never came) */
            CHECK_EQ(ids[1], CALL_GROUP | (t[i].crypt ? CALL_CRYPT : 0));
        CHECK_EQ(hs_net_active(), 0);
    }
    /* a clear call whose first algorithm record was lost: shown, then heard
       from the next one on, with what was held (a superframe) */
    zero();
    p25_said(0, 60, 4242, 10200, 0, 0x80, 18);
    p25_edge(18);
    run(2500);
    CHECK_EQ(h_begin, 1);
    CHECK_EQ(spk_n, 60 - 33 + 18);
    CHECK(is_frame(0, 15));
    CHECK(is_frame(spk_n - 1, 59));
    /* no frame leaves after it is known to be encrypted, wherever it was */
    for (start = 18; start < 40; start++) {
        int at, n;

        zero();
        p25_said(0, start, 4242, 10200, 0, 0x80, 0);
        CHECK_EQ(h_begin, 1);
        for (at = start; at < start + 40 && L->rg.crypt != 1; at++)
            p25_said(at, at + 1, 4242, 10200, 1, 0xAA, 0);
        CHECK(at <= start + 16);
        n = spk_n;
        CHECK_EQ(h_frames, n);
        CHECK_EQ(h_cut, 1);
        CHECK_EQ(h_end, 1);
        p25_said(at, at + 40, 4242, 10200, 1, 0xAA, 0);
        p25_edge(18);
        run(2500);
        CHECK_EQ(spk_n, n);
        CHECK_EQ(h_frames, n);
    }
    /* a clear talker's end lost, an encrypted one after a pause: what the
       first one said does not count for the second */
    for (int pause = 200; pause <= 900; pause += 100) {
        zero();
        p25_said(0, 23, 4242, 10200, 0, 0x80, 0);
        run(pause);
        CHECK_EQ(hs_net_active(), 1);
        CHECK(spk_n == 23 || pause < 400);      /* (the last of them wait in the jitter buffer) */
        p25_said(0, 14, 4343, 10200, 0, 0xAA, 0);
        CHECK_EQ(spk_n, 23);
        p25_said(14, 40, 4343, 10200, 1, 0xAA, 0);
        p25_edge(18);
        run(2500);
        CHECK_EQ(spk_n, 23);
        CHECK_EQ(h_frames, 23);
    }
    /* the same where the first call ended with its superframe, so that the
       second one's first place is just the one expected next: with its start
       record and without, by another talker or the same, whatever its
       service options say */
    for (int len = 18; len <= 54; len += 18)
        for (int pause = 200; pause <= 900; pause += 100)
            for (int k = 0; k < 8; k++) {
                zero();
                p25_said(0, len, 4242, 10200, 0, 0x80, 0);
                run(pause);
                if (k & 1)
                    p25_edge(-1);
                p25_said(0, 40, k & 2 ? 4343 : 4242, 10200, k & 4, 0xAA, 0);
                p25_edge(18);
                run(2500);
                /* the first one's frames and no other's; its last few, not
                   played yet when the second is known, go with it */
                CHECK(spk_n <= len && spk_n >= (pause >= 300 ? len : len - 4));
                for (int i = 0; i < spk_n; i++)
                    CHECK(is_frame(i, i));
                CHECK_EQ(h_frames, spk_n);
            }
    /* its start record alone, with no pause: said again too */
    zero();
    p25_said(0, 36, 4242, 10200, 0, 0x80, 0);
    p25_edge(-1);
    p25_said(0, 40, 4242, 10200, 0, 0xAA, 0);
    p25_edge(18);
    run(2500);
    CHECK_EQ(spk_n, h_frames);
    CHECK(spk_n <= 36 && spk_n >= 18);
    for (int i = 0; i < spk_n; i++)
        CHECK(is_frame(i, i));
    /* a clear one there is heard, but for what came before its talker's name
       (0.08 s): that belonged to nobody */
    zero();
    p25_said(0, 36, 4242, 10200, 0, 0x80, 0);
    run(500);
    p25_edge(-1);
    p25_said(0, 36, 4343, 10200, 0, 0x80, 0);
    p25_edge(18);
    run(2500);
    CHECK_EQ(spk_n, 72 - 4);
    CHECK(is_frame(36, 4) && is_frame(spk_n - 1, 35));
    /* the same one after a hole: goes on once it has said so again */
    zero();
    p25_said(0, 23, 4242, 10200, 0, 0x80, 0);
    run(300);
    p25_said(38, 60, 4242, 10200, 0, 0x80, 0);
    p25_edge(18);
    run(2500);
    CHECK_EQ(spk_n, 23 + 22);
    CHECK_EQ(h_begin, 1);
}

static void t_p25(void)
{
    struct hs_heard_list hl;
    int ok = 1;

    link(HSN_P25, 0);
    /* a whole call: every frame once, in order; the talker and group shown */
    zero();
    p25_edge(-1);
    p25_part(0, 40, 4242, 10200, 0);
    CHECK_EQ(hs_net_active(), 1);
    p25_edge(18);
    p25_edge(18);                       /* the end twice: no second call */
    run(1500);
    CHECK_EQ(spk_n, 40);
    CHECK_EQ(spk_codec, 3);
    CHECK_EQ(spk_len, 18);
    for (int i = 0; i < 40; i++)
        ok &= is_frame(i, i);
    CHECK(ok);
    CHECK_EQ(ids[0], CALL_P25);
    CHECK_EQ(ids[1], CALL_GROUP);
    CHECK_EQ(ids[2] << 16 | ids[3] << 8 | ids[4], 4242);
    CHECK_EQ(ids[5] << 16 | ids[6] << 8 | ids[7], 10200);
    CHECK_EQ(ended_n, 1);
    CHECK_EQ(hs_net_active(), 0);
    CHECK_EQ(h_begin, 1);
    CHECK_EQ(h_src, 4242);
    CHECK_EQ(h_dst, 10200);
    CHECK_EQ(h_frames, 40);
    CHECK_EQ(h_end, 1);
    hs_net_heard(&hl);
    CHECK_EQ(hl.n, 1);
    CHECK_EQ(hl.h[0].id, 4242);
    CHECK_EQ(hl.h[0].dst, 10200);
    CHECK_EQ(hl.h[0].mode, HSM_P25);
    CHECK_EQ(hl.h[0].active, 0);

    /* on the air: not played as well */
    zero();
    h_take = 1;
    p25_part(0, 20, 4242, 10200, 0);
    p25_edge(18);
    run(1500);
    CHECK_EQ(h_frames, 20);
    CHECK_EQ(h_at_end, 20);
    CHECK_EQ(spk_n, 0);
    h_take = 0;

    /* joined in the middle: all its frames, with the name */
    zero();
    p25_part(6, 40, 555, 7, 0);
    p25_edge(18);
    run(1500);
    CHECK_EQ(spk_n, 34);
    CHECK(is_frame(0, 6));
    CHECK_EQ(h_src, 555);

    /* its end lost: over after the silence, and the next call is a new one */
    zero();
    p25_part(0, 18, 4242, 10200, 0);
    run(3000);
    CHECK_EQ(hs_net_active(), 0);
    CHECK_EQ(ended_n, 1);
    CHECK_EQ(h_end, 1);
    p25_part(0, 18, 99, 10200, 0);
    p25_edge(18);
    run(1500);
    CHECK_EQ(h_begin, 2);
    CHECK_EQ(h_src, 99);
    /* another talker with no end before him */
    zero();
    p25_part(0, 18, 4242, 10200, 0);
    p25_part(0, 18, 4343, 10200, 0);
    p25_edge(18);
    run(1500);
    CHECK_EQ(h_begin, 2);
    CHECK_EQ(h_end, 2);
    CHECK_EQ(h_src, 4343);
    t_unsaid();

    /* encrypted: shown as that, never played, never to the RF side */
    zero();
    p25_part(0, 40, 4242, 10200, 1);
    p25_edge(18);
    run(2500);
    CHECK_EQ(spk_n, 0);
    CHECK_EQ(h_begin, 0);
    CHECK_EQ(h_end, 0);
    CHECK_EQ(ids[1], CALL_GROUP | CALL_CRYPT);
    CHECK_EQ(ended_n, 1);
    /* joined after its link control said so: held until a frame says it, at
     * most a superframe; not one frame played or sent on */
    for (int at = 3; at < 18; at++) {
        zero();
        p25_part(at, at + 60, 4242, 10200, 1);
        CHECK_EQ(spk_n, 0);
        CHECK_EQ(h_begin, 0);
        CHECK_EQ(ids[1], CALL_GROUP | CALL_CRYPT);
        p25_edge(18);
        run(1500);
        CHECK_EQ(spk_n, 0);
    }
    /* a clear one joined there: every frame of it */
    zero();
    p25_part(5, 45, 4242, 10200, 0);
    p25_edge(18);
    run(2500);
    CHECK_EQ(spk_n, 40);
    CHECK_EQ(h_begin, 1);
    /* only its service options said clear: nothing yet, then encrypted: never */
    zero();
    p25_part(0, 14, 4242, 10200, 0);
    CHECK_EQ(h_begin, 0);
    CHECK_EQ(spk_n, 0);
    p25_part(14, 36, 4242, 10200, 1);
    p25_edge(18);
    run(2500);
    CHECK_EQ(h_begin, 0);
    CHECK_EQ(spk_n, 0);
    CHECK_EQ(ids[1], CALL_GROUP | CALL_CRYPT);
    /* found out only later (it said clear before): it stops */
    zero();
    p25_part(0, 20, 4242, 10200, 0);
    CHECK(h_begin == 1);
    p25_part(20, 36, 4242, 10200, 1);
    {
        int n = spk_n;

        CHECK(n > 0 && n <= 20);
        CHECK_EQ(h_end, 1);
        CHECK_EQ(h_cut, 1);
        p25_part(36, 54, 4242, 10200, 1);
        CHECK_EQ(spk_n, n);
    }
    p25_edge(18);
    run(2500);
    CHECK_EQ(h_begin, 1);
    CHECK_EQ(h_end, 1);
    CHECK_EQ(ended_n, 1);
    CHECK_EQ(hs_net_active(), 0);

    /* records not as described: who is talking still shown, nothing played */
    zero();
    for (int i = 0; i < 20; i++) {
        uint8_t p[24] = { 0x66, 0x00, 0x12, 0x34 };

        hs_net_datagram(p, 5 + i % 9, now);     /* 5..13 bytes: not a voice record */
        run(20);
    }
    CHECK_EQ(hs_net_active(), 1);
    p25_edge(18);
    run(1500);
    CHECK_EQ(spk_n, 0);
    CHECK_EQ(h_begin, 0);
    CHECK_EQ(ids[3] << 8 | ids[4], 0x1234);
    CHECK_EQ(ended_n, 1);

    /* junk of every length and first byte: no crash, never a stuck call */
    {
        uint32_t x = 99;
        uint8_t p[HS_NET_PKT_MAX];

        for (int k = 0; k < 20000; k++) {
            int n = (int)((x = x * 1103515245u + 12345u) >> 16) % (HS_NET_PKT_MAX + 1);

            for (int i = 0; i < n; i++)
                p[i] = (uint8_t)((x = x * 1103515245u + 12345u) >> 16);
            if (n && p[0] == 0xF0)
                p[0] = 0x62;
            if (n && k % 3)
                p[0] = (uint8_t)(0x5E + k % 26);
            hs_net_datagram(p, n, now);
            run(5);
        }
        run(4000);
        CHECK_EQ(hs_net_active(), 0);
    }
}

static void nxdn_frame(int i, int end)
{
    uint8_t d[43] = { 'N', 'X', 'D', 'N', 'D', 0x01, 0x02, 0, 91, 1 };

    for (int k = 10; k < 43; k++)
        d[k] = (uint8_t)(i * 5 + k);
    if (end)
        d[9] |= 0x08;
    hs_net_datagram(d, 43, now);
    run(80);
}

static void t_nxdn(void)
{
    struct sbx_nxdn_layout l = { .frames = 4, .bits = 49, .first_bit = { 80, 136, 192, 248 } };
    uint8_t d49[49], f9[9];

    link(HSN_NXDN, 91);
    /* where its voice is, is not known: shown, silent, never to RF */
    CHECK_EQ(sbx_nxdn_voice_known(), 0);
    CHECK_EQ(hs_net_voice(HSN_NXDN, HS_FROM_NET), -1);
    zero();
    for (int i = 0; i < 10; i++)
        nxdn_frame(i, i == 9);
    run(1500);
    CHECK_EQ(spk_n, 0);
    CHECK_EQ(h_begin, 0);
    CHECK_EQ(ids[0], CALL_NXDN48);
    CHECK_EQ(ids[3] << 8 | ids[4], 0x0102);
    CHECK_EQ(ids[7], 91);
    CHECK_EQ(ended_n, 1);
    /* with a (made-up) layout the rest of the way is there */
    CHECK_EQ(sbx_nxdn_set_layout(&l), 0);
    CHECK_EQ(hs_net_init(), 0);
    CHECK_EQ(hs_net_voice(HSN_NXDN, HS_FROM_NET), HSM_NXDN);
    link(HSN_NXDN, 91);
    zero();
    for (int i = 0; i < 10; i++)
        nxdn_frame(i, i == 9);
    run(1500);
    CHECK_EQ(spk_n, 40);
    CHECK_EQ(spk_codec, 1);
    CHECK_EQ(spk_len, 9);
    CHECK_EQ(h_begin, 1);
    CHECK_EQ(h_src, 0x0102);
    for (int b = 0; b < 49; b++) {      /* the third frame of datagram 1: bytes 24.. */
        int at = 192 + b;

        d49[b] = (uint8_t)((1 * 5 + at / 8) & 0xFF) >> (7 - at % 8) & 1;
    }
    ambe_encode_frame(d49, f9);
    CHECK_EQ(memcmp(spk[6], f9, 9), 0);
    CHECK_EQ(sbx_nxdn_set_layout(0), 0);
    CHECK_EQ(hs_net_init(), 0);
    CHECK_EQ(hs_net_voice(HSN_NXDN, HS_FROM_NET), -1);
}

/* the other way: a P25 handheld's call through the tap's ring and the
 * relay into reflector datagrams, read back by the library */
static struct sbx_hsn_event got[64];
static int got_len[64], got_n;
static uint8_t got_first[64];
static void collect(void *arg, const uint8_t *p, int n)
{
    (void)arg;
    if (got_n >= 64)
        return;
    got_len[got_n] = n;
    got_first[got_n] = p[0];
    sbx_p25_on_packet(now, p, n, &got[got_n++]);
}

static struct hs_relay relay;
static struct hs_rf_ring ring;

static void rf_call(int mode, int codec, int frames, uint32_t src, uint32_t dst, int flags, const struct nt_tx_ctx *me)
{
    struct hs_cfg c = { .on = 1, .rf_modes = HSM_ALL, .net = HSN_P25, .relay = 1 };
    struct hs_floor fl;
    struct hs_rf_ev e;
    uint8_t v[11], f[18];

    got_n = 0;
    hs_rf_ring_init(&ring);
    hs_relay_init(&relay);
    hs_floor_init(&fl, 3000);
    hs_rf_put(&ring, HSE_BEGIN, mode, 0, 0, 0, 0);
    hs_rf_put(&ring, HSE_IDS, flags, src, dst, 0, 0);
    for (int i = 0; i < frames; i++) {
        for (int k = 0; k < 11; k++)
            v[k] = v_of(i, k);
        hs_imbe_unpack(v, f);
        if (i % 3 == 0)
            f[2] ^= 0x10;               /* a bit error from the air: corrected */
        hs_rf_put(&ring, HSE_FRAME, codec, 0, 0, f, codec == HSC_IMBE ? 18 : 9);
    }
    hs_rf_put(&ring, HSE_END, 0, 0, 0, 0, 0);
    while (hs_rf_get(&ring, &e))
        hs_relay_event(&relay, &e, &c, 1, &fl, now += 20, me, 1, collect, 0);
}

static void t_to_reflector(void)
{
    struct nt_tx_ctx me = { .net = HSN_P25, .call = "N0CALL", .src = 1234567, .dst = 10200 };
    struct hs_cfg c = { .on = 1, .rf_modes = HSM_ALL, .net = HSN_P25, .relay = 1, .xcode = 1 };
    int ok = 1;

    link(HSN_P25, 0);
    /* as it ships: not one packet, and the page says why */
    rf_call(CALL_P25, HSC_IMBE, 20, 4242, 777, CALL_GROUP, &me);
    CHECK_EQ(got_n, 0);
    CHECK_EQ(relay.why, HSW_NOT_PROVEN);
    CHECK_EQ(hs_xtap_want(&c, 1), HS_XTAP_ON);  /* and nothing transcoded for it */
    /* opened for a bench test */
    hs_net_proven(HSN_P25, HS_TO_NET, 1);
    CHECK_EQ(hs_xtap_want(&c, 1) & 0xFF, HSC_IMBE);
    rf_call(CALL_P25, HSC_IMBE, 40, 4242, 777, CALL_GROUP, &me);
    CHECK_EQ(got_n, 42);
    CHECK_EQ(got_len[0], 10);           /* the start, 40 frames, the end */
    CHECK_EQ(got_len[41], 1);
    CHECK_EQ(got[41].end, 1);
    for (int i = 0; i < 40; i++) {
        const struct sbx_hsn_event *g = &got[1 + i];

        ok &= g->slot == i % 18 && g->voice_n == 1 && g->end == 0;
        for (int k = 0; k < 11; k++)
            ok &= g->voice[0][k] == v_of(i, k);
        ok &= g->source == (i % 18 == 4 ? 4242u : 0) && g->dest == (i % 18 == 3 ? 777u : 0);
    }
    CHECK(ok);
    /* no IDs from the handheld: ours; a unit to unit call: not sent */
    rf_call(CALL_P25, HSC_IMBE, 6, 0, 0, CALL_GROUP, &me);
    CHECK_EQ(got[5].source, 1234567);
    CHECK_EQ(got[4].dest, 10200);
    rf_call(CALL_P25, HSC_IMBE, 6, 4242, 777, 0, &me);
    CHECK_EQ(got_n, 0);
    CHECK_EQ(relay.why, HSW_NO_ID);
    me.dst = 0;                         /* no talk group anywhere */
    rf_call(CALL_P25, HSC_IMBE, 6, 4242, 0, CALL_GROUP, &me);
    CHECK_EQ(relay.why, HSW_NO_ID);
    /* another codec without XCODE: refused */
    rf_call(CALL_DMR, HSC_AMBE2, 6, 4242, 777, CALL_GROUP, &me);
    CHECK_EQ(got_n, 0);
    CHECK_EQ(relay.why, HSW_CODEC);
    hs_net_proven(HSN_P25, HS_TO_NET, 0);
}

/* ------------------------------------------ a call that never ends (4 minutes at most) */
static uint8_t pk[80][HS_NET_OUT_MAX];
static int pk_n[80], npk;
static void keep(void *arg, const uint8_t *p, int n)
{
    (void)arg;
    if (npk < 80)
        memcpy(pk[npk], p, (unsigned)n), pk_n[npk++] = n;
}

/* a call's packets as the network relays them, made by our own sending side */
static void packets(int net, uint32_t stream, const char *who, uint32_t src)
{
    static const struct { int call_mode, codec; } m[HSN_N] = {
        [HSN_DMR] = { CALL_DMR, HSC_AMBE2 }, [HSN_YSF] = { CALL_YSF, HSC_AMBE2 }, [HSN_M17] = { CALL_M17, HSC_C2 },
    };
    struct nt_tx_ctx me = { .net = net, .call = "N0CALL", .src = 1234567, .dst = 91, .rptr = 123456701, .slot = 2, .cc = 1 };
    struct hs_cfg k = { .on = 1, .rf_modes = HSM_ALL, .net = (uint8_t)net, .relay = 1 };
    struct hs_floor fl;
    struct hs_rf_ev e;
    uint8_t f[9] = { 0 };

    npk = 0;
    hs_rf_ring_init(&ring);
    hs_relay_init(&relay);
    hs_floor_init(&fl, 3000);
    hs_rf_put(&ring, HSE_BEGIN, m[net].call_mode, 0, 0, 0, 0);
    hs_rf_put(&ring, HSE_IDS, CALL_GROUP, src, 91, 0, 0);
    hs_rf_put(&ring, HSE_TEXT, CALL_T_SRC, 0, 0, (const uint8_t *)who, (int)strlen(who));
    for (int i = 0; i < 90; i++) {
        f[8] = m[net].codec == HSC_C2;
        hs_rf_put(&ring, HSE_FRAME, m[net].codec, 0, 0, f, 9);
        while (hs_rf_get(&ring, &e))
            hs_relay_event(&relay, &e, &k, 1, &fl, now, &me, stream, keep, 0);
    }
    CHECK(npk > 12);
}

static int may_n, may_ok = 1;
static int may(int l, uint32_t stream, uint32_t at)
{
    (void)l;
    (void)stream;
    (void)at;
    may_n++;
    return may_ok;
}

/* @ms of such a call from its frame @i on; the frame it is at then */
static int goes_on(int net, int i, int ms)
{
    int per = net == HSN_DMR ? 60 : net == HSN_YSF ? 100 : net == HSN_M17 ? 40 : net == HSN_P25 ? 20 : 80;

    for (; ms > 0; ms -= per, i++) {
        if (L->net == HSN_P25 || L->net == HSN_NXDN) {  /* the reflector answers our polls */
            uint8_t out[HS_NET_OUT_MAX];
            int n = hs_net_step(now, 1, out);

            if (n > 0)
                hs_net_datagram(out, n, now);
        }
        if (net == HSN_P25) {
            p25_part(i, i + 1, 4242, 10200, 0);         /* (its 20 ms) */
        } else if (net == HSN_OFF) {
            break;                      /* (nobody talks) */
        } else if (net == HSN_NXDN) {
            nxdn_frame(i, 0);           /* (its 80 ms) */
        } else {
            int at = i ? 7 + i % 6 : 0;                 /* the start once, then voice for ever */

            hs_net_datagram(pk[at], pk_n[at], now);
            run(per);
        }
    }
    return i;
}

static void t_endless(void)
{
    static const int nets[] = { HSN_DMR, HSN_YSF, HSN_M17, HSN_P25, HSN_NXDN };
    static struct hs_net_hooks h2;

    h2 = hooks;
    h2.may = may;
    hs_net_hooks = &h2;
    for (unsigned k = 0; k < sizeof nets / sizeof nets[0]; k++) {
        int net = nets[k], i, n, voice = net != HSN_NXDN;

        run(3000);
        struct settings s;
        const char *why;

        memset(&s, 0, sizeof s);
        s.hsx_net = (uint8_t)net;
        hs_net_configure(net, &s, "N0CALL", 0, &why);
        if (net == HSN_P25 || net == HSN_NXDN) {
            uint32_t at;

            s.hsx_tg = 91;
            hs_net_configure(net, &s, "N0CALL", 1, &why);
            for (int t = 0; t < 100 || (t < 1200 && hs_net_link(&why, &at) != 2); t++) {
                run(100);               /* (silent since the test before: lost, then linked again) */
                goes_on(HSN_OFF, 0, 1);
            }
            CHECK_EQ(hs_net_link(&why, &at), 2);
        } else {
            L->hb.state = HBL_LINKED;
            L->ys.state = YSFL_LINKED;
            L->mk.state = M17L_LINKED;
            L->slot = 2;
            packets(net, 0x4321, "N0CALL", 4242);
        }
        zero();
        i = goes_on(net, 0, 230000);
        CHECK_EQ(hs_net_active(), 1);           /* a long call: nothing wrong with it */
        CHECK_EQ(h_end, 0);
        CHECK_EQ(h_begin, voice);
        i = goes_on(net, i, 12000);
        if (hs_net_active() || h_end != voice || ended_n != 1)
            printf("net %d: after 4 min 2 s still on: active %d, ends %d, display %d\n", net, hs_net_active(), h_end, ended_n);
        CHECK_EQ(hs_net_active(), 0);           /* cut: the channel is free */
        CHECK_EQ(hs_net_call_link(), -1);
        CHECK_EQ(h_end, voice);
        CHECK_EQ(ended_n, 1);
        n = spk_n;
        may_n = 0;
        i = goes_on(net, i, 20000);             /* it goes on: it does not come back */
        CHECK_EQ(hs_net_active(), 0);
        CHECK_EQ(spk_n, n);
        CHECK_EQ(h_begin, voice);
        CHECK_EQ(may_n, 0);                     /* nor asks for the channel */
        /* another call is heard at once; the endless one after its pause is a new one */
        if (net == HSN_P25) {
            p25_part(0, 40, 777, 10200, 0);
        } else if (net != HSN_NXDN) {
            packets(net, 0x9999, "N0CALL-7", 777);
            goes_on(net, 0, 800);
        }
        CHECK_EQ(hs_net_active(), voice);
        CHECK_EQ(h_begin, 2 * voice);
        run(3000);
        CHECK_EQ(hs_net_active(), 0);
        goes_on(net, 0, 1000);
        CHECK_EQ(hs_net_active(), 1);
        run(3000);
        /* cut, then its end, then the same talker again: a new call */
        if (net == HSN_P25) {
            zero();
            goes_on(net, 0, 242000);
            CHECK_EQ(hs_net_active(), 0);
            p25_edge(18);
            p25_part(0, 40, 4242, 10200, 0);
            CHECK_EQ(hs_net_active(), 1);
            CHECK_EQ(h_begin, 2);
            run(3000);
        }
    }
    hs_net_hooks = &hooks;
}

/* a reflector's P25 call to a P25 handheld: hs_air.c gives the transmitter
 * the 18-byte frame, only with the bench lock open */
static int asks, keyed = -1;
static int ask(int s, int src, uint32_t hz, int mode) { (void)s; (void)src; (void)hz; (void)mode; asks++; return 1; }
static int keyed_src(void) { return keyed; }
static int tx_enabled(void) { return 1; }

static void t_to_air(void)
{
    static const struct hs_air_ops ops = { ask, keyed_src, tx_enabled };
    static struct hs_air a;
    struct hs_air_me me = { "N0CALL", 1, 438500000u, 60 };
    struct hs_air_radio rd = { .mode = HSM_P25, .hz = 438500000u, .chan = 2 };    /* (CHAN_L_FREE) */
    struct hs_air_call k = { "", "", 4242, 777, 0 };
    struct hs_cfg c = { .on = 1, .rf_modes = HSM_ALL, .net = HSN_P25, .rf_tx = 1, .rf_tx_mode = HSM_P25 };
    struct hs_floor fl;
    uint8_t v[11], f[HS_AIR_FRAME + 2], want[18];

    hs_air_init(&a);
    hs_floor_init(&fl, 3000);
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, now), HSA_ROUTE);
    CHECK_EQ(a.route_why, HSW_TX_LOCKED);
    CHECK_EQ(asks, 0);
    c.tx_unlocked = 1;
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, now), HSA_OK);
    CHECK_EQ(asks, 1);
    CHECK_EQ(a.codec, HSC_IMBE);
    CHECK_EQ(a.feed.src_id, 4242);
    for (int i = 0; i < 6; i++) {
        for (int j = 0; j < 11; j++)
            v[j] = v_of(i, j);
        hs_air_frame(&a, v, &fl, now);
    }
    keyed = TXG_SRC_HOTSPOT;
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, now);
    for (int i = 0; i < 6; i++) {
        memset(f, 0xEE, sizeof f);
        CHECK_EQ(hs_air_take(&a, HSC_IMBE, f), 1);
        for (int j = 0; j < 11; j++)
            v[j] = v_of(i, j);
        hs_imbe_unpack(v, want);
        CHECK_EQ(memcmp(f, want, 18), 0);
        CHECK_EQ(f[18], 0xEE);          /* no byte more */
    }
    CHECK_EQ(hs_air_take(&a, HSC_IMBE, f), 0);
}

int main(void)
{
    hs_net_hooks = &hooks;
    CHECK_EQ(hs_net_init(), 0);
    CHECK_EQ(hs_net_voice(HSN_P25, HS_FROM_NET), HSM_P25);
    CHECK_EQ(hs_net_voice(HSN_P25, HS_TO_NET), -1);     /* not shown to be right */
    t_p25();
    t_nxdn();
    t_to_reflector();
    t_to_air();
    t_endless();
    return check_done("test_refl_net");
}
#endif
