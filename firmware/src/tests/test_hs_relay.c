/* hs_relay.c: an RF call heard by the radio's own receivers, as the tap
 * gives it (begin, IDs, text, frames, end), passed on to the network with
 * the handheld's IDs, read back with each protocol's own parser; and every
 * refusal (RELAY off, mode off, not linked, other codec, no ID, the
 * floor). Call signs and IDs are placeholders (N0CALL the handheld, W1BAW
 * the hotspot). */
#include "host.h"
#include "dmr_l2.h"
#include "ysf_core.h"
#include "m17_core.h"
#include "dstar_core.h"
#include "ambe.h"
#include "call_rx.h"
#include "../app/hs_frame.c"
#include "../app/nt_tx.c"
#include "../app/hs_core.c"
#include "../app/hs_relay.c"

#define NF 7
#define PK_MAX 32

static uint8_t frames[NF][9];
static uint8_t pk[PK_MAX][NT_PKT_MAX];
static int pk_n[PK_MAX], npk;

static void collect(void *arg, const uint8_t *p, int n)
{
    (void)arg;
    if (npk < PK_MAX && n <= NT_PKT_MAX) {
        memcpy(pk[npk], p, (unsigned)n);
        pk_n[npk++] = n;
    }
}

static void make_frames(int dstar)
{
    uint32_t x = 4242;

    for (int k = 0; k < NF; k++) {
        uint8_t d[49];

        for (int i = 0; i < 49; i++) {
            x = x * 1103515245u + 12345u;
            d[i] = (uint8_t)(x >> 16 & 1);
        }
        if (dstar)
            ambe_dstar_encode_frame(d, frames[k]);
        else
            ambe_encode_frame(d, frames[k]);
    }
}

static void me_of(struct nt_tx_ctx *x, int net)
{
    memset(x, 0, sizeof *x);
    x->net = (uint8_t)net;
    format(x->call, sizeof x->call, "%s", "W1BAW");
    format(x->ref, sizeof x->ref, "%s", "XRF012");
    x->mod = 'C';
    x->src = 3176424;                   /* the operator's DMR ID (SET > My Station) */
    x->dst = 91;                        /* SETUP's TG */
    x->rptr = 317642401;
    x->slot = 2;
    x->cc = 1;
}

static void cfg_of(struct hs_cfg *c, int net, int rf_mode)
{
    memset(c, 0, sizeof *c);
    c->on = 1;
    c->net = (uint8_t)net;
    c->rf_modes = (uint8_t)HSM_BIT(rf_mode);
    c->relay = 1;
}

static struct hs_relay r;
static struct hs_floor fl;
static struct hs_rf_ring ring;

/* one RF call through the ring: @call_mode (CALL_*), IDs (@ids), the
 * speaker's call @src_call (NULL none), @nf frames of @codec, its end */
static void call(const struct hs_cfg *c, const struct nt_tx_ctx *me, int linked, int call_mode, int ids, int group,
                 uint32_t src, uint32_t dst, const char *src_call, int nf, int codec, uint32_t t0)
{
    struct hs_rf_ev e;
    uint8_t m2[4] = { 'I', 'D', '5', '1' };

    npk = 0;
    hs_rf_put(&ring, HSE_BEGIN, call_mode, 0, 0, 0, 0);
    if (ids)
        hs_rf_put(&ring, HSE_IDS, group ? CALL_GROUP : 0, src, dst, 0, 0);
    if (src_call) {
        hs_rf_put(&ring, HSE_TEXT, CALL_T_SRC, 0, 0, (const uint8_t *)src_call, (int)strlen(src_call));
        hs_rf_put(&ring, HSE_TEXT, CALL_T_SFX, 0, 0, m2, 4);
    }
    for (int k = 0; k < nf; k++) {
        uint8_t f[9];

        memcpy(f, frames[k], 9);
        if (codec == 4)
            f[8] = 1;
        hs_rf_put(&ring, HSE_FRAME, codec, 0, 0, f, 9);
    }
    hs_rf_put(&ring, HSE_END, 0, 0, 0, 0, 0);
    while (hs_rf_get(&ring, &e))
        hs_relay_event(&r, &e, c, linked, &fl, t0 + 20 * (uint32_t)npk, me, 0x4321, collect, 0);
}

