/* NET VOICE core (app/net_voice.c): names, readiness, the favorites file
 * and the recent list. Pure; no screen, radio, socket or card. */
#include "host.h"
#include "lib.h"
#include "net_voice.h"
#include "settings.h"
#include "hs_core.h"

static void cp(char *d, int size, const char *s)
{
    int i;
    for (i = 0; i < size - 1 && s[i]; i++)
        d[i] = s[i];
    d[i] = 0;
}

static struct nv_dest D(int net, const char *label, const char *host, const char *room)
{
    struct nv_dest d;
    memset(&d, 0, sizeof d);
    d.net = (uint8_t)net;
    cp(d.label, sizeof d.label, label);
    cp(d.host, sizeof d.host, host);
    cp(d.room, sizeof d.room, room);
    return d;
}

static void test_names(void)
{
    CHECK_EQ(nv_net_count(), NV_N);
    CHECK_STR(nv_net_name(NV_DSTAR), "D-STAR");
    CHECK_STR(nv_net_name(NV_DMR), "DMR");
    CHECK_STR(nv_net_name(NV_ALLSTAR), "AllStar");
    CHECK_STR(nv_net_name(NV_ECHOLINK), "EchoLink");
    CHECK_STR(nv_net_name(-1), "?");
    CHECK_STR(nv_net_name(NV_N), "?");

    /* a token to a net, case ignored, NUL- or length-ended */
    CHECK_EQ(nv_net_from_name("DMR", -1), NV_DMR);
    CHECK_EQ(nv_net_from_name("dmr", 3), NV_DMR);
    CHECK_EQ(nv_net_from_name("d-star", -1), NV_DSTAR);
    CHECK_EQ(nv_net_from_name("YSF ", 3), NV_YSF);     /* length cuts the space */
    CHECK_EQ(nv_net_from_name("YSFX", -1), -1);        /* not a prefix match */
    CHECK_EQ(nv_net_from_name("nope", -1), -1);
    CHECK_EQ(nv_net_from_name(0, -1), -1);

    /* the four carried by the hotspot map to its networks; the rest do not */
    CHECK_EQ(nv_net_hs(NV_DSTAR), HSN_DEXTRA);
    CHECK_EQ(nv_net_hs(NV_DMR), HSN_DMR);
    CHECK_EQ(nv_net_hs(NV_YSF), HSN_YSF);
    CHECK_EQ(nv_net_hs(NV_M17), HSN_M17);
    CHECK_EQ(nv_net_hs(NV_P25), HSN_P25);
    CHECK_EQ(nv_net_hs(NV_NXDN), HSN_NXDN);
    for (int n = -1; n <= NV_N; n++)            /* no sound: NXDN and what is not built */
        CHECK_EQ(nv_net_has_sound(n), n == NV_DSTAR || n == NV_DMR || n == NV_YSF || n == NV_M17 || n == NV_P25);
    CHECK_EQ(nv_net_hs(NV_ALLSTAR), -1);

    CHECK_EQ(nv_net_needs_dmr_id(NV_DMR), 1);
    CHECK_EQ(nv_net_needs_dmr_id(NV_DSTAR), 0);
}

static void test_ready(void)
{
    struct nv_caps caps = { .built = NV_BUILT_HOTSPOT };
    struct nv_inputs in;

    /* AllStar/EchoLink: nothing of the hotspot's, a view of their own; P25/NXDN link like the others */
    CHECK_EQ(nv_ready_of(&caps, 0, NV_P25), NV_NEED_WIFI);
    CHECK_EQ(nv_ready_of(&caps, 0, NV_NXDN), NV_NEED_WIFI);
    CHECK_EQ(nv_ready_of(&caps, 0, NV_ALLSTAR), NV_NOT_BUILT);
    CHECK_EQ(nv_ready_of(&caps, 0, NV_ECHOLINK), NV_NOT_BUILT);

    /* no Wi-Fi: every built one needs it first */
    memset(&in, 0, sizeof in);
    CHECK_EQ(nv_ready_of(&caps, &in, NV_DSTAR), NV_NEED_WIFI);
    CHECK_EQ(nv_ready_of(&caps, 0, NV_DSTAR), NV_NEED_WIFI);    /* null inputs = no Wi-Fi */

    /* Wi-Fi, no call */
    in.wifi_joined = 1;
    CHECK_EQ(nv_ready_of(&caps, &in, NV_DSTAR), NV_NEED_CALL);
    CHECK_EQ(nv_ready_of(&caps, &in, NV_DMR), NV_NEED_CALL);

    /* call, DMR still needs its ID; the others are ready */
    in.have_call = 1;
    CHECK_EQ(nv_ready_of(&caps, &in, NV_DSTAR), NV_READY);
    CHECK_EQ(nv_ready_of(&caps, &in, NV_YSF), NV_READY);
    CHECK_EQ(nv_ready_of(&caps, &in, NV_M17), NV_READY);
    CHECK_EQ(nv_ready_of(&caps, &in, NV_DMR), NV_NEED_DMR_ID);

    /* DMR ID set: DMR ready too */
    in.have_dmr_id = 1;
    CHECK_EQ(nv_ready_of(&caps, &in, NV_DMR), NV_READY);

    CHECK_EQ(nv_ready_of(&caps, &in, NV_P25), NV_READY);
    CHECK_EQ(nv_ready_of(&caps, &in, NV_ALLSTAR), NV_NOT_BUILT);
    /* a network's bit set: its tile turns ready with no change here */
    caps.built |= NV_BIT(NV_ALLSTAR);
    CHECK_EQ(nv_ready_of(&caps, &in, NV_ALLSTAR), NV_READY);

    CHECK_STR(nv_ready_text(NV_READY), "ready");
    CHECK_STR(nv_ready_text(NV_NOT_BUILT), "not built yet");
    CHECK_STR(nv_ready_text(NV_NEED_DMR_ID), "needs your DMR ID");
}

