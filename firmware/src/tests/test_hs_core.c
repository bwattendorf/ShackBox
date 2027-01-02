/* hs_core.c: the hotspot's routing, its one channel, the calls heard and
 * the DMR IDs. Callsigns and IDs are placeholders. */
#include "host.h"
#include "../app/hs_core.c"
#include "../app/hs_air.c"             /* the lock (hotspot_tx.h, hotspot_tx_unlocked) */

static struct hs_cfg cfg(int net, unsigned modes)
{
    struct hs_cfg c = { 0 };

    c.on = 1;
    c.rf_modes = (uint8_t)modes;
    c.net = (uint8_t)net;
    c.relay = 1;
    c.rf_tx_mode = HSM_DMR;
    return c;
}

static void codecs(void)
{
    CHECK_EQ(hs_codec_of(HSM_DMR), HSC_AMBE2);
    CHECK_EQ(hs_codec_of(HSM_YSF), HSC_AMBE2);
    CHECK_EQ(hs_codec_of(HSM_NXDN), HSC_AMBE2);
    CHECK_EQ(hs_codec_of(HSM_DSTAR), HSC_DSTAR);
    CHECK_EQ(hs_codec_of(HSM_P25), HSC_IMBE);
    CHECK_EQ(hs_codec_of(HSM_M17), HSC_C2);
    CHECK_EQ(hs_codec_of(-1), HSC_NONE);
    CHECK_EQ(hs_codec_of(HSM_N), HSC_NONE);
    /* the call display's codes both ways */
    for (int m = 0; m < HSM_N; m++)
        CHECK_EQ(hs_mode_of_call(hs_call_mode(m)), m);
    CHECK_EQ(hs_mode_of_call(CALL_NXDN96), HSM_NXDN);
    CHECK_EQ(hs_mode_of_call(0x7F), -1);
    CHECK_EQ(hs_call_mode(HSM_N), -1);
    {   /* plain FM (hs_fm.h): a call from RF to every network that takes voice,
           converted; its own switch; never a mode to send in */
        static const uint8_t nets[] = { HSN_DMR, HSN_YSF, HSN_M17, HSN_DEXTRA };
        struct hs_cfg f;

        memset(&f, 0, sizeof f);
        f.on = f.relay = f.xcode = f.rf_tx = f.tx_unlocked = 1;
        f.rf_modes = HSM_BIT(HSM_FM);
        CHECK_EQ(hs_mode_of_call(HS_CALL_FM), HSM_FM);
        CHECK_EQ(hs_codec_of(HSM_FM), HSC_PCM);
        CHECK_STR(hs_mode_name(HSM_FM), "FM");
        CHECK(HSM_FM > HSM_N && HSM_FM < 8);
        for (unsigned i = 0; i < sizeof nets; i++) {
            f.net = nets[i];
            f.rf_tx_mode = HSM_DMR;
            CHECK_EQ(hs_route_rf(&f, HSM_FM, 1).why, HSW_OK);
            CHECK_EQ(hs_route_rf(&f, HSM_FM, 1).how, HSR_TRANSCODE);
            CHECK_EQ(hs_route_rf(&f, HSM_DMR, 1).why, HSW_MODE_OFF);
            CHECK_EQ(hs_route_net(&f).why, HSW_MODE_OFF);
            f.rf_tx_mode = HSM_FM;
            CHECK_EQ(hs_route_net(&f).why, HSW_TX_LOCKED);  /* FM OUT: its own lock (test_hs_fm_out.c) */
            f.fm_unlocked = 1;
            CHECK_EQ(hs_route_net(&f).why, HSW_OK);
            f.rf_auto = 1;
            CHECK_EQ(hs_route_net(&f).why, HSW_BAD_MODE);
            f.rf_auto = f.fm_unlocked = 0;
            f.xcode = 0;
            CHECK_EQ(hs_route_rf(&f, HSM_FM, 1).why, HSW_CODEC);
            f.xcode = 1;
            f.relay = 0;
            CHECK_EQ(hs_route_rf(&f, HSM_FM, 1).why, HSW_RELAY_OFF);
            f.relay = 1;
            f.rf_modes = HSM_ALL;
            CHECK_EQ(hs_route_rf(&f, HSM_FM, 1).why, HSW_MODE_OFF);
            f.rf_modes = HSM_BIT(HSM_FM);
        }
    }
    CHECK_STR(hs_mode_name(HSM_M17), "M17");
    CHECK_STR(hs_mode_name(9), "?");
    CHECK_EQ(hs_net_mode(HSN_DMR), HSM_DMR);
    CHECK_EQ(hs_net_mode(HSN_YSF), HSM_YSF);
    CHECK_EQ(hs_net_mode(HSN_M17), HSM_M17);
    CHECK_EQ(hs_net_mode(HSN_DEXTRA), HSM_DSTAR);
    CHECK_EQ(hs_net_mode(HSN_OFF), -1);
    CHECK_STR(hs_net_name(HSN_OFF), "off");
    CHECK_STR(hs_why_text(HSW_OK), "");
    CHECK_STR(hs_why_text(99), "?");
}