/* the caller turns the call away before its first voice frame (another
 * network's call has the channel): nothing of it goes out */
static void turned_away(void)
{
    struct hs_relay r;

    memset(&r, 0, sizeof r);
    hs_relay_refuse(&r, HSW_FLOOR);             /* no call: nothing */
    CHECK_EQ(r.state, HSRL_IDLE);
    CHECK_EQ(r.refused, 0);
    r.state = HSRL_HEARD;
    r.tap_id = 5;
    hs_relay_refuse(&r, HSW_FLOOR);
    CHECK_EQ(r.state, HSRL_REFUSED);
    CHECK_EQ(r.why, HSW_FLOOR);
    CHECK_EQ(r.refused, 1);
    CHECK_EQ(hs_relay_tap_stop(&r), 5);
    r.state = HSRL_SENDING;                     /* already out: not this way */
    hs_relay_refuse(&r, HSW_FLOOR);
    CHECK_EQ(r.state, HSRL_SENDING);
}

/* the operator tunes away from FREQ (to a repeater, say) during a call that is
 * going out: it ends cleanly there, and nothing of what is heard on the other
 * frequency goes out, this call or the next, until the radio is on FREQ again */
static void tuned_away(void)
{
    struct hs_cfg c;
    struct nt_tx_ctx me;
    struct hs_rf_ev e;
    int n;

    me_of(&me, HSN_DMR);
    cfg_of(&c, HSN_DMR, HSM_DMR);
    hs_relay_init(&r);
    hs_floor_init(&fl, 0);
    make_frames(0);
    npk = 0;
    memset(&e, 0, sizeof e);
    e.type = HSE_BEGIN;
    e.a = CALL_DMR;
    hs_relay_event(&r, &e, &c, 1, &fl, 1000, &me, 1, collect, 0);
    e.type = HSE_FRAME;
    e.a = 1;
    e.n = 9;
    for (int i = 0; i < 6; i++) {
        memcpy(e.d, frames[i], 9);
        hs_relay_event(&r, &e, &c, 1, &fl, 1020 + 20 * (uint32_t)i, &me, 1, collect, 0);
    }
    CHECK_EQ(r.state, HSRL_SENDING);
    c.off_freq = 1;
    hs_relay_event(&r, &e, &c, 1, &fl, 1140, &me, 1, collect, 0);
    CHECK_EQ(r.state, HSRL_REFUSED);
    CHECK_EQ(r.why, HSW_OFF_FREQ);
    CHECK_EQ(r.refused, 1);
    n = npk;                            /* (with its end) */
    for (int i = 0; i < 9; i++)
        hs_relay_event(&r, &e, &c, 1, &fl, 1160 + 20 * (uint32_t)i, &me, 1, collect, 0);
    CHECK_EQ(npk, n);
    call(&c, &me, 1, CALL_DMR, 1, 1, 1234567, 91, 0, 6, 1, 3000);
    CHECK_EQ(npk, 0);
    CHECK_EQ(r.why, HSW_OFF_FREQ);
    c.off_freq = 0;
    call(&c, &me, 1, CALL_DMR, 1, 1, 1234567, 91, 0, 6, 1, 5000);
    CHECK(npk > 0);
}

/* an encrypted DMR call (the receiver says so with its IDs) goes nowhere:
 * from its start or found out during it, group or private, in the same
 * codec, reframed or converted, whatever frames still come of it. A clear
 * one, and P25's own rule (it gives no frame then), as before */
