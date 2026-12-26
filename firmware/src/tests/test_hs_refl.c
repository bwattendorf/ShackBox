/* A P25 / NXDN reflector's call before hs_net.c (app/hs_refl.c): IMBE with
 * and without its error correction, on the records two published documents
 * print (docs/PROVENANCE.md), and the frames held until the talker is
 * known, doubled and late ones dropped. */
#include <math.h>
#include "host.h"
#include "imbe.h"
#include "../app/hs_refl.c"

/* US 2017/0318132 A9, FIG. 4: the vocoder data of records 62, 63, 64, 73 */
static const uint8_t speech[4][HS_IMBE_BITS] = {
    { 0xCC, 0xFF, 0xFB, 0xAE, 0x82, 0xC6, 0x00, 0x0E, 0xE5, 0xAC, 0x38 },
    { 0xCD, 0x79, 0x98, 0xD6, 0x33, 0x19, 0x00, 0x08, 0x1A, 0x53, 0x41 },
    { 0xCC, 0x06, 0xF6, 0x0A, 0x37, 0xEB, 0x00, 0x0F, 0xE5, 0x2E, 0xA8 },
    { 0xCC, 0xF4, 0x1B, 0x08, 0xC5, 0xE6, 0x00, 0x03, 0x93, 0x2B, 0xC1 },
};

static double rms(const int16_t *p)
{
    double s = 0;

    for (int i = 0; i < IMBE_N; i++)
        s += (double)p[i] * p[i];
    return sqrt(s / IMBE_N);
}

static void t_frames(void)
{
    uint8_t f18[HS_IMBE_AIR], back[HS_IMBE_BITS], w[HS_IMBE_AIR];
    int16_t pcm[IMBE_N];
    imbe_decoder d;
    uint32_t x = 7;

    /* the published voice is one steady voice: the same pitch in all four */
    imbe_dec_init(&d);
    for (int i = 0; i < 4; i++) {
        hs_imbe_unpack(speech[i], f18);
        CHECK_EQ(imbe_dec_frame(&d, f18, pcm), 'V');
        CHECK_EQ(d.cur.L, 56);
        CHECK(rms(pcm) > 5);
        CHECK_EQ(hs_imbe_pack(f18, back), 0);
        CHECK_EQ(memcmp(back, speech[i], sizeof back), 0);
    }
    /* the published silence is silence */
    imbe_dec_init(&d);
    hs_imbe_unpack(imbe_quiet, f18);
    CHECK_EQ(imbe_dec_frame(&d, f18, pcm), 'V');
    CHECK(rms(pcm) < 2);
    /* any 88 bits, there and back, and with an error a word corrected */
    for (int k = 0; k < 2000; k++) {
        uint8_t in[HS_IMBE_BITS];

        for (int i = 0; i < HS_IMBE_BITS; i++)
            in[i] = (uint8_t)((x = x * 1103515245u + 12345u) >> 16);
        hs_imbe_unpack(in, f18);
        CHECK_EQ(hs_imbe_pack(f18, back), 0);
        CHECK_EQ(memcmp(back, in, sizeof back), 0);
        memcpy(w, f18, sizeof w);
        w[(k * 5) % 16] ^= (uint8_t)(1 << k % 8);       /* one bit, not in c7 (no code) */
        CHECK_EQ(hs_imbe_pack(w, back), 0);
        CHECK_EQ(memcmp(back, in, sizeof back), 0);
    }
    /* far too damaged: silence, never noise */
    hs_imbe_unpack(speech[1], f18);
    for (int i = 3; i < 16; i++)
        f18[i] ^= 0x99;
    CHECK_EQ(hs_imbe_pack(f18, back), -1);
    CHECK_EQ(memcmp(back, imbe_quiet, sizeof back), 0);
}

static struct sbx_hsn_event ev_of(int slot, uint32_t src, uint32_t dst, int crypt, int tag)
{
    struct sbx_hsn_event e;

    memset(&e, 0, sizeof e);
    e.kind = SBX_HSN_DATA;
    e.slot = slot;
    e.source = src;
    e.dest = dst;
    e.crypt = crypt;
    if (slot >= 0) {
        e.voice_n = 1;
        e.voice_bits = 88;
        e.voice[0][0] = (uint8_t)tag;
    }
    return e;
}

static struct sbx_hsn_event p25(int slot, int tag)
{
    return ev_of(slot, slot == 4 ? 4242 : 0, slot == 3 ? 10200 : 0, slot == 2 || slot == 14 ? 0 : -1, tag);
}

