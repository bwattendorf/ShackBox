/* hs_multi.c: the hotspot linked to several networks at once. The router
 * picks which link a handheld's call goes to (talk group, then mode, then
 * the default); the one floor lets exactly one call run at a time and NEVER
 * passes a call from one network to another. Talk groups and IDs here are
 * made up. */
#include "host.h"
#include "../app/hs_multi.c"

static struct hs_mlink dmr(uint32_t tg, uint32_t prefix, int deflt, int linked)
{
    struct hs_mlink l = { 0 };

    l.net = HSN_DMR;
    l.linked = (uint8_t)linked;
    l.is_default = (uint8_t)deflt;
    l.tg = tg;
    l.tg_prefix = prefix;
    return l;
}

static struct hs_mlink net(int n, int deflt, int linked)
{
    struct hs_mlink l = { 0 };

    l.net = (uint8_t)n;
    l.linked = (uint8_t)linked;
    l.is_default = (uint8_t)deflt;
    return l;
}

/* BrandMeister (TG 91) + TGIF (TG 31075 via prefix 310) + a YSF room */
static void routes(void)
{
    struct hs_links ls = { 0 };

    ls.l[0] = dmr(91, 0, 1, 1);         /* default */
    ls.l[1] = dmr(0, 310, 0, 1);        /* TGIF, prefix 310 */
    ls.l[2] = net(HSN_YSF, 0, 1);

    CHECK_EQ(hs_links_count(&ls), 3);
    CHECK_EQ(hs_links_linked(&ls), 3);
    CHECK_EQ(hs_links_default(&ls), 0);
    CHECK_EQ(hs_links_ok(&ls), 1);

    /* exact talk group wins */
    CHECK_EQ(hs_links_route_rf(&ls, HSM_DMR, 91), 0);
    /* a TG under prefix 310 goes to TGIF */
    CHECK_EQ(hs_links_route_rf(&ls, HSM_DMR, 31075), 1);
    CHECK_EQ(hs_links_route_rf(&ls, HSM_DMR, 3109), 1);
    /* a DMR TG that matches neither exact nor prefix -> the default DMR link */
    CHECK_EQ(hs_links_route_rf(&ls, HSM_DMR, 9990), 0);
    /* a YSF handheld -> the YSF link (mode match) */
    CHECK_EQ(hs_links_route_rf(&ls, HSM_YSF, 0), 2);
    /* a DMR call with no talk group -> mode match (a DMR link), the default */
    CHECK_EQ(hs_links_route_rf(&ls, HSM_DMR, 0), 0);
    /* an M17 handheld: no M17 link, no default of that mode -> the default */
    CHECK_EQ(hs_links_route_rf(&ls, HSM_M17, 0), 0);
}

/* an unlinked link is never chosen; nothing accepts when all are down */
static void linked_only(void)
{
    struct hs_links ls = { 0 };

    ls.l[0] = dmr(91, 0, 1, 0);         /* default but NOT up */
    ls.l[1] = net(HSN_YSF, 0, 1);

    CHECK_EQ(hs_links_route_rf(&ls, HSM_DMR, 91), -1);   /* its link is down */
    CHECK_EQ(hs_links_route_rf(&ls, HSM_YSF, 0), 1);
    CHECK_EQ(hs_links_route_rf(&ls, HSM_DMR, 0), -1);    /* default down, no DMR up */

    ls.l[1].linked = 0;
    CHECK_EQ(hs_links_route_rf(&ls, HSM_YSF, 0), -1);
    CHECK_EQ(hs_links_linked(&ls), 0);
}

/* a talk group that a network which is down has for its own goes nowhere:
 * on another network it would be another talk group. Whatever else is up,
 * and wherever it stands; one that nobody has goes on as before */
static void claimed_down(void)
{
    static const struct { uint32_t tg; int up, to, claimed; } t[] = {
        /* up: bit 0 NET1 (TG 91), 1 NET2 (TG 31075, prefix 310), 2 NET3 (prefix 3) */
        { 31075, 7, 1, -1 }, { 31012, 7, 1, -1 }, { 3500, 7, 2, -1 }, { 91, 7, 0, -1 }, { 9, 7, 0, -1 }, { 0, 7, 0, -1 },
        { 31075, 5, -1, 1 },            /* not NET1, nor NET3 whose prefix it has too */
        { 31012, 5, -1, 1 },
        { 3500, 3, -1, 2 },
        { 91, 6, -1, 0 },               /* network 1's own, when that is down */
        { 9, 6, 1, -1 },                /* nobody's: the first DMR network up */
        { 0, 5, 0, -1 },                /* a private call to an ID nobody has */
        { 31075, 0, -1, 1 }, { 9, 0, -1, -1 },
    };

    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        struct hs_links ls = { 0 };
        struct hs_mroute m;

        ls.l[0] = dmr(91, 0, 1, t[i].up & 1);
        ls.l[1] = dmr(31075, 310, 0, t[i].up >> 1 & 1);
        ls.l[2] = dmr(0, 3, 0, t[i].up >> 2 & 1);
        CHECK_EQ(hs_links_route_rf(&ls, HSM_DMR, t[i].tg), t[i].to);
        hs_multi_route(&ls, HSM_DMR, t[i].tg, 1, &m);
        CHECK_EQ(m.link, t[i].to);
        CHECK_EQ(m.why, t[i].to < 0 ? HSW_NO_NET : HSW_OK);
        CHECK_EQ(m.claimed, t[i].claimed);
        /* another mode's call has no talk group: not held back */
        hs_multi_route(&ls, HSM_YSF, t[i].tg, 1, &m);
        CHECK_EQ(m.claimed, -1);
    }
}

