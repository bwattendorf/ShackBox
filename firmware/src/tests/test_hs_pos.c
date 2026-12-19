/* hs_pos.c and hs_lookup.c: each place source, best first (the station's
 * own, the card's files, an online answer, the prefix), the cache file,
 * the map's labels, and the online services' requests and answers against
 * canned replies as a local fake server would give them (nothing reaches a
 * network). Calls are placeholders (N0CALL, K1ABC), places made up, logins
 * fake. */
#include "host.h"
#include "../app/hs_core.c"
#include "../app/maiden.c"
#include "../app/prefix.c"
#include "../app/prefix_tab.c"
#include "../app/hs_pos.c"
#include "../app/hs_lookup.c"

/* @needle in @hay (the radio's lib has no strstr) */
static int has(const char *hay, const char *needle)
{
    for (unsigned n = strlen(needle); *hay; hay++)
        if (!strncmp(hay, needle, n))
            return 1;
    return 0;
}

static int near(int32_t a, int32_t b, int32_t tol)
{
    return a - b <= tol && b - a <= tol;
}

static void dmr_gps(void)
{
    static const int32_t places[][2] = {
        { 12345678, -98765432 }, { -33868800, 151209300 }, { 89000000, 179000000 },
        { -45500000, -0x7FFFFFF }, { 1000, 2000 },
    };
    uint8_t lc[9];
    int32_t la, lo;

    for (unsigned i = 0; i < sizeof places / sizeof places[0]; i++) {
        int32_t lat = places[i][0], lon = places[i][1] % 180000000;

        hs_pos_dmr_gps_make(lc, lat, lon);
        CHECK_EQ(lc[0], 8);
        CHECK_EQ(lc[2] >> 4, 0);        /* reserved */
        CHECK_EQ(lc[2] >> 1 & 7, 7);    /* position error: not known */
        CHECK_EQ(hs_pos_dmr_gps(lc, &la, &lo), 0);
        CHECK(near(la, lat, 6));        /* 180/2^24 degrees a step: 10.7e-6 */
        CHECK(near(lo, lon, 6));
    }
    /* hand-made: latitude +45 degrees is 2^22, longitude -90 is -2^23 */
    {
        uint64_t v = (uint64_t)(0x1FFFFFF & (uint32_t)-(1 << 23)) << 24 | (1u << 22);

        lc[0] = 8;
        lc[1] = 0;
        for (int i = 8; i >= 2; i--, v >>= 8)
            lc[i] = (uint8_t)v;
        CHECK_EQ(hs_pos_dmr_gps(lc, &la, &lo), 0);
        CHECK_EQ(la, 45000000);
        CHECK_EQ(lo, -90000000);
    }
    /* a voice LC, a vendor's (FID not 0) and 0,0: none */
    hs_pos_dmr_gps_make(lc, 1000000, 1000000);
    lc[0] = 0;
    CHECK_EQ(hs_pos_dmr_gps(lc, &la, &lo), -1);
    hs_pos_dmr_gps_make(lc, 1000000, 1000000);
    lc[1] = 0x10;
    CHECK_EQ(hs_pos_dmr_gps(lc, &la, &lo), -1);
    hs_pos_dmr_gps_make(lc, 0, 0);
    CHECK_EQ(hs_pos_dmr_gps(lc, &la, &lo), -1);
    /* the latitude's top (2^23 - 1 steps): just under 90, kept */
    memset(lc + 2, 0, 7);
    lc[0] = 8;
    lc[6] = 0x7F;
    lc[7] = 0xFF;
    lc[8] = 0xFF;
    CHECK_EQ(hs_pos_dmr_gps(lc, &la, &lo), 0);
    CHECK(la < 90000000 && la > 89999980);
    /* the longitude's bottom: -180 exactly, kept; its top just under 180 */
    memset(lc + 2, 0, 7);
    lc[2] = 0x01;                       /* bit 24 of the longitude: its sign */
    lc[6] = 0x01;                       /* a latitude step, so not 0,0 */
    lc[8] = 0x01;
    CHECK_EQ(hs_pos_dmr_gps(lc, &la, &lo), 0);
    CHECK(lo < 0);
}