static void t_gate(void)
{
    struct hs_rgate g;
    struct sbx_hsn_event e;
    uint32_t t = 5000;

    memset(&g, 0, sizeof g);
    /* a call from its start: two records without voice, five frames, the name in the fifth */
    hs_rg_reset(&g);
    e = ev_of(-1, 0, 0, -1, 0);
    CHECK_EQ(hs_rg_hold(&g, &e, t), HSRG_WAIT);
    CHECK_EQ(hs_rg_hold(&g, &e, t), HSRG_WAIT);
    for (int s = 0; s < 5; s++) {
        e = p25(s, s + 1);
        CHECK_EQ(hs_rg_hold(&g, &e, t += 20), s < 4 ? HSRG_WAIT : HSRG_BEGIN);
        CHECK_EQ(hs_rg_due(&g, t), 0);
    }
    CHECK_EQ(g.n, 5);
    CHECK_EQ(g.src, 4242);
    CHECK_EQ(g.dst, 10200);
    CHECK_EQ(g.crypt, 0);
    CHECK_EQ(g.bits, 88);
    for (int i = 0; i < 5; i++)
        CHECK_EQ(g.f[i][0], i + 1);
    /* then frame by frame; the same again, and one overtaken, dropped */
    e = p25(5, 6);
    CHECK_EQ(hs_rg_voice(&g, &e), 1);
    CHECK_EQ(hs_rg_voice(&g, &e), 0);
    e = p25(7, 8);                      /* 6 is late */
    CHECK_EQ(hs_rg_voice(&g, &e), 1);
    e = p25(6, 7);
    CHECK_EQ(hs_rg_voice(&g, &e), 0);
    e = p25(8, 9);
    CHECK_EQ(hs_rg_voice(&g, &e), 1);
    CHECK_EQ(g.dropped, 2);
    /* across the superframe's end, and a longer gap */
    e = p25(17, 1);
    CHECK_EQ(hs_rg_voice(&g, &e), 1);
    e = p25(0, 1);
    CHECK_EQ(hs_rg_voice(&g, &e), 1);
    /* a stream that jumped back: followed after three */
    for (int s = 16; s < 20; s++) {
        e = p25(s % 18, 1);
        CHECK_EQ(hs_rg_voice(&g, &e), s >= 17 + 2);
    }

    /* joined in the middle: held until the name, at most a superframe */
    hs_rg_reset(&g);
    CHECK_EQ(g.dropped, 5);             /* counted on */
    for (int s = 5; s < 23; s++) {
        e = p25(s % 18, s);
        CHECK_EQ(hs_rg_hold(&g, &e, t += 20), s < 22 ? HSRG_WAIT : HSRG_BEGIN);
    }
    CHECK_EQ(g.n, 18);
    CHECK_EQ(g.src, 4242);
    /* the name's record lost: begins without it, never past the room for it */
    hs_rg_reset(&g);
    for (int s = 5; s < 23; s++) {
        e = p25(s % 18, s);
        e.source = 0;
        CHECK_EQ(hs_rg_hold(&g, &e, t += 20), s < 22 ? HSRG_WAIT : HSRG_BEGIN);
    }
    CHECK_EQ(g.n, HS_RG_HOLD);
    CHECK_EQ(g.src, 0);
    /* its datagrams stop: due after a while */
    hs_rg_reset(&g);
    CHECK_EQ(hs_rg_due(&g, t), 0);
    e = p25(9, 1);
    CHECK_EQ(hs_rg_hold(&g, &e, t), HSRG_WAIT);
    CHECK_EQ(hs_rg_due(&g, t + HS_RG_HOLD_MS - 1), 0);
    CHECK_EQ(hs_rg_due(&g, t + HS_RG_HOLD_MS), 1);
    /* ended before the name: still a call; an end alone is none */
    e = ev_of(-1, 0, 0, -1, 0);
    e.end = 1;
    CHECK_EQ(hs_rg_hold(&g, &e, t), HSRG_BEGIN);
    hs_rg_reset(&g);
    CHECK_EQ(hs_rg_hold(&g, &e, t), HSRG_NONE);
    CHECK_EQ(hs_rg_due(&g, t + 100000), 0);
    CHECK_EQ(hs_rg_hold(&g, &e, t), HSRG_NONE);
    /* a start record alone is none either */
    e.end = 0;
    CHECK_EQ(hs_rg_hold(&g, &e, t), HSRG_WAIT);
    CHECK_EQ(hs_rg_due(&g, t + 100000), 0);
    /* a named datagram (NXDN): at once; more frames than can be are none */
    hs_rg_reset(&g);
    e = ev_of(-1, 77, 9, -1, 0);
    e.voice_n = 200;
    CHECK_EQ(hs_rg_hold(&g, &e, t), HSRG_BEGIN);
    CHECK_EQ(g.n, 0);
}

int main(void)
{
    t_frames();
    t_gate();
    return check_done("test_hs_refl");
}