/* the config validator */
static void validate(void)
{
    struct hs_links ls = { 0 };

    ls.l[0] = dmr(91, 0, 1, 1);
    ls.l[1] = dmr(91, 0, 0, 1);         /* same tg as l[0]: not ok */
    CHECK_EQ(hs_links_ok(&ls), 0);
    ls.l[1].tg = 92;
    CHECK_EQ(hs_links_ok(&ls), 1);
    ls.l[1].is_default = 1;             /* two defaults: not ok */
    CHECK_EQ(hs_links_ok(&ls), 0);
    ls.l[1].is_default = 0;
    ls.l[1].tg_prefix = 12345678;       /* 8 digits: not ok */
    CHECK_EQ(hs_links_ok(&ls), 0);
    ls.l[1].tg_prefix = 3100;           /* 4 digits: ok */
    CHECK_EQ(hs_links_ok(&ls), 1);
    /* a single link still works (back-compatible) */
    memset(&ls, 0, sizeof ls);
    ls.l[0] = net(HSN_DEXTRA, 1, 1);
    CHECK_EQ(hs_links_ok(&ls), 1);
    CHECK_EQ(hs_links_count(&ls), 1);
    CHECK_EQ(hs_links_route_rf(&ls, HSM_DSTAR, 0), 0);
}

/* the one floor: first come first served, the others refused (never
 * queued), and a call from one network NEVER passed to another */
static void one_floor(void)
{
    struct hs_mfloor f;
    int who, link = -9;
    uint32_t t = 10000, hang = 3000;

    hs_mfloor_init(&f, hang);
    CHECK_EQ(hs_mfloor_owner(&f, t, &link), HS_MF_NONE);
    CHECK_EQ(link, -1);

    /* net link 0 takes it */
    CHECK_EQ(hs_mfloor_take(&f, HS_MF_NET, 0, t), 1);
    who = hs_mfloor_owner(&f, t, &link);
    CHECK_EQ(who, HS_MF_NET);
    CHECK_EQ(link, 0);
    /* while link 0 is on: link 1 (another network) is refused, not queued */
    CHECK_EQ(hs_mfloor_take(&f, HS_MF_NET, 1, t + 100), 0);
    /* an RF call is refused too (half duplex) */
    CHECK_EQ(hs_mfloor_take(&f, HS_MF_RF, -1, t + 100), 0);
    CHECK_EQ(f.refused, 2u);
    /* its own frames keep it */
    hs_mfloor_frame(&f, HS_MF_NET, 0, t + 1000);
    CHECK_EQ(hs_mfloor_owner(&f, t + 1000, &link), HS_MF_NET);
    CHECK_EQ(link, 0);
    /* it ends; the hang time runs for link 0 only */
    hs_mfloor_end(&f, HS_MF_NET, 0, t + 1200);
    CHECK_EQ(hs_mfloor_take(&f, HS_MF_NET, 1, t + 1300), 0);     /* still link 0's hang */
    CHECK_EQ(hs_mfloor_owner(&f, t + 1300 + hang, &link), HS_MF_NONE);  /* hang over */
    /* now another link may take it */
    CHECK_EQ(hs_mfloor_take(&f, HS_MF_NET, 1, t + 1300 + hang), 1);
    who = hs_mfloor_owner(&f, t + 1300 + hang, &link);
    CHECK_EQ(who, HS_MF_NET);
    CHECK_EQ(link, 1);

    /* there is NO net-to-net router: the only router is RF-originated.
     * (hs_links_route_rf; no symbol routes a net call to another net.) */
}

/* RF and NET alternate with the floor; the lost-frame timeout frees a
 * stalled call so the channel is never stuck */
