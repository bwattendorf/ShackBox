/* Winlink's card format and texts with no card, network or screen
 * (wl_msg.c, wl_cfg.c, wl_http.c, wl_cat.c): the message file's head
 * both ways and refused when damaged; the 8.3 names; the To line, the
 * subject and the body as typed; WINLINK.TXT read and written (the key
 * kept exactly, bad lines skipped, AUTO_REFRESH OFF and 24 h by default);
 * the GatewayStatus request (the key form-encoded) and its answer read in
 * any pieces (Content-Length, the close, chunked; not 200, gzip and a
 * cut chunk refused); the catalog reply's forgiving reader on made-up
 * lines (calls K1ABC and N0CALL, made-up grids). */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "../apps/winlink/wl_msg.c"
#include "../apps/winlink/wl_cfg.c"
#include "../apps/winlink/wl_http.c"
#include "../apps/winlink/wl_cat.c"

/* @s's first @w, or 0 */
static const char *find(const char *s, const char *w)
{
    int n = (int)strlen(w);

    for (; *s; s++)
        if (!memcmp(s, w, (unsigned)n))
            return s;
    return 0;
}

static void heads(void)
{
    struct wl_head h, g;
    uint8_t b[WL_HEAD];

    memset(&h, 0, sizeof h);
    format(h.mid, sizeof h.mid, "%s", "ABCDEF123456");
    h.size = 1234;
    h.csize = 567;
    h.date = 1797600000u;
    h.flags = WL_F_CATALOG;
    format(h.who, sizeof h.who, "%s", "K1ABC");
    format(h.subject, sizeof h.subject, "%s", "Hello from the field");
    wl_head_pack(&h, b);
    CHECK(!memcmp(b, "SBXWLM1", 8));
    CHECK_EQ(wl_head_unpack(b, &g), 0);
    CHECK_STR(g.mid, "ABCDEF123456");
    CHECK_EQ(g.size, 1234);
    CHECK_EQ(g.csize, 567);
    CHECK_EQ(g.date, 1797600000u);
    CHECK_EQ(g.flags, WL_F_CATALOG);
    CHECK_STR(g.who, "K1ABC");
    CHECK_STR(g.subject, "Hello from the field");
    /* every single bit flipped in the head: refused */
    {
        int refused = 0;

        for (int i = 0; i < WL_HEAD * 8; i++) {
            b[i / 8] ^= (uint8_t)(1 << (i % 8));
            refused += wl_head_unpack(b, &g) != 0;
            b[i / 8] ^= (uint8_t)(1 << (i % 8));
        }
        CHECK_EQ(refused, WL_HEAD * 8);
    }
    /* long texts cut, control characters as '?' */
    format(h.subject, sizeof h.subject, "%s", "a\x01" "bcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghijk");
    format(h.who, sizeof h.who, "%s", "SOMEONE@EXAMPLE.ORG.LONG");
    wl_head_pack(&h, b);
    CHECK_EQ(wl_head_unpack(b, &g), 0);
    CHECK_EQ(strlen(g.subject), WL_SUBJ_MAX);
    CHECK_EQ(g.subject[1], '?');
    CHECK_EQ(strlen(g.who), WL_WHO_MAX);
    /* no MID: not a message */
    h.mid[0] = 0;
    wl_head_pack(&h, b);
    CHECK_EQ(wl_head_unpack(b, &g), -1);
}

static void names(void)
{
    char n[13];
    int box;
    uint32_t k;

    CHECK_EQ(wl_name(WL_IN, 42, n), 0);
    CHECK_STR(n, "I0000042.WLM");
    CHECK_EQ(wl_name(WL_OUT, 9999999, n), 0);
    CHECK_STR(n, "O9999999.WLM");
    CHECK_EQ(wl_name(WL_SENT, 7, n), 0);
    CHECK_STR(n, "S0000007.WLM");
    CHECK_EQ(wl_name(WL_IN, 0, n), -1);
    CHECK_EQ(wl_name(WL_IN, 10000000, n), -1);
    CHECK_EQ(wl_name(3, 1, n), -1);
    CHECK_EQ(wl_name_parse("S0000007.WLM", &box, &k), 0);
    CHECK_EQ(box, WL_SENT);
    CHECK_EQ(k, 7);
    CHECK_EQ(wl_name_parse("X0000007.WLM", &box, &k), -1);
    CHECK_EQ(wl_name_parse("I0000000.WLM", &box, &k), -1);
    CHECK_EQ(wl_name_parse("I00000A1.WLM", &box, &k), -1);
    CHECK_EQ(wl_name_parse("I0000001.TXT", &box, &k), -1);
}

