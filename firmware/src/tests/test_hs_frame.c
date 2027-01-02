/* hs_frame.c: the jitter buffer, and voice frames carried through each
 * network's framing and read back with the radio's own layer 2 (DMR, YSF,
 * M17, D-STAR), and across modes: DMR -> YSF -> DMR with every AMBE+2
 * frame arriving as it left. The frames are made by the radio's own
 * AMBE+2 frame encoder from varied 49-bit vocoder words, so they are
 * valid codewords as a handheld sends. IDs and callsigns are placeholders. */
#include "host.h"
#include "dmr_l2.h"
#include "ysf_core.h"
#include "m17_core.h"
#include "dstar_core.h"
#include "ambe.h"
#include "../app/hs_frame.c"

#define NF 37                           /* frames in a call: not a multiple of 3 or 5 */

static uint8_t frames[NF][9];

static void make_frames(void)
{
    uint32_t x = 12345;

    for (int k = 0; k < NF; k++) {
        uint8_t d[49];

        for (int i = 0; i < 49; i++) {
            x = x * 1103515245u + 12345u;
            d[i] = (uint8_t)(x >> 16 & 1);
        }
        ambe_encode_frame(d, frames[k]);
    }
}

/* how many of a call's frames were not there in time (DV GW > LIVE) */
static void gaps(void)
{
    static struct hs_jb j;
    uint8_t f[9] = { 0 };
    uint32_t t = 1000;
    enum hsj_out r;
    int muted = 0;

    hsj_init(&j, 9);
    CHECK_EQ(hsj_gaps(&j), -1);
    for (int i = 0; i < 200; i++, t += HSJ_FRAME_MS) {
        if (i < 100 || i >= 120)        /* 20 of 200 never came */
            hsj_put(&j, f, t);
        while ((r = hsj_tick(&j, t, f)) != HSJ_NOTHING)
            muted += r == HSJ_MUTE;
        if (i == 30)
            CHECK_EQ(hsj_gaps(&j), -1);         /* too few yet */
        if (i == 95)
            CHECK_EQ(hsj_gaps(&j), 0);
    }
    CHECK(muted > 5);
    CHECK(hsj_gaps(&j) >= 5 && hsj_gaps(&j) <= 11);
    {
        int was, m0;

        for (; j.n; t += 5)             /* what is left plays */
            while ((r = hsj_tick(&j, t, f)) != HSJ_NOTHING)
                ;
        was = hsj_gaps(&j), m0 = muted;
        for (int e = 0; e < HSJ_IDLE_MS + 400; e += 5, t += 5)  /* it stops, with no end: the quiet after it is no gap */
            while ((r = hsj_tick(&j, t, f)) != HSJ_NOTHING)
                muted += r == HSJ_MUTE;
        CHECK(muted > m0);
        CHECK_EQ(hsj_gaps(&j), was);
    }
}

static void jitter(void)
{
    static struct hs_jb j;
    uint8_t f[9], in[9];
    uint32_t t = 1000;
    int played = 0, muted = 0, ended = 0;
    enum hsj_out r;

    hsj_init(&j, 9);
    CHECK_EQ(hsj_tick(&j, t, f), HSJ_NOTHING);
    /* a YSF packet: 5 frames at once, then 100 ms later 5 more */
    for (int p = 0; p < 4; p++) {
        for (int i = 0; i < 5; i++) {
            memset(in, p * 5 + i, 9);
            hsj_put(&j, in, t);
        }
        for (int e = 0; e < 100; e += 5, t += 5)
            while ((r = hsj_tick(&j, t, f)) != HSJ_NOTHING) {
                if (r == HSJ_PLAY) {
                    CHECK_EQ(f[0], played);     /* in order */
                    played++;
                }
                muted += r == HSJ_MUTE;
            }
    }
    CHECK(played >= 14);
    CHECK_EQ(muted, 0);                 /* the prebuffer covered the gaps */
    hsj_end(&j);
    for (int e = 0; e < 400; e += 5, t += 5)
        while ((r = hsj_tick(&j, t, f)) != HSJ_NOTHING) {
            played += r == HSJ_PLAY;
            ended += r == HSJ_ENDED;
        }
    CHECK_EQ(played, 20);
    CHECK_EQ(ended, 1);
    CHECK_EQ(hsj_tick(&j, t, f), HSJ_NOTHING);
    /* a stream that stops with no end: silence frames, then ended */
    memset(in, 1, 9);
    for (int i = 0; i < 6; i++)
        hsj_put(&j, in, t);
    played = muted = ended = 0;
    for (int e = 0; e < HSJ_IDLE_MS + 200; e += 5, t += 5)
        while ((r = hsj_tick(&j, t, f)) != HSJ_NOTHING) {
            played += r == HSJ_PLAY;
            muted += r == HSJ_MUTE;
            ended += r == HSJ_ENDED;
        }
    CHECK_EQ(played, 6);
    CHECK(muted > 30);
    CHECK_EQ(ended, 1);
    /* full: dropped, counted */
    hsj_init(&j, 8);
    for (int i = 0; i < HSJ_N + 3; i++)
        hsj_put(&j, in, t);
    CHECK_EQ(j.n, HSJ_N);
    CHECK_EQ(j.dropped, 3);
    CHECK_EQ(j.len, 8);
    hsj_init(&j, 99);
    CHECK_EQ(j.len, HS_FRAME_MAX);
}