static void deg(void)
{
    int32_t v;

    CHECK_EQ(hs_pos_deg("51.5", 4, 0, &v), 0);
    CHECK_EQ(v, 51500000);
    CHECK_EQ(hs_pos_deg("-0.1234567", 10, 1, &v), 0);
    CHECK_EQ(v, -123456);
    CHECK_EQ(hs_pos_deg(" +12 ", 5, 0, &v), 0);
    CHECK_EQ(v, 12000000);
    CHECK_EQ(hs_pos_deg("91", 2, 0, &v), -1);
    CHECK_EQ(hs_pos_deg("179.9", 5, 1, &v), 0);
    CHECK_EQ(hs_pos_deg("181", 3, 1, &v), -1);
    CHECK_EQ(hs_pos_deg("", 0, 0, &v), -1);
    CHECK_EQ(hs_pos_deg("-", 1, 0, &v), -1);
    CHECK_EQ(hs_pos_deg("1x", 2, 0, &v), -1);
    CHECK_EQ(hs_pos_deg("99999999999", 11, 0, &v), -1);
}

static const char stations[] =
    "# my own list of where people are\n"
    "K1ABC,FN42\n"
    "n0call , 10.5 , -20.25\r\n"
    "W9XYZ,FN\n"                        /* too short a locator: skipped */
    "#K2AAA,10,10\n"
    "K3BBB,95,10\n"                     /* off the globe: skipped */
    "K4CCC,EM12ab";

static void card(void)
{
    int32_t la, lo, gla, glo;

    CHECK_EQ(hs_pos_card_find(stations, "N0CALL", &la, &lo), 0);
    CHECK_EQ(la, 10500000);
    CHECK_EQ(lo, -20250000);
    CHECK_EQ(hs_pos_card_find(stations, "k1abc", &la, &lo), 0);
    CHECK_EQ(maiden_pos("FN42", &gla, &glo), 0);
    CHECK_EQ(la, gla);
    CHECK_EQ(lo, glo);
    CHECK_EQ(hs_pos_card_find(stations, "K4CCC", &la, &lo), 0);    /* the last line, no newline */
    CHECK_EQ(maiden_pos("EM12ab", &gla, &glo), 0);
    CHECK_EQ(la, gla);
    CHECK_EQ(hs_pos_card_find(stations, "W9XYZ", &la, &lo), -1);
    CHECK_EQ(hs_pos_card_find(stations, "K2AAA", &la, &lo), -1);
    CHECK_EQ(hs_pos_card_find(stations, "K3BBB", &la, &lo), -1);
    CHECK_EQ(hs_pos_card_find(stations, "K1AB", &la, &lo), -1);    /* not a prefix match */
    CHECK_EQ(hs_pos_card_find(stations, "", &la, &lo), -1);
    CHECK_EQ(hs_pos_card_find(0, "K1ABC", &la, &lo), -1);
    CHECK_EQ(hs_pos_card_find("", "K1ABC", &la, &lo), -1);
}