static void rf_net_alternate(void)
{
    struct hs_mfloor f;
    int link;
    uint32_t t = 0, hang = 2000;

    hs_mfloor_init(&f, hang);
    /* RF takes it, stalls (no frames): freed after HS_MF_LOST_MS */
    CHECK_EQ(hs_mfloor_take(&f, HS_MF_RF, -1, t), 1);
    CHECK_EQ(hs_mfloor_owner(&f, t + HS_MF_LOST_MS - 1, &link), HS_MF_RF);
    CHECK_EQ(hs_mfloor_owner(&f, t + HS_MF_LOST_MS, &link), HS_MF_NONE);
    /* net may take it now */
    CHECK_EQ(hs_mfloor_take(&f, HS_MF_NET, 2, t + HS_MF_LOST_MS), 1);
    CHECK_EQ(hs_mfloor_owner(&f, t + HS_MF_LOST_MS, &link), HS_MF_NET);
    CHECK_EQ(link, 2);
}

/* part 3: the chosen link AND how the call travels (same / reframe /
 * transcode), with XCODE off and on */
static void cross_mode(void)
{
    struct hs_links ls = { 0 };
    struct hs_mroute r;

    ls.l[0] = dmr(91, 0, 1, 1);         /* DMR (AMBE+2), default */
    ls.l[1] = net(HSN_YSF, 0, 1);       /* YSF (AMBE+2) */
    ls.l[2] = net(HSN_DEXTRA, 0, 1);    /* D-STAR (AMBE) */

    /* DMR handheld, TG 91 -> DMR link, same mode */
    hs_multi_route(&ls, HSM_DMR, 91, 0, &r);
    CHECK_EQ(r.link, 0);
    CHECK_EQ(r.to_net, HSN_DMR);
    CHECK_EQ(r.how, HSR_SAME);
    CHECK_EQ(r.why, HSW_OK);

    /* YSF handheld -> YSF link, same */
    hs_multi_route(&ls, HSM_YSF, 0, 0, &r);
    CHECK_EQ(r.link, 1);
    CHECK_EQ(r.how, HSR_SAME);

    /* NXDN handheld (AMBE+2, no NXDN link): mode match fails, default is the
     * DMR link; same codec -> REFRAME, no XCODE needed */
    hs_multi_route(&ls, HSM_NXDN, 0, 0, &r);
    CHECK_EQ(r.link, 0);
    CHECK_EQ(r.to_net, HSN_DMR);
    CHECK_EQ(r.how, HSR_REFRAME);
    CHECK_EQ(r.why, HSW_OK);

    /* M17 handheld (Codec 2): default DMR link needs transcode. XCODE off:
     * refused. XCODE on: transcoded ("converted"). */
    hs_multi_route(&ls, HSM_M17, 0, 0, &r);
    CHECK_EQ(r.how, HSR_NONE);
    CHECK_EQ(r.why, HSW_CODEC);
    hs_multi_route(&ls, HSM_M17, 0, 1, &r);
    CHECK_EQ(r.link, 0);
    CHECK_EQ(r.how, HSR_TRANSCODE);
    CHECK_EQ(r.why, HSW_OK);

    /* a P25 handheld to the D-STAR link (make D-STAR the only match): P25 is
     * IMBE, D-STAR AMBE -> transcode; with XCODE on it is allowed */
    memset(&ls, 0, sizeof ls);
    ls.l[0] = net(HSN_DEXTRA, 1, 1);
    hs_multi_route(&ls, HSM_P25, 0, 1, &r);
    CHECK_EQ(r.link, 0);
    CHECK_EQ(r.to_net, HSN_DEXTRA);
    CHECK_EQ(r.how, HSR_TRANSCODE);

    /* sending to a P25 reflector is not proven: never a relay destination */
    memset(&ls, 0, sizeof ls);
    ls.l[0] = net(HSN_P25, 1, 1);       /* P25 "link" as default */
    hs_multi_route(&ls, HSM_DMR, 0, 1, &r);
    CHECK_EQ(r.link, -1);
    CHECK_EQ(r.why, HSW_NOT_PROVEN);
    ls.l[0] = net(HSN_NXDN, 1, 1);
    hs_multi_route(&ls, HSM_NXDN, 0, 1, &r);
    CHECK_EQ(r.link, -1);
    CHECK_EQ(r.why, HSW_NOT_PROVEN);
    /* ... until sending to it is shown to be right (hs_core.h): then by its
     * own mode, and converted; NXDN has nothing to send with, ever */
    hs_net_proven(HSN_P25, HS_TO_NET, 1);
    hs_net_proven(HSN_NXDN, HS_TO_NET, 1);
    memset(&ls, 0, sizeof ls);
    ls.l[0] = net(HSN_DMR, 1, 1);
    ls.l[1] = net(HSN_P25, 0, 1);
    ls.l[2] = net(HSN_NXDN, 0, 1);
    hs_multi_route(&ls, HSM_P25, 0, 0, &r);
    CHECK_EQ(r.link, 1);
    CHECK_EQ(r.how, HSR_SAME);
    hs_multi_route(&ls, HSM_NXDN, 0, 0, &r);
    CHECK_EQ(r.link, 0);
    ls.l[0].is_default = 0;
    ls.l[1].is_default = 1;
    hs_multi_route(&ls, HSM_DMR, 0, 0, &r);
    CHECK_EQ(r.link, 0);
    hs_multi_route(&ls, HSM_M17, 0, 1, &r);
    CHECK_EQ(r.link, 1);
    CHECK_EQ(r.how, HSR_TRANSCODE);
    hs_net_proven(HSN_P25, HS_TO_NET, 0);
    hs_multi_route(&ls, HSM_M17, 0, 1, &r);
    CHECK_EQ(r.link, -1);
    CHECK_EQ(r.why, HSW_NOT_PROVEN);

    /* no link at all accepts */
    memset(&ls, 0, sizeof ls);
    hs_multi_route(&ls, HSM_DMR, 0, 1, &r);
    CHECK_EQ(r.link, -1);
    CHECK_EQ(r.to_net, HSN_OFF);
    CHECK_EQ(r.why, HSW_NO_NET);
}