/* a DMR call's bursts: 0 header, voice..., terminator; returns the count */
static int dmr_call(uint8_t (*b)[33], int *ftype, int *dtype, const uint8_t (*f)[9], int n)
{
    struct hs_dmr_tx t;
    int k = 0, v;

    hs_dmr_tx_begin(&t, 3100001, 91, 0, 1, b[k]);
    ftype[k] = 2;
    dtype[k++] = DMR_DT_VOICE_LC_HEADER;
    for (int i = 0; i < n; i++)
        if (hs_dmr_tx_frame(&t, f[i], b[k], &v)) {
            ftype[k] = v == 0 ? 1 : 0;
            dtype[k++] = v;
        }
    if (hs_dmr_tx_end(&t, b[k], &v, b[k + 1])) {
        ftype[k] = v == 0 ? 1 : 0;
        dtype[k++] = v;
    }
    ftype[k] = 2;
    dtype[k++] = DMR_DT_TERMINATOR_LC;
    return k;
}

static void dmr(void)
{
    static uint8_t b[40][33];
    int ft[40], dt[40], n, got = 0;
    uint8_t out[3][9], cc, pi, lcss, frag[4], lc[9];
    uint32_t src = 0, dst = 0;
    int group = 0, header = 0, term = 0;
    dmr_emb_lc e;

    n = dmr_call(b, ft, dt, (const uint8_t(*)[9])frames, NF);
    CHECK_EQ(n, 1 + (NF + 2) / 3 + 1);
    dmr_emb_lc_reset(&e);
    int lc_ok = 0;
    for (int k = 0; k < n; k++) {
        enum hs_dmr_kind r = hs_dmr_rx(b[k], ft[k], dt[k], out, &src, &dst, &group);
        uint64_t mid = dmr_burst_middle(b[k]);

        if (r == HSD_HEADER) {
            header++;
            CHECK_EQ(dmr_sync_kind(mid, 0), DMR_SYNC_BS_DATA);
            CHECK_EQ(src, 3100001);
            CHECK_EQ(dst, 91);
            CHECK(group);
            CHECK(dmr_slot_type(b[k], &cc, &pi));
            CHECK_EQ(cc, 1);
        } else if (r == HSD_TERM) {
            term++;
            CHECK_EQ(k, n - 1);
            CHECK_EQ(src, 3100001);
        } else if (r == HSD_VOICE) {
            for (int f = 0; f < 3; f++, got++) {
                if (got < NF)
                    CHECK(!memcmp(out[f], frames[got], 9));
                else            /* the last burst's gaps: the last frame again */
                    CHECK(!memcmp(out[f], frames[NF - 1], 9));
            }
            if (dt[k] == 0) {
                CHECK_EQ(dmr_sync_kind(mid, 0), DMR_SYNC_BS_VOICE);
            } else {
                CHECK(dmr_emb(b[k], &cc, &pi, &lcss));
                CHECK_EQ(cc, 1);
                dmr_embedded(b[k], frag);
                if (dt[k] <= 4 && dmr_emb_lc_add(&e, lcss, frag, lc)) {
                    dmr_lc_t p;

                    dmr_lc_parse(lc, &p);
                    CHECK_EQ(p.src, 3100001);
                    CHECK_EQ(p.dst, 91);
                    lc_ok++;
                }
            }
        }
    }
    CHECK_EQ(header, 1);
    CHECK_EQ(term, 1);
    CHECK_EQ(got, ((NF + 2) / 3) * 3);
    CHECK(lc_ok >= 2);                  /* the embedded LC, each superframe */
    /* a private call: unit to unit */
    struct hs_dmr_tx t;
    hs_dmr_tx_begin(&t, 3100001, 3100002, 1, 7, b[0]);
    CHECK_EQ(hs_dmr_rx(b[0], 2, DMR_DT_VOICE_LC_HEADER, out, &src, &dst, &group), HSD_HEADER);
    CHECK(!group);
    CHECK_EQ(dst, 3100002);
    /* a damaged LC: not taken */
    b[0][5] ^= 0xFF;
    b[0][6] ^= 0xFF;
    b[0][20] ^= 0xFF;
    CHECK_EQ(hs_dmr_rx(b[0], 2, DMR_DT_VOICE_LC_HEADER, out, &src, &dst, &group), HSD_OTHER);
    CHECK_EQ(hs_dmr_rx(b[0], 2, DMR_DT_CSBK, out, &src, &dst, &group), HSD_OTHER);
    /* no frames: only the header and the terminator */
    n = dmr_call(b, ft, dt, (const uint8_t(*)[9])frames, 0);
    CHECK_EQ(n, 2);
}