static void cache(void)
{
    static struct hs_cache c, d;
    static char text[HSC_TEXT];
    const struct hs_cache_ent *e;
    int n;

    hs_cache_clear(&c);
    CHECK(!hs_cache_get(&c, "N0CALL"));
    hs_cache_put(&c, "n0call", 10500000, -20250000, HSL_HAMQTH, 1000);
    hs_cache_put(&c, "K1ABC", -33000001, 151000000, HSL_QRZ, 2000);
    CHECK(c.dirty);
    CHECK_EQ(c.n, 2);
    e = hs_cache_get(&c, "N0CALL");
    CHECK(e != 0);
    CHECK_STR(e->call, "N0CALL");
    hs_cache_put(&c, "N0CALL", 1, 2, HSL_APRSFI, 3000);     /* replaced, not added */
    CHECK_EQ(c.n, 2);
    CHECK_EQ(hs_cache_get(&c, "n0call")->lat_e6, 1);
    n = hs_cache_write(&c, text, sizeof text);
    CHECK(n > 0);
    CHECK(has(text, "N0CALL,0.000001,0.000002,3,3000\n"));
    CHECK(has(text, "K1ABC,-33.000001,151.000000,0,2000\n"));
    CHECK_EQ(hs_cache_read(&d, text), 2);
    CHECK(!d.dirty);
    CHECK_EQ(hs_cache_get(&d, "K1ABC")->lat_e6, -33000001);
    CHECK_EQ(hs_cache_get(&d, "K1ABC")->saved, 2000);
    CHECK_EQ(hs_cache_get(&d, "N0CALL")->svc, HSL_APRSFI);
    CHECK_EQ(hs_cache_write(&c, text, 40), -1);              /* too small */
    /* bounded: the oldest goes */
    hs_cache_clear(&c);
    for (int i = 0; i < HSC_N + 5; i++) {
        char call[8] = "K1AA";

        call[4] = (char)('A' + i / 26 % 26);
        call[5] = (char)('A' + i % 26);
        call[6] = 0;
        hs_cache_put(&c, call, i, i, HSL_QRZ, i == 3 ? 1 : 1000u + (uint32_t)i);
    }
    CHECK_EQ(c.n, HSC_N);
    CHECK(!hs_cache_get(&c, "K1AAAD"));                     /* the oldest (i 3) went first */
    CHECK(!hs_cache_get(&c, "K1AAAA"));                     /* then i 0, 1, 2, 4 */
    CHECK(!hs_cache_get(&c, "K1AAAE"));
    CHECK(hs_cache_get(&c, "K1AAAF") != 0);
    CHECK(hs_cache_get(&c, "K1AACQ") != 0);                  /* the newest (i 68) kept */
    CHECK(hs_cache_write(&c, text, sizeof text) > 0);        /* the full cache fits HSC_TEXT */
    /* a damaged file: the good lines kept */
    CHECK_EQ(hs_cache_read(&d, "# x\nK1ABC,1,2,0,5\ngarbage\nN0CALL,1,2,x,5\nK2X,91,0,0,1\nK4CCC,-1.5,2.5,1,7"), 2);
    CHECK_EQ(hs_cache_get(&d, "K4CCC")->lon_e6, 2500000);
    hs_cache_put(&c, "", 0, 0, 0, 0);
    hs_cache_put(&c, "K1ABCDEFGHIJKL", 0, 0, 0, 0);
    CHECK_EQ(c.n, HSC_N);
}

static void heard(struct hs_heard_list *l, const char *call, int mode, int side, uint32_t dst, int group)
{
    struct hs_heard w;

    memset(&w, 0, sizeof w);
    strcpy(w.call, call);
    w.mode = (uint8_t)mode;
    w.side = (uint8_t)side;
    w.dst = dst;
    w.group = (uint8_t)group;
    hs_heard_start(l, &w, 100);
}

static int idx(const struct hs_heard_list *l, const char *call)
{
    for (int i = 0; i < l->n; i++)
        if (!strcmp(l->h[i].call, call))
            return i;
    return -1;
}