static void rf_routes(void)
{
    struct hs_cfg c = cfg(HSN_DMR, HSM_ALL);
    struct hs_route r;

    /* same mode */
    r = hs_route_rf(&c, HSM_DMR, 1);
    CHECK_EQ(r.why, HSW_OK);
    CHECK_EQ(r.how, HSR_SAME);
    CHECK_EQ(r.to_mode, HSM_DMR);
    /* same codec: reframed (YSF and NXDN to a DMR network) */
    r = hs_route_rf(&c, HSM_YSF, 1);
    CHECK_EQ(r.how, HSR_REFRAME);
    CHECK_EQ(r.to_mode, HSM_DMR);
    r = hs_route_rf(&c, HSM_NXDN, 1);
    CHECK_EQ(r.how, HSR_REFRAME);
    /* different codecs: not relayed */
    for (int m = 0; m < HSM_N; m++) {
        if (hs_codec_of(m) == HSC_AMBE2)
            continue;
        r = hs_route_rf(&c, m, 1);
        CHECK_EQ(r.why, HSW_CODEC);
        CHECK_EQ(r.how, HSR_NONE);
    }
    /* a YSF network takes DMR and NXDN reframed */
    c = cfg(HSN_YSF, HSM_ALL);
    CHECK_EQ(hs_route_rf(&c, HSM_DMR, 1).how, HSR_REFRAME);
    CHECK_EQ(hs_route_rf(&c, HSM_YSF, 1).how, HSR_SAME);
    CHECK_EQ(hs_route_rf(&c, HSM_M17, 1).why, HSW_CODEC);
    /* M17 and D-STAR only their own */
    c = cfg(HSN_M17, HSM_ALL);
    CHECK_EQ(hs_route_rf(&c, HSM_M17, 1).how, HSR_SAME);
    CHECK_EQ(hs_route_rf(&c, HSM_DMR, 1).why, HSW_CODEC);
    c = cfg(HSN_DEXTRA, HSM_ALL);
    CHECK_EQ(hs_route_rf(&c, HSM_DSTAR, 1).how, HSR_SAME);
    CHECK_EQ(hs_route_rf(&c, HSM_YSF, 1).why, HSW_CODEC);
    /* XCODE on: every other-codec pair transcoded, same-codec ones as before */
    for (int n = HSN_DMR; n < HSN_N; n++) {
        c = cfg(n, HSM_ALL);
        c.xcode = 1;
        for (int m = 0; m < HSM_N; m++) {
            r = hs_route_rf(&c, m, 1);
            CHECK_EQ(r.why, HSW_OK);
            CHECK_EQ(r.how == HSR_TRANSCODE, hs_codec_of(m) != hs_codec_of(hs_net_mode(n)));
        }
        c.xcode = 2;                    /* only exactly 1 */
        CHECK_EQ(hs_route_rf(&c, HSM_P25, 1).why, HSW_CODEC);
    }

    /* what stops it, in order */
    c = cfg(HSN_DMR, HSM_BIT(HSM_DMR));
    CHECK_EQ(hs_route_rf(&c, HSM_YSF, 1).why, HSW_MODE_OFF);
    CHECK_EQ(hs_route_rf(&c, HSM_DMR, 0).why, HSW_NO_NET);
    CHECK_EQ(hs_route_rf(&c, HSM_N, 1).why, HSW_BAD_MODE);
    c.relay = 0;
    CHECK_EQ(hs_route_rf(&c, HSM_DMR, 1).why, HSW_RELAY_OFF);
    CHECK_EQ(hs_route_rf(&c, HSM_DMR, 1).how, HSR_NONE);
    c.relay = 2;                        /* only exactly 1 is on */
    CHECK_EQ(hs_route_rf(&c, HSM_DMR, 1).why, HSW_RELAY_OFF);
    c.relay = 1;
    c.on = 0;
    CHECK_EQ(hs_route_rf(&c, HSM_DMR, 1).why, HSW_OFF);
    c = cfg(HSN_OFF, HSM_ALL);
    CHECK_EQ(hs_route_rf(&c, HSM_DMR, 1).why, HSW_NO_NET);
    /* the radio on another frequency than FREQ: nothing heard there is sent,
     * same codec or transcoded; the way to the air is not this one's to stop */
    for (int n = HSN_DMR; n < HSN_N; n++)
        for (int m = 0; m < HSM_N; m++) {
            c = cfg(n, HSM_ALL);
            c.xcode = 1;
            c.off_freq = 1;
            r = hs_route_rf(&c, m, 1);
            CHECK_EQ(r.why, HSW_OFF_FREQ);
            CHECK_EQ(r.how, HSR_NONE);
            c.relay = 0;
            CHECK_EQ(hs_route_rf(&c, m, 1).why, HSW_RELAY_OFF);
        }
    CHECK_STR(hs_why_text(HSW_OFF_FREQ), "the radio is not on the hotspot FREQ");
}