static void ysf(void)
{
    struct hs_ysf_tx t;
    struct hs_ysf_rx *r = hs_ysf_rx_get();
    uint8_t fr[120], term[120], v[5][9];
    char src[11];
    int header, tm, got = 0, srcs = 0;

    hs_ysf_rx_reset(r);
    hs_ysf_tx_begin(&t, "N0CALL", "", fr);
    CHECK_EQ(hs_ysf_rx(r, fr, v, src, &header, &tm), 0);
    CHECK(header);
    CHECK_STR(src, "N0CALL");
    for (int i = 0; i < NF; i++)
        if (hs_ysf_tx_frame(&t, frames[i], fr)) {
            int n = hs_ysf_rx(r, fr, v, src, &header, &tm);

            CHECK_EQ(n, 5);
            for (int k = 0; k < 5; k++, got++)
                CHECK(!memcmp(v[k], frames[got], 9));
            if (src[0]) {
                CHECK_STR(src, "N0CALL");
                srcs++;
            }
        }
    CHECK_EQ(got, (NF / 5) * 5);
    CHECK(srcs >= 1);                   /* FN 1 carried it */
    CHECK_EQ(hs_ysf_tx_end(&t, fr, term), 1);
    CHECK_EQ(hs_ysf_rx(r, fr, v, src, &header, &tm), 5);
    CHECK(!memcmp(v[0], frames[got], 9));
    CHECK(!memcmp(v[4], frames[NF - 1], 9));
    CHECK_EQ(hs_ysf_rx(r, term, v, src, &header, &tm), 0);
    CHECK(tm);
    CHECK(!header);
    /* the frame number runs 0..6 */
    hs_ysf_tx_begin(&t, "N0CALL", "ALL", fr);
    for (int i = 0; i < 5 * 8; i++)
        hs_ysf_tx_frame(&t, frames[i % NF], fr);
    CHECK_EQ(t.fn, 1);
    /* a damaged packet: nothing from it, the next one fine */
    hs_ysf_tx_frame(&t, frames[0], fr);
    hs_ysf_tx_frame(&t, frames[1], fr);
    hs_ysf_tx_frame(&t, frames[2], fr);
    hs_ysf_tx_frame(&t, frames[3], fr);
    CHECK(hs_ysf_tx_frame(&t, frames[4], fr));
    memset(fr, 0x5A, 30);
    CHECK_EQ(hs_ysf_rx(r, fr, v, src, &header, &tm), 0);
}