/* the order: sent, card, online, prefix */
static void order(void)
{
    static struct hs_heard_list l;
    static struct hs_cache c;
    int32_t la, lo;
    int i;

    hs_heard_clear(&l);
    hs_cache_clear(&c);
    heard(&l, "N0CALL", HSM_DMR, HS_SIDE_NET, 91, 1);
    heard(&l, "K1ABC", HSM_YSF, HS_SIDE_RF, 0, 0);
    heard(&l, "K2AAA", HSM_M17, HS_SIDE_NET, 0, 0);
    heard(&l, "", HSM_DMR, HS_SIDE_NET, 9, 1);          /* an ID alone: never placed */
    l.h[0].id = 1234567;
    hs_cache_put(&c, "K2AAA", 5000000, 6000000, HSL_QRZ, 1);
    CHECK_EQ(hs_pos_fill(&l, stations, &c), 3);
    i = idx(&l, "N0CALL");
    CHECK_EQ(l.h[i].pos_src, HSP_CARD);                 /* STATIONS.CSV */
    CHECK_EQ(l.h[i].lat_e6, 10500000);
    i = idx(&l, "K2AAA");
    CHECK_EQ(l.h[i].pos_src, HSP_CARD);                 /* LOOKUP.CSV */
    CHECK_EQ(l.h[i].lon_e6, 6000000);
    i = idx(&l, "K1ABC");
    CHECK_EQ(l.h[i].pos_src, HSP_CARD);
    CHECK_EQ(l.h[0].pos_src, HSP_NONE);
    /* the station's own place beats the card's */
    i = idx(&l, "N0CALL");
    CHECK_EQ(hs_heard_place(&l, i, HSP_SENT, 1000000, 2000000), 1);
    CHECK_EQ(hs_pos_fill(&l, stations, &c), 0);
    CHECK_EQ(l.h[i].pos_src, HSP_SENT);
    CHECK_EQ(l.h[i].lat_e6, 1000000);
    /* an online answer does not replace the card's */
    i = idx(&l, "K2AAA");
    CHECK_EQ(hs_heard_place(&l, i, HSP_ONLINE, 7, 8), 0);
    /* nothing on the card: the prefix, approximate; then an online answer beats it */
    hs_heard_clear(&l);
    heard(&l, "G/N0CALL", HSM_DSTAR, HS_SIDE_NET, 0, 0);
    CHECK_EQ(hs_pos_fill(&l, 0, 0), 1);
    CHECK_EQ(l.h[0].pos_src, HSP_PREFIX);
    CHECK(prefix_pos("G/N0CALL", &la, &lo) == 0 && l.h[0].lat_e6 == la);
    CHECK_EQ(hs_heard_place(&l, 0, HSP_ONLINE, 51000000, 0), 1);
    CHECK_EQ(hs_pos_fill(&l, 0, 0), 0);                 /* the prefix does not undo it */
    CHECK_EQ(l.h[0].pos_src, HSP_ONLINE);
    /* a call with no known prefix: left for a lookup */
    hs_heard_clear(&l);
    heard(&l, "NOCALL", HSM_YSF, HS_SIDE_RF, 0, 0);
    CHECK_EQ(hs_pos_fill(&l, stations, 0), 0);
    CHECK_EQ(l.h[0].pos_src, HSP_NONE);
}

static void notes(void)
{
    struct hs_heard h;
    char t[24];

    memset(&h, 0, sizeof h);
    h.mode = HSM_DMR;
    h.side = HS_SIDE_NET;
    h.dst = 91;
    h.group = 1;
    hs_pos_note(&h, t, sizeof t);
    CHECK_STR(t, "TG 91 NET");
    h.group = 0;
    h.dst = 3100002;
    h.side = HS_SIDE_RF;
    hs_pos_note(&h, t, sizeof t);
    CHECK_STR(t, "ID 3100002 RF");
    h.mode = HSM_YSF;
    strcpy(h.room, "ALL");
    hs_pos_note(&h, t, sizeof t);
    CHECK_STR(t, "ALL RF");
    h.room[0] = 0;
    h.mode = HSM_M17;
    h.side = HS_SIDE_NET;
    hs_pos_note(&h, t, sizeof t);
    CHECK_STR(t, "M17 NET");
    hs_pos_note(&h, t, 5);
    CHECK_STR(t, "M17 ");
}