static void encrypted(void)
{
    static const struct { int net, rf, call, codec; } t[] = {
        { HSN_DMR, HSM_DMR, CALL_DMR, 1 },
        { HSN_YSF, HSM_DMR, CALL_DMR, 1 },
        { HSN_DEXTRA, HSM_DMR, CALL_DMR, 2 },   /* converted: the tap gives D-STAR's codec */
    };

    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++)
        for (int k = 0; k < 6; k++) {
            int from = k % 3 == 0 ? 0 : k % 3 == 1 ? 7 : 99, group = k < 3, sent = 0;
            struct nt_tx_ctx me;
            struct hs_cfg c;
            struct hs_rf_ev e;

            make_frames(t[i].codec == 2);
            me_of(&me, t[i].net);
            cfg_of(&c, t[i].net, t[i].rf);
            c.xcode = 1;
            hs_relay_init(&r);
            hs_floor_init(&fl, 3000);
            npk = 0;
            memset(&e, 0, sizeof e);
            e.type = HSE_BEGIN;
            e.a = (uint8_t)t[i].call;
            hs_relay_event(&r, &e, &c, 1, &fl, 1000, &me, 0x4321, collect, 0);
            for (int n = 0; n < 14; n++) {
                if (n == 0 || n == from) {
                    memset(&e, 0, sizeof e);
                    e.type = HSE_IDS;
                    e.a = (uint8_t)((group ? CALL_GROUP : 0) | (n == from ? CALL_CRYPT : 0));
                    e.src = 3100001;
                    e.dst = 3100;
                    hs_relay_event(&r, &e, &c, 1, &fl, 1000 + 20 * (uint32_t)n, &me, 0x4321, collect, 0);
                    if (n == from) {
                        CHECK_EQ(r.state, HSRL_REFUSED);
                        CHECK_EQ(r.why, HSW_PRIV);
                        sent = npk;     /* (with the end of what was sent) */
                        CHECK(n ? sent > 2 : !sent);
                    }
                }
                memset(&e, 0, sizeof e);
                e.type = HSE_FRAME;
                e.a = (uint8_t)t[i].codec;
                e.n = 9;
                memcpy(e.d, frames[n % NF], 9);
                hs_relay_event(&r, &e, &c, 1, &fl, 1000 + 20 * (uint32_t)n, &me, 0x4321, collect, 0);
            }
            if (from < 99)
                CHECK_EQ(npk, sent);
            else
                CHECK_EQ(r.state, HSRL_SENDING);
            if (from == 7 && t[i].net == HSN_DMR) {     /* its last packet is the terminator */
                struct hbp_dmrd d;
                uint32_t v;

                CHECK_EQ(hbp_parse(pk[npk - 1], pk_n[npk - 1], 317642401, &v, &d), HBP_DMRD);
                CHECK_EQ(d.dtype, DMR_DT_TERMINATOR_LC);
            }
            memset(&e, 0, sizeof e);
            e.type = HSE_END;
            hs_relay_event(&r, &e, &c, 1, &fl, 2000, &me, 0x4321, collect, 0);
            CHECK_EQ(r.state, HSRL_IDLE);
            if (from < 99)
                CHECK_EQ(npk, sent);
            CHECK_EQ(r.refused, from < 99);
        }
    CHECK_STR(hs_why_text(HSW_PRIV), "encrypted: not passed on");
}

/* the last line of defence: a frame of a DMR call known to be encrypted, in
 * whatever way it came to be known, is never the first of a call sent */
static void first_frame(void)
{
    static const int net[] = { HSN_DMR, HSN_YSF, HSN_DEXTRA };

    for (unsigned i = 0; i < 3; i++)
        for (int crypt = 0; crypt < 2; crypt++) {
            struct nt_tx_ctx me;
            struct hs_cfg c;
            struct hs_rf_ev e;

            make_frames(net[i] == HSN_DEXTRA);
            me_of(&me, net[i]);
            cfg_of(&c, net[i], HSM_DMR);
            c.xcode = 1;
            hs_relay_init(&r);
            hs_floor_init(&fl, 3000);
            npk = 0;
            r.state = HSRL_HEARD;
            r.c.mode = HSM_DMR;
            r.c.group = 1;
            r.c.src = 3100001;
            r.c.dst = 3100;
            r.c.crypt = (uint8_t)crypt;
            memset(&e, 0, sizeof e);
            e.type = HSE_FRAME;
            e.a = net[i] == HSN_DEXTRA ? 2 : 1;
            e.n = 9;
            for (int n = 0; n < NF; n++) {
                memcpy(e.d, frames[n], 9);
                hs_relay_event(&r, &e, &c, 1, &fl, 1000 + 20 * (uint32_t)n, &me, 0x4321, collect, 0);
            }
            CHECK_EQ(r.state, crypt ? HSRL_REFUSED : HSRL_SENDING);
            CHECK_EQ(r.why, crypt ? HSW_PRIV : HSW_OK);
            CHECK_EQ(npk > 0, !crypt);
            CHECK_EQ(hs_floor_owner(&fl, 1200), crypt ? HS_SIDE_NONE : HS_SIDE_RF);
        }
}