/* across modes: a DMR call off the network to YSF and back to DMR */
static void cross(void)
{
    static uint8_t b[40][33], b2[40][33];
    int ft[40], dt[40], ft2[40], dt2[40], n, n2;
    uint8_t out[3][9], fr[120], term[120], v[5][9];
    static uint8_t mid[NF + 10][9], end[NF + 20][9];
    int m = 0, e = 0, header, tm;
    uint32_t src, dst;
    int group;
    char s[11];
    struct hs_ysf_tx yt;
    struct hs_ysf_rx *r = hs_ysf_rx_get();

    n = dmr_call(b, ft, dt, (const uint8_t(*)[9])frames, NF);
    hs_ysf_tx_begin(&yt, "N0CALL", "ALL", fr);
    for (int k = 0; k < n; k++)
        if (hs_dmr_rx(b[k], ft[k], dt[k], out, &src, &dst, &group) == HSD_VOICE)
            for (int f = 0; f < 3; f++)
                if (hs_ysf_tx_frame(&yt, out[f], fr)) {
                    CHECK_EQ(hs_ysf_rx(r, fr, v, s, &header, &tm), 5);
                    memcpy(mid[m], v, sizeof v);
                    m += 5;
                }
    if (hs_ysf_tx_end(&yt, fr, term)) {
        CHECK_EQ(hs_ysf_rx(r, fr, v, s, &header, &tm), 5);
        memcpy(mid[m], v, sizeof v);
        m += 5;
    }
    n2 = dmr_call(b2, ft2, dt2, (const uint8_t(*)[9])mid, m);
    for (int k = 0; k < n2; k++)
        if (hs_dmr_rx(b2[k], ft2[k], dt2[k], out, &src, &dst, &group) == HSD_VOICE)
            for (int f = 0; f < 3; f++)
                memcpy(end[e++], out[f], 9);
    CHECK(e >= NF);
    for (int i = 0; i < NF; i++)
        CHECK(!memcmp(end[i], frames[i], 9));       /* every frame as it left */
}

static void m17(void)
{
    struct hs_m17_tx t;
    uint8_t c2[8], p[16];
    uint16_t fn = 99;
    char s[10];
    int made = 0;

    hs_m17_tx_begin(&t, "", "N0CALL");
    hs_m17_src(t.lich, s);
    CHECK_STR(s, "N0CALL");
    char d[10];
    m17_address(t.lich, d);
    CHECK_STR(d, "ALL");
    CHECK_EQ(t.lich[13] & 0x07, 0x05);  /* stream, voice 3200 */
    {   /* a reflector's parrot: '#', then "PARROT" from 40^9 up */
        static const char name[] = "PARROT", ab[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-/.";
        struct hs_m17_tx q;
        uint64_t want = 262144000000000ULL, m = 1, got = 0;

        for (int i = 0; name[i]; i++, m *= 40)
            want += (uint64_t)(strchr(ab, name[i]) - ab) * m;
        hs_m17_tx_begin(&q, "#PARROT", "N0CALL");
        for (int i = 0; i < 6; i++)
            got = got << 8 | q.lich[i];
        CHECK(got == want);
        hs_m17_src(q.lich, s);
        CHECK_STR(s, "N0CALL");
    }
    for (int i = 0; i < 5; i++) {
        memset(c2, i, 8);
        if (hs_m17_tx_frame(&t, c2, p, &fn)) {
            CHECK_EQ(p[0], i - 1);
            CHECK_EQ(p[8], i);
            CHECK_EQ(fn, made);
            made++;
        }
    }
    CHECK_EQ(made, 2);
    CHECK_EQ(hs_m17_tx_end(&t, p, &fn), 1);       /* frame 4 alone: twice */
    CHECK_EQ(p[0], 4);
    CHECK_EQ(p[8], 4);
    CHECK_EQ(fn, 2);
    CHECK_EQ(hs_m17_tx_end(&t, p, &fn), 0);
    t.fn = 0x7FFF;
    hs_m17_tx_frame(&t, c2, p, &fn);
    hs_m17_tx_frame(&t, c2, p, &fn);
    CHECK_EQ(fn, 0x7FFF);
    CHECK_EQ(t.fn, 0);                  /* wraps in 15 bits */
}

static void dstar(void)
{
    struct hs_dstar_tx t;
    uint8_t h[41], s[3];
    static const uint8_t sync[3] = { 0x55, 0x2D, 0x16 };

    dstar_header_make(h, "N0CALL", "705", "CQCQCQ", "K1ABC  B", "XRF012 C");
    hs_dstar_tx_begin(&t, h, "hello");
    for (int i = 0; i < 45; i++) {
        int seq = hs_dstar_tx_frame(&t, s);

        CHECK_EQ(seq, i % 21);
        if (seq == 0)
            CHECK(!memcmp(s, sync, 3));
    }
}

int main(void)
{
    make_frames();
    jitter();
    gaps();
    dmr();
    ysf();
    cross();
    m17();
    dstar();
    return check_done("test_hs_frame");
}