static void test_favs(void)
{
    struct nv_favs f;
    const char *text =
        "# my rooms\n"
        "\n"
        "DMR;Local TG;brandmeister;31665\n"
        "  ysf ; America Link ; dvref ; US-AmericaLink \n"   /* spaces trimmed, case */
        "bogus line with no net\n"                           /* bad: unknown net */
        "M17;only three;fields\n"                            /* bad: 3 fields */
        "D-STAR;RefA;xrf012;A\r\n";                          /* CRLF trimmed */
    char out[512];
    struct nv_favs g;

    nv_favs_clear(&f);
    CHECK_EQ(nv_favs_parse(&f, text, (int)strlen(text)), 3);
    CHECK_EQ(f.bad, 2);
    CHECK_EQ(f.v[0].net, NV_DMR);
    CHECK_STR(f.v[0].label, "Local TG");
    CHECK_STR(f.v[0].host, "brandmeister");
    CHECK_STR(f.v[0].room, "31665");
    CHECK_EQ(f.v[1].net, NV_YSF);
    CHECK_STR(f.v[1].label, "America Link");       /* inner spaces kept, ends trimmed */
    CHECK_STR(f.v[1].host, "dvref");
    CHECK_STR(f.v[1].room, "US-AmericaLink");
    CHECK_EQ(f.v[2].net, NV_DSTAR);
    CHECK_STR(f.v[2].room, "A");

    /* round trip: write then parse gives the same three */
    CHECK(nv_favs_write(&f, out, sizeof out) > 0);
    CHECK_EQ(nv_favs_parse(&g, out, (int)strlen(out)), 3);
    CHECK_EQ(g.bad, 0);
    CHECK(nv_dest_same(&g.v[0], &f.v[0]));
    CHECK(nv_dest_same(&g.v[2], &f.v[2]));

    /* empty / null never crash */
    CHECK_EQ(nv_favs_parse(&f, 0, 0), 0);
    CHECK_EQ(nv_favs_parse(&f, "", 0), 0);
}

static void test_fav_edit(void)
{
    struct nv_favs f;
    struct nv_dest a = D(NV_YSF, "Room", "dvref", "US");
    struct nv_dest b = D(NV_YSF, "Room again", "DVREF", "us");  /* same room, other case */
    struct nv_dest c = D(NV_DMR, "TG", "bm", "91");
    int i;

    nv_favs_clear(&f);
    CHECK_EQ(nv_fav_add(&f, &a), 0);
    CHECK_EQ(nv_fav_add(&f, &b), 1);       /* already there (case-insensitive) */
    CHECK_EQ(f.n, 1);
    CHECK_EQ(nv_fav_add(&f, &c), 0);
    CHECK_EQ(f.n, 2);
    CHECK(nv_fav_find(&f, &b) == 0);
    CHECK_EQ(nv_fav_remove(&f, 0), 0);
    CHECK_EQ(f.n, 1);
    CHECK(nv_dest_same(&f.v[0], &c));
    CHECK_EQ(nv_fav_remove(&f, 5), -1);

    /* fill to the cap, then one more refused */
    nv_favs_clear(&f);
    for (i = 0; i < NV_FAV_MAX; i++) {
        char room[NV_ROOM];
        struct nv_dest d;
        format(room, sizeof room, "%d", i);
        d = D(NV_DMR, "x", "bm", room);
        CHECK_EQ(nv_fav_add(&f, &d), 0);
    }
    {
        struct nv_dest d = D(NV_DMR, "x", "bm", "over");
        CHECK_EQ(nv_fav_add(&f, &d), -1);
    }
    CHECK_EQ(f.n, NV_FAV_MAX);
}