static void net_routes(void)
{
    struct hs_cfg c = cfg(HSN_DMR, HSM_ALL);
    struct hs_route r;

    /* the default: heard, never on the air */
    r = hs_route_net(&c);
    CHECK_EQ(r.why, HSW_RF_TX_OFF);
    CHECK_EQ(r.how, HSR_NONE);
    /* asked for, still locked */
    c.rf_tx = 1;
    r = hs_route_net(&c);
    CHECK_EQ(r.why, HSW_TX_LOCKED);
    CHECK_EQ(r.how, HSR_NONE);
    /* the firmware's own lock (hotspot_tx.h): shut, so asked for, never on the air */
    CHECK_EQ(GEN_TX_BENCH_HOTSPOT, 0);
    CHECK(HS_TX_LOCKED);
    c.tx_unlocked = (uint8_t)hotspot_tx_unlocked();
    CHECK_EQ(hs_route_net(&c).why, HSW_TX_LOCKED);
    for (int n = HSN_DMR; n < HSN_N; n++) {
        struct hs_cfg d = cfg(n, HSM_ALL);

        d.rf_tx = 1;
        d.tx_unlocked = (uint8_t)hotspot_tx_unlocked();
        CHECK_EQ(hs_route_net(&d).how, HSR_NONE);
    }
    c.tx_unlocked = 2;                  /* only exactly 1 opens it */
    CHECK_EQ(hs_route_net(&c).why, HSW_TX_LOCKED);
    /* unlocked (a bench build): DMR to DMR, YSF reframed */
    c.tx_unlocked = 1;
    r = hs_route_net(&c);
    CHECK_EQ(r.why, HSW_OK);
    CHECK_EQ(r.how, HSR_SAME);
    c.rf_tx_mode = HSM_YSF;
    CHECK_EQ(hs_route_net(&c).how, HSR_REFRAME);
    c.rf_tx_mode = HSM_DSTAR;
    CHECK_EQ(hs_route_net(&c).why, HSW_CODEC);
    c.xcode = 1;                        /* XCODE on: transcoded, still behind the lock */
    CHECK_EQ(hs_route_net(&c).how, HSR_TRANSCODE);
    c.rf_tx_mode = HSM_P25;
    CHECK_EQ(hs_route_net(&c).how, HSR_TRANSCODE);
    c.tx_unlocked = 0;
    CHECK_EQ(hs_route_net(&c).why, HSW_TX_LOCKED);
    c.tx_unlocked = 1;
    c.xcode = 0;
    c.rf_tx_mode = HSM_DSTAR;
    c.rf_tx_mode = HSM_YSF;
    c.rf_modes = HSM_BIT(HSM_DMR);      /* the mode on the air must be on */
    CHECK_EQ(hs_route_net(&c).why, HSW_MODE_OFF);
    c.rf_modes = HSM_ALL;
    c.rf_tx_mode = 77;
    CHECK_EQ(hs_route_net(&c).why, HSW_BAD_MODE);
    c.rf_tx_mode = HSM_DMR;
    c.on = 0;
    CHECK_EQ(hs_route_net(&c).why, HSW_OFF);
    c = cfg(HSN_OFF, HSM_ALL);
    CHECK_EQ(hs_route_net(&c).why, HSW_NO_NET);
    /* the lock is checked whatever else is set: no setting reaches HSW_OK
     * while it is shut */
    for (int net = 0; net < HSN_N; net++)
        for (int m = 0; m < HSM_N; m++) {
            c = cfg(net, HSM_ALL);
            c.rf_tx = 1;
            c.rf_tx_mode = (uint8_t)m;
            c.tx_unlocked = 0;
            CHECK(hs_route_net(&c).why != HSW_OK);
        }
}