/* --------------------------------------------------------- online */
static void gate(void)
{
    struct hsl_state st = { 0, 0 };

    CHECK_EQ(hsl_gate(HSL_QRZ, 0, 1, 1, &st, 100), HSLG_OFF);      /* off by default */
    CHECK_EQ(hsl_gate(HSL_QRZ, 2, 1, 1, &st, 100), HSLG_OFF);      /* on only when 1 */
    CHECK_EQ(hsl_gate(HSL_QRZ, 1, 0, 1, &st, 100), HSLG_NO_LOGIN);
    CHECK_EQ(hsl_gate(HSL_APRSFI, 1, 0, 1, &st, 100), HSLG_NO_LOGIN);
    CHECK_EQ(hsl_gate(HSL_RADIOID, 1, 0, 1, &st, 100), HSLG_OK);   /* no login needed */
    for (int s = 0; s < HSL_N; s++)
        CHECK_EQ(hsl_gate(s, 1, 1, 0, &st, 100), HSLG_NO_TLS);     /* never in the clear */
    CHECK_EQ(hsl_gate(HSL_N, 1, 1, 1, &st, 100), HSLG_OFF);
    hsl_done(&st, 1, 100);
    CHECK_EQ(hsl_gate(HSL_QRZ, 1, 1, 1, &st, 105), HSLG_WAIT);
    CHECK_EQ(hsl_gate(HSL_QRZ, 1, 1, 1, &st, 100 + HSL_GAP_S), HSLG_OK);
    /* failures: the wait doubles, to the most */
    uint32_t t = 1000, last = 0;
    for (int i = 0; i < 12; i++) {
        hsl_done(&st, 0, t);
        CHECK(st.next_s - t >= last);
        last = st.next_s - t;
        CHECK(last <= HSL_BACKOFF_MAX_S);
    }
    CHECK_EQ(last, HSL_BACKOFF_MAX_S);
    hsl_done(&st, 1, t);
    CHECK_EQ(st.next_s - t, HSL_GAP_S);
    CHECK_STR(hsl_gate_text(HSLG_NO_TLS), "needs HTTPS, which this radio does not have yet");
    CHECK(hsl_refresh_s(HSL_APRSFI) < hsl_refresh_s(HSL_QRZ));
    CHECK_STR(hsl_name(HSL_HAMQTH), "HamQTH");
    CHECK_STR(hsl_host(HSL_APRSFI), "api.aprs.fi");
}

static void requests(void)
{
    char p[160];

    CHECK_EQ(hsl_login_path(HSL_QRZ, "N0CALL", "fake pass&1", p, sizeof p), (int)strlen(p));
    CHECK_STR(p, "/xml/current/?username=N0CALL;password=fake%20pass%261;agent=ShackBox");
    CHECK(hsl_login_path(HSL_HAMQTH, "N0CALL", "x;y", p, sizeof p) > 0);
    CHECK_STR(p, "/xml.php?u=N0CALL&p=x%3By");
    CHECK_EQ(hsl_login_path(HSL_APRSFI, "a", "b", p, sizeof p), -1);
    CHECK_EQ(hsl_login_path(HSL_QRZ, "N0CALL", "", p, sizeof p), -1);
    CHECK_EQ(hsl_login_path(HSL_QRZ, "N0CALL", "bad\nline", p, sizeof p), -1);
    CHECK_EQ(p[0], 0);                                  /* nothing of it left */
    CHECK_EQ(hsl_login_path(HSL_QRZ, "N0CALL", "fakepass", p, 30), -1);
    for (int i = 0; i < 30; i++)
        CHECK_EQ(p[i], 0);              /* wiped: nothing of the password left */
    CHECK(hsl_call_path(HSL_QRZ, "0123abcd", "K1ABC", p, sizeof p) > 0);
    CHECK_STR(p, "/xml/current/?s=0123abcd;callsign=K1ABC");
    CHECK(hsl_call_path(HSL_HAMQTH, "s1", "K1ABC/P", p, sizeof p) > 0);
    CHECK_STR(p, "/xml.php?id=s1&callsign=K1ABC%2FP&prg=ShackBox");
    CHECK(hsl_call_path(HSL_APRSFI, "fakekey", "N0CALL-9", p, sizeof p) > 0);
    CHECK_STR(p, "/api/get?name=N0CALL-9&what=loc&apikey=fakekey&format=json");
    CHECK_EQ(hsl_call_path(HSL_RADIOID, "x", "K1ABC", p, sizeof p), -1);
    CHECK(hsl_id_path(3100001, p, sizeof p) > 0);
    CHECK_STR(p, "/api/dmr/user/?id=3100001");
    CHECK_EQ(hsl_id_path(0, p, sizeof p), -1);
    CHECK_EQ(hsl_id_path(16776416, p, sizeof p), -1);
}