static void typed(void)
{
    char to[WL_TO_MAX][WL_ADDR_MAX + 1], body[64];

    CHECK_EQ(wl_to_split("k1abc", to), 1);
    CHECK_STR(to[0], "K1ABC");
    CHECK_EQ(wl_to_split(" n0call-10; k1abc ,someone@example.org", to), 3);
    CHECK_STR(to[0], "N0CALL-10");
    CHECK_STR(to[1], "K1ABC");
    CHECK_STR(to[2], "someone@example.org");
    CHECK_EQ(wl_to_split("INQUIRY", to), 1);
    CHECK_EQ(wl_to_split("", to), -1);
    CHECK_EQ(wl_to_split(" ;, ", to), -1);
    CHECK_EQ(wl_to_split("@example.org", to), -1);
    CHECK_EQ(wl_to_split("a@@b", to), -1);
    CHECK_EQ(wl_to_split("K1ABC!", to), -1);
    CHECK_EQ(wl_to_split("12345", to), -1);
    CHECK_EQ(wl_to_split("A1 B1 C1 D1 E1", to), -1);           /* five */
    CHECK_EQ(wl_to_split("ABCDEFGHIJABCDEFGHIJABCDEFGHIJABCDEFGHIJX", to), -1);
    CHECK_EQ(wl_subject_ok("Test"), 0);
    CHECK_EQ(wl_subject_ok(""), -1);
    CHECK_EQ(wl_subject_ok("tab\there"), -1);
    CHECK_EQ(wl_subject_ok("0123456789012345678901234567890123456789012345678901234567890"), -1);
    CHECK_EQ(wl_body_crlf("a\nb\r\nc\rd", body, sizeof body), 10);
    CHECK(!memcmp(body, "a\r\nb\r\nc\r\nd", 10));
    CHECK_EQ(wl_body_crlf("caf\xc3\xa9", body, sizeof body), 5);
    CHECK_STR(body, "caf??");
    CHECK_EQ(wl_body_crlf("abcdef", body, 4), -1);
    CHECK_EQ(wl_body_crlf("abc\n", body, 4), -1);
}

static void dates(void)
{
    char t[40];
    int y, mo, d, hh, mm;
    struct wl_head h;

    CHECK_EQ(wl_unix_split(0, &y, &mo, &d, &hh, &mm), -1);
    CHECK_EQ(wl_unix_split(951782400u + 3600 + 120, &y, &mo, &d, &hh, &mm), 0);   /* 2000-02-29 01:02 */
    CHECK_EQ(y, 2000);
    CHECK_EQ(mo, 2);
    CHECK_EQ(d, 29);
    CHECK_EQ(hh, 1);
    CHECK_EQ(mm, 2);
    /* and back, round trips over the years */
    CHECK_EQ(wl_unix_from(2000, 2, 29, 1, 2), 951782400u + 3600 + 120);
    CHECK_EQ(wl_unix_from(2026, 12, 25, 0, 0), 1798156800u);
    CHECK_EQ(wl_unix_from(1970, 1, 1, 0, 0), 0u);
    CHECK_EQ(wl_unix_from(1969, 12, 31, 23, 59), 0u);
    CHECK_EQ(wl_unix_from(2026, 13, 1, 0, 0), 0u);
    CHECK_EQ(wl_unix_from(2026, 1, 1, 24, 0), 0u);
    for (uint32_t s = 86400u; s < 4000000000u; s += 7777777u) {
        uint32_t m0 = s - s % 60;

        wl_unix_split(m0, &y, &mo, &d, &hh, &mm);
        CHECK_EQ(wl_unix_from(y, mo, d, hh, mm), m0);
    }
    wl_date_text(t, sizeof t, 1798156800u);                     /* 2026-12-25 00:00 */
    CHECK_STR(t, "2026-12-25 00:00 UTC");
    wl_date_text(t, sizeof t, 0);
    CHECK_STR(t, "");
    memset(&h, 0, sizeof h);
    h.date = 1798156800u + 14 * 3600 + 5 * 60;
    format(h.who, sizeof h.who, "%s", "SOMEONE@EXAMPLE.ORG");
    format(h.subject, sizeof h.subject, "%s", "Hi");
    wl_row_text(t, sizeof t, &h);
    CHECK_STR(t, "12-25 14:05  SOMEONE@EX  Hi");
}