/* P25 and NXDN reflectors: only what is shown to be right goes over them */
static void unproven(void)
{
    struct hs_cfg c = cfg(HSN_P25, HSM_ALL);

    for (int n = HSN_OFF; n < HSN_N; n++) {
        CHECK_EQ(hs_net_voice(n, HS_FROM_NET), hs_net_mode(n));
        CHECK_EQ(hs_net_voice(n, HS_TO_NET), hs_net_mode(n));
    }
    CHECK_EQ(hs_net_mode(HSN_P25), -1);
    CHECK_EQ(hs_net_mode(HSN_NXDN), -1);
    CHECK_EQ(hs_net_voice(HSN_DMR, 2), -1);
    /* as the firmware starts: a P25 reflector is heard, nothing is sent to
     * one; NXDN neither */
    CHECK_EQ(hs_net_voice(HSN_P25, HS_FROM_NET), HSM_P25);
    CHECK_EQ(hs_net_voice(HSN_P25, HS_TO_NET), -1);
    CHECK_EQ(hs_net_voice(HSN_NXDN, HS_FROM_NET), -1);
    CHECK_EQ(hs_net_voice(HSN_NXDN, HS_TO_NET), -1);
    c.xcode = 1;
    c.rf_tx = 1;
    for (int n = HSN_P25; n <= HSN_NXDN; n++)
        for (int m = 0; m < HSM_N; m++) {
            c.net = (uint8_t)n;
            CHECK_EQ(hs_route_rf(&c, m, 1).why, HSW_NOT_PROVEN);
            CHECK_EQ(hs_route_rf(&c, m, 1).how, HSR_NONE);
            CHECK_EQ(hs_route_rf(&c, m, 0).why, HSW_NO_NET);
            c.rf_tx_mode = (uint8_t)m;
            CHECK_EQ(hs_route_net(&c).why, n == HSN_P25 ? HSW_TX_LOCKED : HSW_NOT_PROVEN);
        }
    CHECK_STR(hs_why_text(HSW_NOT_PROVEN), "not proven on this network yet");
    /* P25 to the air: the same bench lock as every network */
    c.net = HSN_P25;
    c.tx_unlocked = 1;
    c.rf_tx_mode = HSM_P25;
    CHECK_EQ(hs_route_net(&c).how, HSR_SAME);
    c.rf_tx_mode = HSM_DMR;
    CHECK_EQ(hs_route_net(&c).how, HSR_TRANSCODE);
    c.xcode = 0;
    CHECK_EQ(hs_route_net(&c).why, HSW_CODEC);
    /* opened (a bench test): by exactly 1, one way of one network */
    hs_net_proven(HSN_P25, HS_TO_NET, 2);
    CHECK_EQ(hs_net_voice(HSN_P25, HS_TO_NET), -1);
    hs_net_proven(HSN_P25, HS_TO_NET, 1);
    CHECK_EQ(hs_route_rf(&c, HSM_P25, 1).how, HSR_SAME);
    CHECK_EQ(hs_route_rf(&c, HSM_DMR, 1).why, HSW_CODEC);
    CHECK_EQ(hs_net_voice(HSN_NXDN, HS_FROM_NET), -1);
    hs_net_proven(HSN_P25, HS_TO_NET, 0);
    CHECK_EQ(hs_route_rf(&c, HSM_P25, 1).why, HSW_NOT_PROVEN);
    hs_net_proven(HSN_NXDN, HS_FROM_NET, 1);
    CHECK_EQ(hs_net_voice(HSN_NXDN, HS_FROM_NET), HSM_NXDN);
    hs_net_proven(HSN_NXDN, HS_FROM_NET, 0);
    CHECK_EQ(hs_net_voice(HSN_NXDN, HS_FROM_NET), -1);
    /* nothing makes an NXDN reflector's packets: never open; no other net or way */
    hs_net_proven(HSN_NXDN, HS_TO_NET, 1);
    CHECK_EQ(hs_net_voice(HSN_NXDN, HS_TO_NET), -1);
    hs_net_proven(HSN_P25, 7, 0);
    hs_net_proven(HSN_DMR, HS_TO_NET, 0);
    CHECK_EQ(hs_net_voice(HSN_P25, HS_FROM_NET), HSM_P25);
    CHECK_EQ(hs_net_voice(HSN_DMR, HS_TO_NET), HSM_DMR);
}

