/* NET VOICE core (app/net_voice.c): names, readiness, the favorites file
 * and the recent list. Pure; no screen, radio, socket or card. */
#include "host.h"
#include "lib.h"
#include "net_voice.h"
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
    CHECK_EQ(nv_net_hs(NV_P25), -1);
    CHECK_EQ(nv_net_hs(NV_ALLSTAR), -1);

    CHECK_EQ(nv_net_needs_dmr_id(NV_DMR), 1);
    CHECK_EQ(nv_net_needs_dmr_id(NV_DSTAR), 0);
}

static void test_ready(void)
{
    struct nv_caps caps = { .built = NV_BUILT_HOTSPOT };
    struct nv_inputs in;

    /* P25/NXDN/AllStar/EchoLink: not built with the default (hotspot) caps */
    CHECK_EQ(nv_ready_of(&caps, 0, NV_P25), NV_NOT_BUILT);
    CHECK_EQ(nv_ready_of(&caps, 0, NV_NXDN), NV_NOT_BUILT);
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

    /* when the P25/NXDN session's bit is set, the tile turns ready with no
     * change here (it still needs Wi-Fi and a call, DMR aside) */
    caps.built |= NV_BIT(NV_P25);
    CHECK_EQ(nv_ready_of(&caps, &in, NV_P25), NV_READY);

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

int main(void)
{
    test_names();
    test_ready();
    test_favs();
    test_fav_edit();
    test_recent();
    return check_done("net_voice");
}