/* canned answers, as a local fake server gives them */
static void answers(void)
{
    char key[40], call[12], name[16];
    int32_t la, lo;

    CHECK_EQ(hsl_parse_session(HSL_QRZ,
        "<?xml version=\"1.0\" ?><QRZDatabase version=\"1.34\"><Session><Key>2331uf894c4bd29f3923f3bacf02c532d7bd9</Key>"
        "<Count>123</Count></Session></QRZDatabase>", key, sizeof key), 0);
    CHECK_STR(key, "2331uf894c4bd29f3923f3bacf02c532d7bd9");
    CHECK_EQ(hsl_parse_session(HSL_QRZ, "<QRZDatabase><Session><Error>Username/password incorrect</Error></Session></QRZDatabase>",
                               key, sizeof key), -1);
    CHECK_EQ(hsl_parse_session(HSL_HAMQTH, "<HamQTH><session><session_id>09b0ae90050be03c452ad235a1f2915ad684393c</session_id></session></HamQTH>",
                               key, sizeof key), -1);   /* 40 characters: no room in 40 */
    CHECK_EQ(hsl_parse_session(HSL_HAMQTH, "<HamQTH><session><session_id>abc123</session_id></session></HamQTH>",
                               key, sizeof key), 0);
    CHECK_STR(key, "abc123");
    CHECK_EQ(hsl_parse_session(HSL_HAMQTH, "<HamQTH><session><session_id>a b</session_id></session></HamQTH>", key, sizeof key), -1);
    CHECK_EQ(hsl_parse_session(HSL_APRSFI, "{}", key, sizeof key), -1);

    CHECK_EQ(hsl_parse_place(HSL_QRZ, "<QRZDatabase><Callsign><call>K1ABC</call><lat>41.5</lat><lon>-72.25</lon>"
                                      "<grid>FN31</grid></Callsign><Session><Key>x</Key></Session></QRZDatabase>", &la, &lo), 0);
    CHECK_EQ(la, 41500000);
    CHECK_EQ(lo, -72250000);
    CHECK_EQ(hsl_parse_place(HSL_QRZ, "<QRZDatabase><Session><Error>Session Timeout</Error></Session></QRZDatabase>", &la, &lo), -2);
    CHECK_EQ(hsl_parse_place(HSL_QRZ, "<QRZDatabase><Session><Error>Not found: K9ZZZ</Error></Session></QRZDatabase>", &la, &lo), -1);
    CHECK_EQ(hsl_parse_place(HSL_QRZ, "<QRZDatabase><Callsign><call>K1ABC</call></Callsign></QRZDatabase>", &la, &lo), -1);
    CHECK_EQ(hsl_parse_place(HSL_HAMQTH, "<HamQTH><search><callsign>n0call</callsign><latitude>-12.25</latitude>"
                                         "<longitude>130.5</longitude></search></HamQTH>", &la, &lo), 0);
    CHECK_EQ(la, -12250000);
    CHECK_EQ(lo, 130500000);
    CHECK_EQ(hsl_parse_place(HSL_HAMQTH, "<HamQTH><session><error>Session does not exist or expired</error></session></HamQTH>", &la, &lo), -2);
    CHECK_EQ(hsl_parse_place(HSL_HAMQTH, "<HamQTH><session><error>Callsign not found</error></session></HamQTH>", &la, &lo), -1);
    CHECK_EQ(hsl_parse_place(HSL_APRSFI, "{\"command\":\"get\",\"result\":\"ok\",\"what\":\"loc\",\"found\":1,\"entries\":[{\"name\":\"N0CALL-9\","
                                         "\"type\":\"l\",\"time\":\"1700000000\",\"lasttime\":\"1700000100\",\"lat\":\"10.25000\",\"lng\":\"-20.50000\"}]}", &la, &lo), 0);
    CHECK_EQ(la, 10250000);
    CHECK_EQ(lo, -20500000);
    CHECK_EQ(hsl_parse_place(HSL_APRSFI, "{\"command\":\"get\",\"result\":\"ok\",\"found\":0,\"entries\":[]}", &la, &lo), -1);
    CHECK_EQ(hsl_parse_place(HSL_APRSFI, "{\"command\":\"get\",\"result\":\"fail\",\"description\":\"authentication failed\"}", &la, &lo), -1);
    CHECK_EQ(hsl_parse_place(HSL_APRSFI, "{\"result\":\"ok\",\"found\":1,\"entries\":[{\"lat\":\"95\",\"lng\":\"1\"}]}", &la, &lo), -1);
    CHECK_EQ(hsl_parse_place(HSL_RADIOID, "{}", &la, &lo), -1);
    CHECK_EQ(hsl_parse_place(HSL_QRZ, 0, &la, &lo), -1);

    CHECK_EQ(hsl_parse_id("{\"count\":1,\"results\":[{\"callsign\":\"K1ABC\",\"city\":\"Anytown\",\"country\":\"United States\","
                          "\"fname\":\"Pat\",\"id\":3100001,\"remarks\":\"\",\"state\":\"\",\"surname\":\"\"}]}",
                          call, sizeof call, name, sizeof name), 0);
    CHECK_STR(call, "K1ABC");
    CHECK_STR(name, "Pat");
    CHECK_EQ(hsl_parse_id("{\"count\":0,\"results\":[]}", call, sizeof call, name, sizeof name), -1);
    CHECK_EQ(hsl_parse_id("{\"count\":1,\"results\":[{\"callsign\":\"K1<b>\"}]}", call, sizeof call, name, sizeof name), -1);
    CHECK_EQ(hsl_parse_id("{\"count\":1,\"results\":[{\"callsign\":\"K1ABCDEFGHIJKLMNOP\"}]}", call, sizeof call, name, sizeof name), -1);
}