static void floor_(void)
{
    struct hs_floor f;

    hs_floor_init(&f, 2000);
    CHECK_EQ(hs_floor_owner(&f, 0), HS_SIDE_NONE);
    CHECK(hs_floor_take(&f, HS_SIDE_RF, 100));
    CHECK(!hs_floor_take(&f, HS_SIDE_NET, 200));        /* the handheld has it */
    CHECK_EQ(f.refused, 1);
    CHECK(!hs_floor_take(&f, HS_SIDE_RF, 200));         /* one call at a time */
    hs_floor_frame(&f, HS_SIDE_RF, 1000);
    CHECK_EQ(hs_floor_owner(&f, 1000 + HS_FLOOR_LOST_MS - 1), HS_SIDE_RF);
    hs_floor_end(&f, HS_SIDE_RF, 1100);
    /* the hang time: the same side may start again, the other not */
    CHECK(!hs_floor_take(&f, HS_SIDE_NET, 1100 + 1999));
    CHECK(hs_floor_take(&f, HS_SIDE_RF, 1100 + 1999));
    hs_floor_end(&f, HS_SIDE_RF, 5000);
    CHECK_EQ(hs_floor_owner(&f, 7000), HS_SIDE_NONE);
    CHECK(hs_floor_take(&f, HS_SIDE_NET, 7000));
    /* frames stop with no end: lost after HS_FLOOR_LOST_MS, no hang */
    hs_floor_frame(&f, HS_SIDE_NET, 7100);
    hs_floor_frame(&f, HS_SIDE_RF, 9000);               /* not its call: no change */
    CHECK_EQ(hs_floor_owner(&f, 7100 + HS_FLOOR_LOST_MS - 1), HS_SIDE_NET);
    CHECK(hs_floor_take(&f, HS_SIDE_RF, 7100 + HS_FLOOR_LOST_MS));
    CHECK(!hs_floor_take(&f, HS_SIDE_NONE, 20000));
    CHECK(!hs_floor_take(&f, 9, 20000));
    /* the clock wrapping */
    hs_floor_init(&f, 500);
    CHECK(hs_floor_take(&f, HS_SIDE_NET, 0xFFFFFF00u));
    hs_floor_end(&f, HS_SIDE_NET, 0xFFFFFF00u);
    CHECK_EQ(hs_floor_owner(&f, 0x0), HS_SIDE_NET);       /* 256 ms on: still hanging */
    CHECK_EQ(hs_floor_owner(&f, 0x100), HS_SIDE_NONE);    /* 512 ms on: over */
}

static struct hs_heard who(const char *call, uint32_t id, int side)
{
    struct hs_heard h = { 0 };

    format(h.call, sizeof h.call, "%s", call);
    h.id = id;
    h.side = (uint8_t)side;
    h.mode = HSM_DMR;
    h.dst = 91;
    h.group = 1;
    return h;
}