/* the frames of a call going out stop, and it is still received (a DMR call
 * that has to say again that it is clear): ended on the network after 1.5 s
 * and the channel let go, and when frames come back it goes on as another
 * call. Its IDs or a text are no voice: they do not keep it up */
static void breaks(void)
{
    struct nt_tx_ctx me;
    struct hs_cfg c;
    struct hs_rf_ev e;

    make_frames(0);
    me_of(&me, HSN_DMR);
    cfg_of(&c, HSN_DMR, HSM_DMR);
    for (int on = 0; on < 3; on++) {    /* gone; still received; and encrypted when it says something */
        struct hbp_dmrd d;
        uint32_t v, t = 1000, first;
        int at;

        hs_relay_init(&r);
        hs_floor_init(&fl, 3000);
        npk = 0;
        CHECK_EQ(hs_relay_tick(&r, &fl, 9000000, 1, collect, 0), 0);    /* no call: nothing */
        for (int n = 0; n < 8; n++) {
            memset(&e, 0, sizeof e);
            e.type = n == 0 ? HSE_BEGIN : n == 1 ? HSE_IDS : HSE_FRAME;
            e.a = n == 0 ? CALL_DMR : n == 1 ? CALL_GROUP : 1;
            e.src = n == 1 ? 3100001 : 0;
            e.dst = n == 1 ? 3100 : 0;
            e.n = 9;
            hs_relay_event(&r, &e, &c, 1, &fl, t += 20, &me, 0x1111, collect, 0);
            CHECK_EQ(hs_relay_tick(&r, &fl, t, 1, collect, 0), 0);
        }
        CHECK_EQ(npk, 3);               /* the header, two bursts */
        CHECK_EQ(hbp_parse(pk[0], pk_n[0], 317642401, &v, &d), HBP_DMRD);
        first = d.stream;
        for (uint32_t k = 20; k < 1500; k += 20) {
            CHECK_EQ(hs_relay_tick(&r, &fl, t + k, on > 0, collect, 0), 0);
            if (k == 1000) {
                e.type = HSE_IDS;
                e.a = CALL_GROUP;
                e.src = 3100001;
                e.dst = 3100;
                hs_relay_event(&r, &e, &c, 1, &fl, t + k, &me, 0x1111, collect, 0);
            }
        }
        CHECK_EQ(r.state, HSRL_SENDING);
        CHECK_EQ(npk, 3);
        CHECK_EQ(hs_relay_tick(&r, &fl, t += 1500, on > 0, collect, 0), 1);
        CHECK_EQ(npk, 4);
        CHECK_EQ(hbp_parse(pk[3], pk_n[3], 317642401, &v, &d), HBP_DMRD);
        CHECK_EQ(d.dtype, DMR_DT_TERMINATOR_LC);
        CHECK_EQ(r.state, on ? HSRL_HEARD : HSRL_IDLE);
        CHECK_EQ(hs_relay_tick(&r, &fl, t += 9000, on > 0, collect, 0), 0);     /* once */
        CHECK_EQ(hs_floor_owner(&fl, t), HS_SIDE_NONE);         /* nobody waits for it */
        at = npk;
        if (on == 2) {
            memset(&e, 0, sizeof e);
            e.type = HSE_IDS;
            e.a = CALL_GROUP | CALL_CRYPT;
            hs_relay_event(&r, &e, &c, 1, &fl, t, &me, 0x2222, collect, 0);
        }
        for (int n = 0; n < 6; n++) {
            memset(&e, 0, sizeof e);
            e.type = HSE_FRAME;
            e.a = 1;
            e.n = 9;
            hs_relay_event(&r, &e, &c, 1, &fl, t += 20, &me, 0x2222, collect, 0);
        }
        CHECK_EQ(r.state, on == 0 ? HSRL_IDLE : on == 1 ? HSRL_SENDING : HSRL_REFUSED);
        CHECK_EQ(npk, at + (on == 1 ? 3 : 0));
        if (on == 1) {                  /* another call, its IDs the same */
            CHECK_EQ(hbp_parse(pk[at], pk_n[at], 317642401, &v, &d), HBP_DMRD);
            CHECK_EQ(d.dtype, DMR_DT_VOICE_LC_HEADER);
            CHECK(d.stream != first);
            CHECK_EQ(d.src, 3100001u);
            CHECK_EQ(d.dst, 3100u);
        }
    }
}