static void test_recent(void)
{
    struct nv_recent r;
    struct nv_dest a = D(NV_DMR, "A", "bm", "1");
    struct nv_dest b = D(NV_YSF, "B", "dvref", "US");
    int i;

    nv_recent_clear(&r);
    nv_recent_add(&r, &a);
    nv_recent_add(&r, &b);
    CHECK_EQ(r.n, 2);
    CHECK(nv_dest_same(&r.v[0], &b));      /* newest first */
    nv_recent_add(&r, &a);                 /* a again: to the front, no growth */
    CHECK_EQ(r.n, 2);
    CHECK(nv_dest_same(&r.v[0], &a));
    CHECK(nv_dest_same(&r.v[1], &b));

    /* overflow keeps the newest NV_RECENT */
    nv_recent_clear(&r);
    for (i = 0; i < NV_RECENT + 3; i++) {
        char room[NV_ROOM];
        struct nv_dest d;
        format(room, sizeof room, "%d", i);
        d = D(NV_DMR, "x", "bm", room);
        nv_recent_add(&r, &d);
    }
    CHECK_EQ(r.n, NV_RECENT);
    CHECK_STR(r.v[0].room, "8");            /* NV_RECENT+3-1 = last added */
}

/* a room into the hotspot's settings and back: the same room, every
 * network; each network's own fields only; a bad room changes nothing */
static void test_settings(void)
{
    static const struct nv_dest good[] = {
        { NV_DSTAR, "", "", "XRF012 B" }, { NV_DSTAR, "", "ref.example.net", "XRF757 A" },
        { NV_DMR, "", "master.example.net", "31665" }, { NV_DMR, "", "master.example.net:62032", "91" }, { NV_DMR, "", "master.example.net", "9990P" },
        { NV_YSF, "", "ysf.example.net:42001", "" }, { NV_M17, "", "m17.example.net", "C" },
        { NV_P25, "", "p25.example.net", "" }, { NV_NXDN, "", "nxdn.example.net:41401", "65000" },
    };
    static const struct nv_dest bad[] = {
        { NV_ALLSTAR, "", "a.example.net", "1" }, { 200, "", "a.example.net", "1" },
        { NV_DMR, "", "", "91" }, { NV_DMR, "", "master.example.net", "TS2" },
        { NV_DMR, "", "master.example.net", "" }, { NV_DMR, "", "master.example.net", "0" },
        { NV_DMR, "", "master.example.net", "99999999" }, { NV_DMR, "", "master.example.net:", "91" },
        { NV_DMR, "", "master.example.net:70000", "91" }, { NV_DMR, "", "bad host", "91" },
        { NV_NXDN, "", "nxdn.example.net", "65536" }, { NV_NXDN, "", "nxdn.example.net", "91P" }, { NV_DMR, "", "master.example.net", "P" }, { NV_M17, "", "m17.example.net", "M17 A" },
        { NV_DSTAR, "", "", "" }, { NV_DSTAR, "", "", "XRF012 9" }, { NV_DSTAR, "", "ref.example.net:30001", "XRF012 B" },
        { NV_YSF, "", "", "" }, { NV_P25, "", "a23456789012345678901234567890123456789012", "" },
    };
    static struct settings s, was;
    struct nv_dest d;

    memset(&s, 0, sizeof s);
    nv_dest_of(&s, &d);                         /* nothing set: D-STAR, no room */
    CHECK_EQ(d.net, NV_DSTAR);
    CHECK_STR(d.room, "");
    memcpy(s.hsx_pass, "kept", 5);
    for (unsigned i = 0; i < sizeof good / sizeof good[0]; i++) {
        was = s;
        CHECK_EQ(nv_dest_set(&s, &good[i]), 0);
        nv_dest_of(&s, &d);
        CHECK_EQ(d.net, good[i].net);
        CHECK_STR(d.host, good[i].host);
        CHECK_STR(d.room, good[i].room);
        if (good[i].net == NV_DSTAR)            /* the other networks' server untouched, and the reverse */
            CHECK(!memcmp(s.hsx_host, was.hsx_host, sizeof s.hsx_host) && s.hsx_port == was.hsx_port);
        else
            CHECK(!memcmp(s.hs_host, was.hs_host, sizeof s.hs_host) && !memcmp(s.hs_ref, was.hs_ref, sizeof s.hs_ref) &&
                  s.hs_mod == was.hs_mod);
        CHECK_STR(s.hsx_pass, "kept");
    }
    CHECK_EQ(s.hsx_port, 41401);
    d = D(NV_M17, "", "m17.example.net", "");   /* no module: A; the last network's port gone */
    CHECK_EQ(nv_dest_set(&s, &d), 0);
    CHECK_EQ(s.hsx_mod, 'A');
    CHECK_EQ(s.hsx_port, 0);
    d = D(NV_DSTAR, "", "", "xrf012");
    CHECK_EQ(nv_dest_set(&s, &d), 0);
    CHECK_STR(s.hs_ref, "XRF012");
    CHECK_EQ(s.hs_mod, 'A');
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        was = s;
        CHECK(nv_dest_set(&s, &bad[i]) < 0);
        CHECK(!memcmp(&s, &was, sizeof s));
    }
}

int main(void)
{
    test_settings();
    test_names();
    test_ready();
    test_favs();
    test_fav_edit();
    test_recent();
    return check_done("net_voice");
}