/* would a take be granted: asks only, takes and counts nothing */
static void can(void)
{
    struct hs_mfloor f;

    hs_mfloor_init(&f, 1000);
    CHECK_EQ(hs_mfloor_can(&f, HS_MF_RF, -1, 10), 1);
    CHECK_EQ(hs_mfloor_owner(&f, 10, 0), HS_MF_NONE);
    CHECK_EQ(hs_mfloor_take(&f, HS_MF_NET, 1, 20), 1);
    CHECK_EQ(hs_mfloor_can(&f, HS_MF_RF, -1, 30), 0);
    CHECK_EQ(hs_mfloor_can(&f, HS_MF_NET, 2, 30), 0);
    CHECK_EQ(f.refused, 0);
    hs_mfloor_end(&f, HS_MF_NET, 1, 40);
    CHECK_EQ(hs_mfloor_can(&f, HS_MF_RF, -1, 50), hs_mfloor_take(&f, HS_MF_RF, -1, 50));
    CHECK_EQ(hs_mfloor_can(&f, HS_MF_RF, -1, 40 + 1001), 1);
}

/* a network's call turned away stays so to its end: never queued, never
 * begun in its middle when the floor frees */
static void turned_away(void)
{
    struct hs_mfloor f;
    struct hs_mrefused r;
    uint32_t now = 1000;

    hs_mfloor_init(&f, 500);
    memset(&r, 0, sizeof r);
    CHECK_EQ(hs_mfloor_net(&f, &r, 0, 77, now), 1);
    CHECK_EQ(hs_mfloor_net(&f, &r, 1, 88, now), 0);
    CHECK_EQ(f.refused, 1);
    hs_mfloor_end(&f, HS_MF_NET, 0, now);
    for (int i = 0; i < 200; i++) {             /* 12 s more of it, long past the hang time */
        now += 60;
        CHECK_EQ(hs_mfloor_net(&f, &r, 1, 88, now), 0);
    }
    CHECK_EQ(f.refused, 1);                     /* one call, counted once */
    CHECK_EQ(hs_mfloor_net(&f, &r, 1, 89, now), 1);     /* its next one */
    hs_mfloor_end(&f, HS_MF_NET, 1, now);
    /* a network without stream numbers: its end, or silence, frees it */
    now += 10000;
    CHECK_EQ(hs_mfloor_take(&f, HS_MF_RF, -1, now), 1);
    CHECK_EQ(hs_mfloor_net(&f, &r, 2, 1, now), 0);
    hs_mfloor_end(&f, HS_MF_RF, -1, now);
    now += 1000;
    CHECK_EQ(hs_mfloor_net(&f, &r, 2, 1, now), 0);
    hs_mrefused_end(&r, 2);
    CHECK_EQ(hs_mfloor_net(&f, &r, 2, 1, now), 1);
    hs_mfloor_end(&f, HS_MF_NET, 2, now);
    now += 10000;
    CHECK_EQ(hs_mfloor_take(&f, HS_MF_RF, -1, now), 1);
    CHECK_EQ(hs_mfloor_net(&f, &r, 2, 1, now), 0);
    hs_mfloor_end(&f, HS_MF_RF, -1, now);
    now += HS_MF_LOST_MS + 500;
    CHECK_EQ(hs_mfloor_net(&f, &r, 2, 1, now), 1);
    CHECK_EQ(hs_mfloor_net(&f, &r, 9, 1, now), 0);
    hs_mrefused_end(&r, 9);
}

int main(void)
{
    can();
    turned_away();
    routes();
    linked_only();
    claimed_down();
    validate();
    one_floor();
    rf_net_alternate();
    cross_mode();
    return check_done("test_hs_multi");
}