static void config(void)
{
    struct wl_cfg c, d;
    char t[WL_CFG_TEXT_MAX];
    int n;

    wl_cfg_default(&c);
    CHECK_STR(c.key, "");
    CHECK_EQ(c.auto_refresh, 0);
    CHECK_EQ(c.hours, 24);
    CHECK_STR(c.packet_gw, "");
    CHECK_EQ(c.route, WL_CFG_ROUTE_NONE);
    format(t, sizeof t, "%s", "# a comment\r\nkey = Ab-12_xyz%2F\r\nAUTO_REFRESH=on\nREFRESH_HOURS=48\nBOGUS=1\n");
    CHECK_EQ(wl_cfg_parse(t, (int)strlen(t), &c), 3);
    CHECK_STR(c.key, "Ab-12_xyz%2F");
    CHECK_EQ(c.auto_refresh, 1);
    CHECK_EQ(c.hours, 48);
    /* bad values skipped, what was there kept */
    format(t, sizeof t, "%s", "REFRESH_HOURS=1\nREFRESH_HOURS=99999\nAUTO_REFRESH=maybe\nKEY=has space\n");
    CHECK_EQ(wl_cfg_parse(t, (int)strlen(t), &c), 0);
    CHECK_EQ(c.hours, 48);
    CHECK_EQ(c.auto_refresh, 1);
    CHECK_STR(c.key, "Ab-12_xyz%2F");
    /* the PACKET route's gateway and the saved route (Winlink's file, no
       settings byte) */
    CHECK_EQ(wl_cfg_parse("PACKET_GW=qrms-10\nROUTE=PACKET\n", 31, &c), 2);
    CHECK_STR(c.packet_gw, "QRMS-10");      /* upper-cased */
    CHECK_EQ(c.route, WL_CFG_ROUTE_PACKET);
    CHECK_EQ(wl_cfg_parse("ROUTE=ARDOP\n", 12, &c), 1);
    CHECK_EQ(c.route, WL_CFG_ROUTE_NONE);   /* TELNET/ARDOP live in the settings file */
    CHECK_EQ(wl_cfg_parse("PACKET_GW=\n", 11, &c), 1);
    CHECK_STR(c.packet_gw, "");             /* empty clears it */
    /* bad gateways and routes skipped, kept as before */
    c.route = WL_CFG_ROUTE_PACKET;
    format(c.packet_gw, sizeof c.packet_gw, "%s", "QRMS-10");
    CHECK_EQ(wl_cfg_parse("PACKET_GW=TOOLONGCALL-9\nPACKET_GW=K1ABC-16\nROUTE=NOPE\n", 54, &c), 0);
    CHECK_STR(c.packet_gw, "QRMS-10");
    CHECK_EQ(c.route, WL_CFG_ROUTE_PACKET);
    /* written and read back the same (KEY, AUTO_REFRESH, REFRESH_HOURS,
       PACKET_GW and ROUTE=PACKET are kept) */
    n = wl_cfg_format(&c, t, sizeof t);
    CHECK(n > 0);
    wl_cfg_default(&d);
    CHECK_EQ(wl_cfg_parse(t, n, &d), 5);
    CHECK_STR(d.key, c.key);
    CHECK_EQ(d.auto_refresh, 1);
    CHECK_EQ(d.hours, 48);
    CHECK_STR(d.packet_gw, "QRMS-10");
    CHECK_EQ(d.route, WL_CFG_ROUTE_PACKET);
    CHECK_EQ(wl_cfg_format(&c, t, 40), -1);
    /* KEY= empty: none */
    CHECK_EQ(wl_cfg_parse("KEY=\n", 5, &d), 1);
    CHECK_STR(d.key, "");
    CHECK_EQ(wl_key_ok(""), -1);
    CHECK_EQ(wl_key_ok("a b"), -1);
    CHECK_EQ(wl_key_ok("ABCDEF0123456789"), 0);
    CHECK_EQ(wl_packet_gw_ok(""), -1);
    CHECK_EQ(wl_packet_gw_ok("K1ABC"), 0);
    CHECK_EQ(wl_packet_gw_ok("K1ABC-10"), 0);
    CHECK_EQ(wl_packet_gw_ok("K1ABC-16"), -1);
    CHECK_EQ(wl_packet_gw_ok("K1ABC-"), -1);
    CHECK_EQ(wl_packet_gw_ok("TOOLONG"), -1);
    CHECK_EQ(wl_packet_gw_ok("k1abc"), -1);     /* lower case: the parser upper-cases first */
}

static char body_got[512];
static int body_n;

static void take(void *ctx, const uint8_t *d, int n)
{
    (void)ctx;
    for (int i = 0; i < n && body_n < (int)sizeof body_got - 1; i++)
        body_got[body_n++] = (char)d[i];
    body_got[body_n] = 0;
}