/* the feed to the CLOCK page's map: each placed station with its note,
 * approximate when by prefix, its age from its last word (so it fades) */
static void map_feed(void)
{
    static struct hs_heard_list l;
    static struct wst_list m;
    const struct wst *s;

    hs_heard_clear(&l);
    wst_clear(&m);
    heard(&l, "K1ABC", HSM_YSF, HS_SIDE_RF, 0, 0);
    strcpy(l.h[0].room, "ALL");
    heard(&l, "N0CALL", HSM_DMR, HS_SIDE_NET, 91, 1);
    heard(&l, "", HSM_DMR, HS_SIDE_NET, 9, 1);          /* an ID alone: not on the map */
    l.h[0].id = 1234567;
    heard(&l, "NOCALL", HSM_M17, HS_SIDE_NET, 0, 0);    /* no place: not on the map */
    hs_heard_place(&l, idx(&l, "N0CALL"), HSP_SENT, 10000000, 20000000);
    hs_heard_place(&l, idx(&l, "K1ABC"), HSP_PREFIX, -10000000, -20000000);
    l.h[idx(&l, "N0CALL")].last_s = 500;
    l.h[idx(&l, "K1ABC")].last_s = 400;
    CHECK_EQ(hs_pos_to_map(&l, &m), 2);
    CHECK_EQ(m.n, 2);
    s = wst_find(&m, "N0CALL");
    CHECK(s != 0);
    CHECK_EQ(s->src, WST_DV);
    CHECK_EQ(s->dv_mode, CALL_DMR);
    CHECK_EQ(s->approx, 0);
    CHECK_EQ(s->lat_e6, 10000000);
    CHECK_EQ(s->heard_s, 500);
    CHECK_STR(s->note, "TG 91 NET");
    CHECK_EQ(wst_fade(s, 500), 255);
    CHECK(wst_fade(s, 500 + WST_FADE_S + 600) < 255);         /* fading with age */
    CHECK_EQ(wst_fade(s, 500 + WST_AGE_S + 1), 0);
    s = wst_find(&m, "K1ABC");
    CHECK(s != 0);
    CHECK_EQ(s->approx, 1);                                    /* by prefix: marked approximate */
    CHECK_EQ(s->dv_mode, CALL_YSF);
    CHECK_STR(s->note, "ALL RF");
    CHECK(!wst_find(&m, "NOCALL"));
    /* again, later: the same entries, moved on; a real place not lost to a prefix */
    l.h[idx(&l, "N0CALL")].last_s = 900;
    CHECK_EQ(hs_pos_to_map(&l, &m), 2);
    CHECK_EQ(m.n, 2);
    CHECK_EQ(wst_find(&m, "N0CALL")->heard_s, 900);
    CHECK_EQ(wst_note(&m, "K9ZZZ", "x"), -1);
}

int main(void)
{
    map_feed();
    dmr_gps();
    deg();
    card();
    cache();
    order();
    notes();
    gate();
    requests();
    answers();
    return check_done("test_hs_pos");
}