static void heard(void)
{
    struct hs_heard_list l;
    struct hs_heard w;
    char t[20];

    hs_heard_clear(&l);
    w = who("N0CALL", 0, HS_SIDE_NET);
    hs_heard_start(&l, &w, 10);
    CHECK_EQ(l.n, 1);
    CHECK(l.h[0].active);
    CHECK_EQ(l.h[0].start_s, 10);
    hs_heard_touch(&l, 1, 12);
    CHECK_EQ(l.h[0].last_s, 12);
    hs_heard_touch(&l, 0, 13);
    CHECK(!l.h[0].active);
    hs_heard_touch(&l, 1, 30);          /* ended: no more */
    CHECK_EQ(l.h[0].last_s, 13);

    /* an ID with no call; a place; the same station again keeps its place */
    w = who("", 3100001, HS_SIDE_NET);
    hs_heard_start(&l, &w, 20);
    CHECK_EQ(l.n, 2);
    hs_heard_label(&l.h[0], t, sizeof t);
    CHECK_STR(t, "ID 3100001");
    CHECK(hs_heard_place(&l, 0, HSP_PREFIX, 42000000, -71000000));
    CHECK(hs_heard_place(&l, 0, HSP_CARD, 42500000, -71500000));
    CHECK(!hs_heard_place(&l, 0, HSP_PREFIX, 1, 1));      /* worse: not taken */
    CHECK_EQ(l.h[0].lat_e6, 42500000);
    CHECK(!hs_heard_place(&l, 0, HSP_SENT, 91000000, 0)); /* not a place */
    CHECK(!hs_heard_place(&l, 5, HSP_SENT, 0, 0));        /* no such entry */
    CHECK(!hs_heard_place(&l, 0, 9, 0, 0));
    w = who("N0CALL", 0, HS_SIDE_NET);
    hs_heard_start(&l, &w, 40);
    CHECK_EQ(l.n, 2);
    CHECK_STR(l.h[0].call, "N0CALL");
    CHECK_EQ(l.h[0].start_s, 40);
    CHECK(!l.h[1].active);
    w = who("", 3100001, HS_SIDE_NET);
    hs_heard_start(&l, &w, 50);
    CHECK_EQ(l.h[0].pos_src, HSP_CARD);                 /* kept */
    CHECK_EQ(l.h[0].lon_e6, -71500000);
    CHECK(!l.h[1].active);                              /* one call at a time */
    /* the same call from the other side is another entry */
    w = who("N0CALL", 0, HS_SIDE_RF);
    hs_heard_start(&l, &w, 60);
    CHECK_EQ(l.n, 3);
    /* a call sent with its own place replaces a worse one */
    w = who("", 3100001, HS_SIDE_NET);
    w.pos_src = HSP_SENT;
    w.lat_e6 = 1000000;
    hs_heard_start(&l, &w, 70);
    CHECK_EQ(l.h[0].pos_src, HSP_SENT);
    CHECK_EQ(l.h[0].lat_e6, 1000000);

    /* full: the oldest goes */
    hs_heard_clear(&l);
    for (int i = 0; i < HS_HEARD_N + 5; i++) {
        char c[12];

        format(c, sizeof c, "K1AB%c", 'A' + i);
        w = who(c, 0, HS_SIDE_RF);
        hs_heard_start(&l, &w, (uint32_t)i);
    }
    CHECK_EQ(l.n, HS_HEARD_N);
    CHECK_STR(l.h[0].call, "K1ABQ");
    CHECK_STR(l.h[HS_HEARD_N - 1].call, "K1ABF");
    /* a name typed too long is cut, ended */
    w = who("K1ABC", 0, HS_SIDE_RF);
    memset(w.name, 'x', sizeof w.name);
    hs_heard_start(&l, &w, 99);
    CHECK_EQ(strlen(l.h[0].name), HS_NAME_LEN - 1);
    uint32_t s = l.seq;
    hs_heard_touch(&l, 0, 100);
    CHECK(l.seq != s);
}

static void dmr_ids(void)
{
    CHECK(hs_dmr_id_ok(1));
    CHECK(hs_dmr_id_ok(16776415));
    CHECK(!hs_dmr_id_ok(0));
    CHECK(!hs_dmr_id_ok(16776416));
    CHECK_EQ(hs_dmr_hotspot_id(3100001, 0), 3100001);
    CHECK_EQ(hs_dmr_hotspot_id(3100001, 1), 310000101);
    CHECK_EQ(hs_dmr_hotspot_id(3100001, 99), 310000199);
    CHECK_EQ(hs_dmr_hotspot_id(3100001, 100), 0);
    CHECK_EQ(hs_dmr_hotspot_id(3100001, -1), 0);
    CHECK_EQ(hs_dmr_hotspot_id(0, 1), 0);
}

int main(void)
{
    codecs();
    rf_routes();
    net_routes();
    unproven();
    floor_();
    heard();
    dmr_ids();
    return check_done("test_hs_core");
}