/* @answer fed in pieces of @piece bytes: the state at the end */
static int feed(struct wl_http *h, const char *answer, int piece)
{
    int n = (int)strlen(answer), st = WLH_HEAD;

    wl_http_begin(h);
    body_n = 0;
    body_got[0] = 0;
    for (int i = 0; i < n; i += piece)
        st = wl_http_feed(h, (const uint8_t *)answer + i, n - i < piece ? n - i : piece, take, 0);
    return st;
}

static void http(void)
{
    char req[WL_HTTP_REQ_MAX];
    struct wl_http h;
    int n;

    n = wl_http_status_request(req, sizeof req, "Ab+/=c");
    CHECK(n > 0);
    CHECK(find(req, "POST /gateway/status.json HTTP/1.0\r\n") == req);
    CHECK(find(req, "\r\nHost: api.winlink.org\r\n") != 0);
    CHECK(find(req, "\r\n\r\nkey=Ab%2B%2F%3Dc&Mode=AnyAll&HistoryHours=48&ServiceCodes=PUBLIC") != 0);
    CHECK(find(req, "Content-Length: 64\r\n") != 0);      /* the form's length */
    CHECK_EQ(strlen(find(req, "\r\n\r\n") + 4), 64);
    CHECK_EQ(wl_http_status_request(req, sizeof req, ""), -1);
    CHECK_EQ(wl_http_status_request(req, 100, "ABC"), -1);

    for (int piece = 1; piece <= 64; piece = piece * 2 + 1) {
        const char *a = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 11\r\n\r\n{\"a\":[1,2]}EXTRA";

        CHECK_EQ(feed(&h, a, piece), WLH_DONE);
        CHECK_STR(body_got, "{\"a\":[1,2]}");
        CHECK_EQ(wl_http_end(&h), 0);
        /* no length: the body until the close */
        CHECK_EQ(feed(&h, "HTTP/1.0 200 OK\nServer: x\n\n{\"b\":1}", piece), WLH_BODY);
        CHECK_STR(body_got, "{\"b\":1}");
        CHECK_EQ(wl_http_end(&h), 0);
        /* chunked */
        CHECK_EQ(feed(&h, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n4\r\n{\"c\"\r\n3;x=y\r\n:2}\r\n0\r\n\r\n", piece),
                 WLH_DONE);
        CHECK_STR(body_got, "{\"c\":2}");
        CHECK_EQ(wl_http_end(&h), 0);
    }
    /* refused: not 200, gzip, cut short, a bad chunk, not HTTP */
    CHECK_EQ(feed(&h, "HTTP/1.1 403 Forbidden\r\nContent-Length: 3\r\n\r\nno!", 5), WLH_ERROR);
    CHECK_EQ(wl_http_end(&h), -1);
    CHECK_EQ(body_n, 0);
    CHECK_EQ(feed(&h, "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\n\r\n\x1f\x8b", 7), WLH_ERROR);
    CHECK_EQ(body_n, 0);
    CHECK_EQ(feed(&h, "HTTP/1.1 200 OK\r\nContent-Length: 50\r\n\r\n{\"short\"", 7), WLH_BODY);
    CHECK_EQ(wl_http_end(&h), -1);
    CHECK_EQ(feed(&h, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n", 3), WLH_ERROR);
    CHECK_EQ(feed(&h, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nab", 3), WLH_BODY);
    CHECK_EQ(wl_http_end(&h), -1);
    CHECK_EQ(feed(&h, "SSH-2.0-x\r\n\r\n", 4), WLH_ERROR);
}

static char json[4096];
static int json_n;

static void emit(void *ctx, const char *s, int n)
{
    (void)ctx;
    for (int i = 0; i < n && json_n < (int)sizeof json - 1; i++)
        json[json_n++] = s[i];
    json[json_n] = 0;
}

static void catalog(void)
{
    struct wl_cat_line g;
    struct wl_cat c;
    const char *l;

    l = "K1ABC-10  FN42aa  14105.0 7103.5  [Pactor 3]";
    CHECK_EQ(wl_cat_line(l, (int)strlen(l), &g), 1);
    CHECK_STR(g.call, "K1ABC-10");
    CHECK_STR(g.grid, "FN42aa");
    CHECK_EQ(g.n, 2);
    CHECK_EQ(g.hz[0], 14105000);
    CHECK_EQ(g.hz[1], 7103500);
    CHECK_STR(g.mode[0], "Pactor 3");
    CHECK_STR(g.mode[1], "Pactor 3");
    CHECK_EQ(g.have_pos, 0);

    /* MHz and Hz, a mode a frequency, a position with signs */
    l = "N0CALL, 42.3601 -71.0589, 3.5875 MHz [ARDOP 500], 145050000 [Packet 1200]";
    CHECK_EQ(wl_cat_line(l, (int)strlen(l), &g), 1);
    CHECK_STR(g.call, "N0CALL");
    CHECK_EQ(g.have_pos, 1);
    CHECK_EQ(g.lat_e6, 42360100);
    CHECK_EQ(g.lon_e6, -71058900);
    CHECK_EQ(g.n, 2);
    CHECK_EQ(g.hz[0], 3587500);
    CHECK_EQ(g.hz[1], 145050000);
    CHECK_STR(g.mode[0], "ARDOP 500");
    CHECK_STR(g.mode[1], "Packet 1200");

    /* hemispheres; no mode */
    l = "K1ABC 41.5N 72.25W 10.1435";
    CHECK_EQ(wl_cat_line(l, (int)strlen(l), &g), 1);
    CHECK_EQ(g.lat_e6, 41500000);
    CHECK_EQ(g.lon_e6, -72250000);
    CHECK_EQ(g.n, 1);
    CHECK_EQ(g.hz[0], 10143500);
    CHECK_STR(g.mode[0], "");

    /* skipped: no call, no frequency, out of band, a header, a grid alone */
    l = "Callsign  Grid  Frequencies";
    CHECK_EQ(wl_cat_line(l, (int)strlen(l), &g), 0);
    l = "K1ABC FN42 [Pactor]";
    CHECK_EQ(wl_cat_line(l, (int)strlen(l), &g), 0);
    l = "K1ABC 12.345 99.9 1000";
    CHECK_EQ(wl_cat_line(l, (int)strlen(l), &g), 0);
    l = "FN42aa 14105.0";
    CHECK_EQ(wl_cat_line(l, (int)strlen(l), &g), 0);
    l = "PUB_PACTOR 2026/12/18 14:05";
    CHECK_EQ(wl_cat_line(l, (int)strlen(l), &g), 0);
    l = "K1ABC [unclosed 14105.0";
    CHECK_EQ(wl_cat_line(l, (int)strlen(l), &g), 1);           /* the rest read as words */
    CHECK_EQ(g.hz[0], 14105000);

    /* a whole body: JSON in Winlink's GatewayStatus shape */
    json_n = 0;
    wl_cat_begin(&c, "Pactor", emit, 0);
    {
        const char *body = "Public Pactor gateways\r\n\r\nK1ABC FN42aa 14105.0 [Pactor 3]\r\n"
                           "garbage line\r\nN0CALL 42.5 -71.5 7.1035\r\n";

        for (int i = 0; body[i]; i += 5)
            wl_cat_feed(&c, body + i, (int)strlen(body + i) < 5 ? (int)strlen(body + i) : 5);
    }
    CHECK_EQ(wl_cat_end(&c), 2);
    CHECK_EQ(c.channels, 2);
    CHECK_EQ(c.skipped, 2);
    CHECK_STR(json,
              "{\"Gateways\":[{\"Callsign\":\"K1ABC\",\"BaseCallsign\":\"K1ABC\",\"GatewayChannels\":[{\"Frequency\":14105000,"
              "\"SupportedModes\":\"Pactor 3\",\"Gridsquare\":\"FN42aa\",\"ServiceCode\":\"PUBLIC\"}]},"
              "{\"Callsign\":\"N0CALL\",\"BaseCallsign\":\"N0CALL\",\"Latitude\":42.500000,\"Longitude\":-71.500000,"
              "\"GatewayChannels\":[{\"Frequency\":7103500,\"SupportedModes\":\"Pactor\",\"Gridsquare\":\"\","
              "\"ServiceCode\":\"PUBLIC\"}]}],\"ResponseStatus\":{}}");

    /* random bytes: never more than the line holds, never a crash */
    srand(7);
    for (int k = 0; k < 2000; k++) {
        char r[WL_CAT_LINE + 40];
        int n = rand() % (int)sizeof r;

        for (int i = 0; i < n; i++)
            r[i] = (char)(rand() % 3 ? "K1ABC 14.105 [] -.,;0123456789NSEW"[rand() % 34] : rand());
        if (wl_cat_line(r, n, &g)) {
            CHECK(g.n >= 1 && g.n <= WL_CAT_FREQS);
            CHECK(g.call[0] != 0);
        }
    }
}

int main(void)
{
    heads();
    names();
    typed();
    dates();
    config();
    http();
    catalog();
    return check_done("test_wl_text");
}