int main(void)
{
    first_frame();
    breaks();
    turned_away();
    tuned_away();
    encrypted();
    struct hs_cfg c;
    struct nt_tx_ctx me;

    /* -- the ring: in order, full drops, the length kept to HSE_DATA */
    {
        struct hs_rf_ev e;
        uint8_t big[20];

        memset(big, 7, sizeof big);
        hs_rf_ring_init(&ring);
        CHECK_EQ(hs_rf_get(&ring, &e), 0);
        for (int i = 0; i < HS_RF_RING; i++)
            CHECK_EQ(hs_rf_put(&ring, HSE_IDS, i, (uint32_t)i, 0, 0, 0), 1);
        CHECK_EQ(hs_rf_put(&ring, HSE_END, 0, 0, 0, 0, 0), 0);
        CHECK_EQ(ring.lost, 1);
        for (int i = 0; i < HS_RF_RING; i++) {
            CHECK_EQ(hs_rf_get(&ring, &e), 1);
            CHECK_EQ(e.a, i);
            CHECK_EQ(e.src, (uint32_t)i);
        }
        CHECK_EQ(hs_rf_get(&ring, &e), 0);
        CHECK_EQ(hs_rf_put(&ring, HSE_FRAME, 1, 0, 0, big, 20), 1);
        CHECK_EQ(hs_rf_get(&ring, &e), 1);
        CHECK_EQ(e.n, HSE_DATA);
        hs_rf_ring_init(&ring);
    }

    /* -- D-STAR handheld -> DExtra: MY1/MY2 the handheld's, RPT1 ours */
    make_frames(1);
    me_of(&me, HSN_DEXTRA);
    cfg_of(&c, HSN_DEXTRA, HSM_DSTAR);
    hs_relay_init(&r);
    hs_floor_init(&fl, 3000);
    call(&c, &me, 1, CALL_DSTAR, 0, 0, 0, 0, "N0CALL  ", NF, 2, 1000);
    CHECK_EQ(r.why, HSW_OK);
    CHECK_EQ(r.sent, 1);
    CHECK_EQ(r.frames, NF);
    CHECK_EQ(npk, 1 + NF);
    {
        char call8[DEXTRA_CALL_LEN + 1];
        int last_n = 0;

        dextra_call8("W1BAW", call8);
        for (int i = 0; i < npk; i++) {
            struct dsvt v;
            enum dextra_kind k = dextra_parse(pk[i], pk_n[i], call8, 'C', &v);

            if (i == 0) {
                CHECK_EQ(k, DX_HEADER);
                CHECK(!memcmp(v.hdr + 3, "XRF012 C", 8));   /* RPT2: the reflector */
                CHECK(!memcmp(v.hdr + 11, "W1BAW  B", 8));  /* RPT1: the hotspot */
                CHECK(!memcmp(v.hdr + 19, "CQCQCQ  ", 8));
                CHECK(!memcmp(v.hdr + 27, "N0CALL  ", 8));  /* MY1: the handheld */
                CHECK(!memcmp(v.hdr + 35, "ID51", 4));      /* MY2 */
            } else {
                CHECK_EQ(k, DX_VOICE);
                CHECK(!memcmp(v.ambe, frames[i - 1], 9));
                last_n += v.last;
            }
        }
        CHECK_EQ(last_n, 1);
    }
    /* the floor: the RF side's for the hang time after its end */
    CHECK_EQ(hs_floor_owner(&fl, 1000 + 20 * NF + 100), HS_SIDE_RF);
    CHECK_EQ(hs_floor_take(&fl, HS_SIDE_NET, 1000 + 20 * NF + 100), 0);
    CHECK_EQ(hs_floor_take(&fl, HS_SIDE_NET, 1000 + 20 * NF + 6000), 1);
    /* ... so an RF call now, while the network has it: refused, nothing sent */
    call(&c, &me, 1, CALL_DSTAR, 0, 0, 0, 0, "N0CALL", NF, 2, 1000 + 20 * NF + 6100);
    CHECK_EQ(r.why, HSW_FLOOR);
    CHECK_EQ(npk, 0);
    hs_floor_init(&fl, 3000);
    /* no call heard (a late entry): not sent with someone else's */
    call(&c, &me, 1, CALL_DSTAR, 0, 0, 0, 0, 0, NF, 2, 50000);
    CHECK_EQ(r.why, HSW_NO_ID);
    CHECK_EQ(npk, 0);
    /* RELAY off; the mode off; not linked; the hotspot off */
    c.relay = 0;
    call(&c, &me, 1, CALL_DSTAR, 0, 0, 0, 0, "N0CALL", NF, 2, 60000);
    CHECK_EQ(r.why, HSW_RELAY_OFF);
    CHECK_EQ(npk, 0);
    c.relay = 2;                        /* only exactly 1 is on */
    call(&c, &me, 1, CALL_DSTAR, 0, 0, 0, 0, "N0CALL", NF, 2, 61000);
    CHECK_EQ(r.why, HSW_RELAY_OFF);
    c.relay = 1;
    c.rf_modes = HSM_BIT(HSM_DMR);
    call(&c, &me, 1, CALL_DSTAR, 0, 0, 0, 0, "N0CALL", NF, 2, 62000);
    CHECK_EQ(r.why, HSW_MODE_OFF);
    CHECK_EQ(npk, 0);
    c.rf_modes = HSM_BIT(HSM_DSTAR);
    call(&c, &me, 0, CALL_DSTAR, 0, 0, 0, 0, "N0CALL", NF, 2, 63000);
    CHECK_EQ(r.why, HSW_NO_NET);
    c.on = 0;
    call(&c, &me, 1, CALL_DSTAR, 0, 0, 0, 0, "N0CALL", NF, 2, 64000);
    CHECK_EQ(r.why, HSW_OFF);
    CHECK_EQ(npk, 0);
    c.on = 1;
    /* a frame of another codec than the call's: not passed on */
    call(&c, &me, 1, CALL_DSTAR, 0, 0, 0, 0, "N0CALL", NF, 1, 65000);
    CHECK_EQ(r.why, HSW_BAD_MODE);
    CHECK_EQ(npk, 0);

    /* -- DMR handheld -> DMR: its source and talk group */
    make_frames(0);
    me_of(&me, HSN_DMR);
    cfg_of(&c, HSN_DMR, HSM_DMR);
    hs_floor_init(&fl, 3000);
    call(&c, &me, 1, CALL_DMR, 1, 1, 3100001, 3100, 0, 6, 1, 70000);
    CHECK_EQ(r.why, HSW_OK);
    CHECK_EQ(npk, 2 + 2);               /* header, 2 bursts, terminator */
    for (int i = 0; i < npk; i++) {
        struct hbp_dmrd d;
        uint32_t v;

        CHECK_EQ(hbp_parse(pk[i], pk_n[i], 317642401, &v, &d), HBP_DMRD);
        CHECK_EQ(d.src, 3100001);
        CHECK_EQ(d.dst, 3100);
        CHECK_EQ(d.priv, 0);
        CHECK_EQ(d.rptr, 317642401);
    }
    {   /* the frames arrive as sent */
        uint8_t f[3][9];
        uint32_t s = 0, t = 0;
        int g = 0, n = 0;

        for (int i = 1; i < 3; i++) {
            struct hbp_dmrd d;
            uint32_t v;

            hbp_parse(pk[i], pk_n[i], 317642401, &v, &d);
            CHECK_EQ(hs_dmr_rx(d.burst, d.frame_type, d.dtype, f, &s, &t, &g), HSD_VOICE);
            for (int j = 0; j < 3; j++, n++)
                CHECK(!memcmp(f[j], frames[n], 9));
        }
    }
    /* a private call: to that ID, private */
    hs_floor_init(&fl, 3000);
    call(&c, &me, 1, CALL_DMR, 1, 0, 3100001, 3100002, 0, 3, 1, 80000);
    CHECK_EQ(r.why, HSW_OK);
    {
        struct hbp_dmrd d;
        uint32_t v;

        CHECK_EQ(hbp_parse(pk[0], pk_n[0], 317642401, &v, &d), HBP_DMRD);
        CHECK_EQ(d.dst, 3100002);
        CHECK_EQ(d.priv, 1);
    }
    /* no IDs heard yet at the first frame: the operator's ID and SETUP's TG */
    hs_floor_init(&fl, 3000);
    call(&c, &me, 1, CALL_DMR, 0, 0, 0, 0, 0, 3, 1, 90000);
    CHECK_EQ(r.why, HSW_OK);
    {
        struct hbp_dmrd d;
        uint32_t v;

        CHECK_EQ(hbp_parse(pk[0], pk_n[0], 317642401, &v, &d), HBP_DMRD);
        CHECK_EQ(d.src, 3176424);
        CHECK_EQ(d.dst, 91);
        CHECK_EQ(d.priv, 0);
    }
    /* ... and no TG set either: refused */
    me.dst = 0;
    hs_floor_init(&fl, 3000);
    call(&c, &me, 1, CALL_DMR, 0, 0, 0, 0, 0, 3, 1, 95000);
    CHECK_EQ(r.why, HSW_NO_ID);
    CHECK_EQ(npk, 0);
    me.dst = 91;

    /* -- cross-mode, same codec: a YSF handheld to the DMR network: our ID, SETUP's TG */
    cfg_of(&c, HSN_DMR, HSM_YSF);
    hs_floor_init(&fl, 3000);
    call(&c, &me, 1, CALL_YSF, 0, 0, 0, 0, "N0CALL", 3, 1, 100000);
    CHECK_EQ(r.why, HSW_OK);
    CHECK_EQ(r.to_mode, HSM_DMR);
    CHECK_EQ(npk, 3);
    {
        struct hbp_dmrd d;
        uint32_t v, s = 0, t = 0;
        uint8_t f[3][9];
        int g = 0;

        CHECK_EQ(hbp_parse(pk[1], pk_n[1], 317642401, &v, &d), HBP_DMRD);
        CHECK_EQ(d.src, 3176424);
        CHECK_EQ(d.dst, 91);
        CHECK_EQ(hs_dmr_rx(d.burst, d.frame_type, d.dtype, f, &s, &t, &g), HSD_VOICE);
        for (int j = 0; j < 3; j++)
            CHECK(!memcmp(f[j], frames[j], 9));
    }
    /* NXDN to DMR the same way */
    cfg_of(&c, HSN_DMR, HSM_NXDN);
    hs_floor_init(&fl, 3000);
    call(&c, &me, 1, CALL_NXDN48, 1, 1, 100, 200, 0, 3, 1, 110000);
    CHECK_EQ(r.why, HSW_OK);
    /* D-STAR, P25 or M17 to DMR: another codec */
    cfg_of(&c, HSN_DMR, HSM_DSTAR);
    call(&c, &me, 1, CALL_DSTAR, 0, 0, 0, 0, "N0CALL", 3, 2, 120000);
    CHECK_EQ(r.why, HSW_CODEC);
    CHECK_EQ(npk, 0);
    cfg_of(&c, HSN_DMR, HSM_P25);
    call(&c, &me, 1, CALL_P25, 1, 1, 100, 200, 0, 3, 3, 121000);
    CHECK_EQ(r.why, HSW_CODEC);
    CHECK_EQ(npk, 0);

    /* -- YSF handheld -> YSF: its call as the source; DMR -> YSF: ours */
    me_of(&me, HSN_YSF);
    cfg_of(&c, HSN_YSF, HSM_YSF);
    hs_floor_init(&fl, 3000);
    call(&c, &me, 1, CALL_YSF, 0, 0, 0, 0, "N0CALL    ", 5, 1, 130000);
    CHECK_EQ(r.why, HSW_OK);
    CHECK_EQ(npk, 3);
    {
        char room[YSFN_CALL + 1], src[11];
        struct ysfn_data d;
        uint8_t v[5][9];
        int h = 0, t = 0;

        CHECK_EQ(ysfn_parse(pk[0], pk_n[0], room, &d), YSFN_DATA);
        CHECK_STR(d.gw, "W1BAW");
        CHECK_STR(d.src, "N0CALL");
        hs_ysf_rx(hs_ysf_rx_get(), d.frame, v, src, &h, &t);
        CHECK_EQ(h, 1);
        CHECK_STR(src, "N0CALL");
        CHECK_EQ(ysfn_parse(pk[1], pk_n[1], room, &d), YSFN_DATA);
        CHECK_EQ(hs_ysf_rx(hs_ysf_rx_get(), d.frame, v, src, &h, &t), 5);
        for (int j = 0; j < 5; j++)
            CHECK(!memcmp(v[j], frames[j], 9));
    }
    cfg_of(&c, HSN_YSF, HSM_DMR);
    hs_floor_init(&fl, 3000);
    call(&c, &me, 1, CALL_DMR, 1, 1, 3100001, 3100, 0, 5, 1, 140000);
    CHECK_EQ(r.why, HSW_OK);
    {
        char room[YSFN_CALL + 1];
        struct ysfn_data d;

        CHECK_EQ(ysfn_parse(pk[0], pk_n[0], room, &d), YSFN_DATA);
        CHECK_STR(d.src, "W1BAW");
    }

    /* -- M17 handheld -> M17: its call */
    me_of(&me, HSN_M17);
    cfg_of(&c, HSN_M17, HSM_M17);
    hs_floor_init(&fl, 3000);
    call(&c, &me, 1, CALL_M17, 0, 0, 0, 0, "N0CALL", 4, 4, 150000);
    CHECK_EQ(r.why, HSW_OK);
    CHECK_EQ(npk, 2);
    {
        struct m17n_stream s;
        char src[10];

        CHECK_EQ(m17n_parse(pk[0], pk_n[0], &s), M17N_STREAM);
        hs_m17_src(s.lich, src);
        CHECK_STR(src, "N0CALL");
        CHECK(!memcmp(s.payload, frames[0], 8));
        CHECK(!memcmp(s.payload + 8, frames[1], 8));
        CHECK_EQ(m17n_parse(pk[1], pk_n[1], &s), M17N_STREAM);
        CHECK_EQ(s.last, 1);
    }
    /* no source call: refused */
    hs_floor_init(&fl, 3000);
    call(&c, &me, 1, CALL_M17, 0, 0, 0, 0, 0, 4, 4, 160000);
    CHECK_EQ(r.why, HSW_NO_ID);
    CHECK_EQ(npk, 0);

    /* -- a call with no end, then another: the first ended first */
    me_of(&me, HSN_DMR);
    cfg_of(&c, HSN_DMR, HSM_DMR);
    hs_floor_init(&fl, 3000);
    hs_relay_init(&r);
    npk = 0;
    {
        struct hs_rf_ev e;

        hs_rf_put(&ring, HSE_BEGIN, CALL_DMR, 0, 0, 0, 0);
        hs_rf_put(&ring, HSE_IDS, CALL_GROUP, 3100001, 3100, 0, 0);
        hs_rf_put(&ring, HSE_FRAME, 1, 0, 0, frames[0], 9);
        while (hs_rf_get(&ring, &e))
            CHECK_EQ(hs_relay_event(&r, &e, &c, 1, &fl, 170000, &me, 1, collect, 0), e.type == HSE_BEGIN);
        CHECK_EQ(npk, 1);               /* the header */
        hs_relay_lost(&r, &fl, 172000, collect, 0);
        CHECK_EQ(npk, 3);               /* the padded burst, the terminator */
        CHECK_EQ(r.state, HSRL_IDLE);
        /* an unknown mode's call (dPMR's): no reply counted */
        hs_rf_put(&ring, HSE_BEGIN, 0x55, 0, 0, 0, 0);
        CHECK_EQ(hs_rf_get(&ring, &e), 1);
        CHECK_EQ(hs_relay_event(&r, &e, &c, 1, &fl, 180000, &me, 1, collect, 0), 0);
    }
    /* the network side: NO_ID and FLOOR have their words */
    CHECK(hs_why_text(HSW_NO_ID)[0] != '?');
    CHECK(hs_why_text(HSW_FLOOR)[0] != '?');
    return check_done("test_hs_relay");
}
