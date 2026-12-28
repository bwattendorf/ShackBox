/* AllStar Link network node core (app/allstar.c): the ALLSTAR.TXT config,
 * the gate that keeps the node off (and never connecting while AllStarLink's
 * terms are open), the node-state mapping and the media-frame size. Pure; no
 * screen, radio, socket, clock or card. */
#include "host.h"
#include "lib.h"
#include "allstar.h"

static void test_default(void)
{
    struct as_cfg c;

    memset(&c, 0xAA, sizeof c);
    as_cfg_default(&c);
    CHECK_EQ(c.on, 0);
    CHECK_EQ(c.node, 0);
    CHECK_STR(c.host, "");
    CHECK_EQ(c.port, AS_PORT_DEF);
    CHECK_STR(c.pw, "");
    CHECK_EQ(c.bad, 0);

    as_cfg_default(0);          /* null: no crash */
}

static void test_parse_good(void)
{
    struct as_cfg c;
    const char *t =
        "# a comment\n"
        "\n"
        "ON=1\n"
        "NODE=63001\n"
        "SERVER=register.example.test\n"
        "PORT=4570\n"
        "PASSWORD=sekret-pw\n"
        "   # indented comment\n";

    CHECK_EQ(as_cfg_parse(&c, t, (int)strlen(t)), 0);   /* no bad lines */
    CHECK_EQ(c.on, 1);
    CHECK_EQ(c.node, 63001);
    CHECK_STR(c.host, "register.example.test");
    CHECK_EQ(c.port, 4570);
    CHECK_STR(c.pw, "sekret-pw");
    CHECK_EQ(c.bad, 0);
}

static void test_parse_trims_and_case(void)
{
    struct as_cfg c;
    const char *t =
        "  on = 0 \r\n"
        "Node= 40123\r\n"
        "  Server =  host.test  \r\n"
        "port=4569\n";

    CHECK_EQ(as_cfg_parse(&c, t, (int)strlen(t)), 0);
    CHECK_EQ(c.on, 0);
    CHECK_EQ(c.node, 40123);
    CHECK_STR(c.host, "host.test");    /* surrounding spaces and the CR gone */
    CHECK_EQ(c.port, 4569);
}

static void test_parse_bad(void)
{
    struct as_cfg c;
    const char *t =
        "ON=1\n"                /* good */
        "NOEQUALS\n"            /* no '=' */
        "WHAT=1\n"              /* unknown key */
        "NODE=12x4\n"           /* not a number */
        "PORT=0\n"              /* port 0 refused */
        "PORT=99999\n"          /* over 65535 */
        "NODE=99999999\n"       /* over AS_NODE_MAX */
        "SERVER=ok.test\n";     /* good */

    CHECK_EQ(as_cfg_parse(&c, t, (int)strlen(t)), 6);   /* six bad lines */
    CHECK_EQ(c.on, 1);
    CHECK_STR(c.host, "ok.test");
    CHECK_EQ(c.node, 0);        /* the bad NODE lines left it at the default */
    CHECK_EQ(c.port, AS_PORT_DEF);   /* the bad PORT lines left it at the default */
    CHECK_EQ(c.bad, 6);
}

static void test_parse_overlong(void)
{
    struct as_cfg c;
    char t[256];
    int n = 0, i;

    /* a host longer than AS_HOST does not fit: counted bad, never a crash,
     * and no overrun (the field is still NUL-ended and within AS_HOST) */
    n += (int)strlen(strcpy(t + n, "SERVER="));
    for (i = 0; i < AS_HOST + 20; i++)
        t[n++] = 'a';
    t[n++] = '\n';
    t[n] = 0;
    CHECK_EQ(as_cfg_parse(&c, t, n), 1);
    CHECK(c.bad == 1);
    CHECK((int)strlen(c.host) <= AS_HOST - 1);

    as_cfg_parse(&c, 0, 0);     /* null text: no crash, defaults */
    CHECK_EQ(c.bad, 0);
    CHECK_EQ(c.on, 0);
}

static void test_write_roundtrip(void)
{
    struct as_cfg a, b;
    char buf[600];
    int n;

    as_cfg_default(&a);
    a.on = 1;
    a.node = 630012;
    strcpy(a.host, "reg.test");
    a.port = 4569;
    strcpy(a.pw, "node-pw-123");

    n = as_cfg_write(&a, buf, sizeof buf, 0);   /* clear: for the card */
    CHECK(n > 0);
    CHECK(n < (int)sizeof buf);
    /* read it back: the same config */
    CHECK_EQ(as_cfg_parse(&b, buf, n), 0);
    CHECK_EQ(b.on, 1);
    CHECK_EQ(b.node, 630012);
    CHECK_STR(b.host, "reg.test");
    CHECK_EQ(b.port, 4569);
    CHECK_STR(b.pw, "node-pw-123");
}

static void test_favs(void)
{
    static const char t[] = "FAV=2000 A hub\nFAV= 63999\nFAV=x\nFAV=0 none\n";
    struct as_cfg a, b;
    char buf[600];
    int n;

    CHECK_EQ(as_cfg_parse(&a, t, sizeof t - 1), 2);
    CHECK_EQ(a.n_fav, 2);
    CHECK_EQ(a.fav[0].node, 2000);
    CHECK_STR(a.fav[0].name, "A hub");
    CHECK_EQ(a.fav[1].node, 63999);
    CHECK_STR(a.fav[1].name, "");
    as_fav_add(&a, 63999, 0);           /* called again: first, once */
    CHECK_EQ(a.n_fav, 2);
    CHECK_EQ(a.fav[0].node, 63999);
    CHECK_STR(a.fav[1].name, "A hub");
    for (uint32_t i = 1; i <= 7; i++)
        as_fav_add(&a, 5000 + i, "n");
    CHECK_EQ(a.n_fav, AS_FAVS);
    CHECK_EQ(a.fav[0].node, 5007);
    CHECK_EQ(a.fav[5].node, 5002);
    n = as_cfg_write(&a, buf, sizeof buf, 0);
    CHECK(n > 0);
    CHECK_EQ(as_cfg_parse(&b, buf, n), 0);
    CHECK_EQ(b.n_fav, AS_FAVS);
    CHECK_EQ(memcmp(a.fav, b.fav, sizeof a.fav), 0);
}

static int has_substr(const char *hay, const char *needle)
{
    int nl = (int)strlen(needle);
    for (const char *p = hay; *p; p++) {
        int i = 0;
        while (i < nl && p[i] == needle[i])
            i++;
        if (i == nl)
            return 1;
    }
    return 0;
}

static void test_write_masked(void)
{
    struct as_cfg a;
    char buf[600];

    as_cfg_default(&a);
    strcpy(a.pw, "secret");
    CHECK(as_cfg_write(&a, buf, sizeof buf, 1) > 0);    /* masked: for the screen/log */
    CHECK(has_substr(buf, "PASSWORD=******"));          /* six stars, not the word */
    CHECK(!has_substr(buf, "secret"));                  /* never the real password */

    /* a tiny buffer does not fit: -1, never an overrun */
    CHECK_EQ(as_cfg_write(&a, buf, 8, 0), -1);
    CHECK_EQ(as_cfg_write(0, buf, sizeof buf, 0), -1);
    CHECK_EQ(as_cfg_write(&a, 0, 10, 0), -1);
}

static struct as_cfg ready_cfg(void)
{
    struct as_cfg c;
    as_cfg_default(&c);
    c.on = 1;
    c.node = 63001;
    strcpy(c.host, "reg.test");
    strcpy(c.pw, "pw");
    return c;
}

static void test_gate(void)
{
    struct as_cfg c;
    struct as_live up = { 1 }, down = { 0 };

    /* off by default */
    as_cfg_default(&c);
    CHECK_EQ(as_gate(&c, &up), AS_OFF);
    CHECK_EQ(as_gate(0, &up), AS_OFF);

    /* the gate guides setup, step by step */
    c.on = 1;
    CHECK_EQ(as_gate(&c, &up), AS_NO_NODE);
    c.node = 63001;
    CHECK_EQ(as_gate(&c, &up), AS_NO_PASSWORD);
    strcpy(c.pw, "pw");
    CHECK_EQ(as_gate(&c, &down), AS_NO_WIFI);
    CHECK_EQ(as_gate(&c, 0), AS_NO_WIFI);

    /* everything the operator can set is set and Wi-Fi is up: in THIS build
     * (AS_TERMS_OK 0) the gate still blocks on the terms and never connects */
    CHECK_EQ(AS_TERMS_OK, 0);
    CHECK_EQ(as_gate(&c, &up), AS_TERMS);
    CHECK_EQ(as_may_connect(&c, &up), 0);

    /* every reason has its own words, and none is empty or "?" */
    for (int b = AS_READY; b <= AS_TERMS; b++) {
        const char *s = as_block_text((enum as_block)b);
        CHECK(s[0] != 0);
        CHECK(!host_same(s, "?"));
    }
    CHECK_STR(as_block_text((enum as_block)999), "?");
}

static void test_never_connects(void)
{
    /* the safety heart: with the terms open, no config at all makes
     * as_may_connect return 1 */
    struct as_cfg c = ready_cfg();
    struct as_live up = { 1 };

    CHECK_EQ(as_may_connect(&c, &up), 0);
    /* and the gate's answer, when all is set, is the terms block, so a page
     * can say why */
    CHECK_EQ(as_gate(&c, &up), AS_TERMS);
}

static void test_node_state(void)
{
    /* no machines yet: offline */
    CHECK_EQ(as_node_from(AS_ST_NONE, AS_ST_NONE), AS_NS_OFFLINE);
    CHECK_EQ(as_node_from(AS_ST_IDLE, AS_ST_NONE), AS_NS_OFFLINE);

    /* registration, before any call */
    CHECK_EQ(as_node_from(AS_ST_REQUESTING, AS_ST_NONE), AS_NS_REGISTERING);
    CHECK_EQ(as_node_from(AS_ST_AUTHENTICATING, AS_ST_NONE), AS_NS_REGISTERING);
    CHECK_EQ(as_node_from(AS_ST_REGISTERED, AS_ST_NONE), AS_NS_REGISTERED);
    CHECK_EQ(as_node_from(AS_ST_REGISTERED, AS_ST_IDLE), AS_NS_REGISTERED);

    /* a call wins over the registration: that is where the audio is */
    CHECK_EQ(as_node_from(AS_ST_REGISTERED, AS_ST_UP), AS_NS_UP);
    CHECK_EQ(as_node_from(AS_ST_REGISTERED, AS_ST_RINGING), AS_NS_RINGING);
    CHECK_EQ(as_node_from(AS_ST_REGISTERED, AS_ST_CALLING), AS_NS_RINGING);
    CHECK_EQ(as_node_from(AS_ST_REGISTERED, AS_ST_ACCEPTED), AS_NS_RINGING);
    CHECK_EQ(as_node_from(AS_ST_REGISTERED, AS_ST_AUTHENTICATING), AS_NS_RINGING);

    /* a hung-up call falls back to the registration */
    CHECK_EQ(as_node_from(AS_ST_REGISTERED, AS_ST_HUNGUP), AS_NS_REGISTERED);

    /* failures */
    CHECK_EQ(as_node_from(AS_ST_REJECTED, AS_ST_NONE), AS_NS_FAILED);
    CHECK_EQ(as_node_from(AS_ST_FAILED, AS_ST_NONE), AS_NS_FAILED);
    CHECK_EQ(as_node_from(AS_ST_REGISTERED, AS_ST_REJECTED), AS_NS_FAILED);
    CHECK_EQ(as_node_from(AS_ST_REGISTERED, AS_ST_FAILED), AS_NS_FAILED);

    for (int s = AS_NS_OFFLINE; s <= AS_NS_FAILED; s++) {
        const char *w = as_node_text((enum as_node_state)s);
        CHECK(w[0] != 0);
        CHECK(!host_same(w, "?"));
    }
    CHECK_STR(as_node_text((enum as_node_state)999), "?");
}

static void test_frame(void)
{
    /* 20 ms of 8 kHz mu-law is 160 samples = 160 bytes a frame */
    CHECK_EQ(AS_FRAME_SAMPLES, 160);
    CHECK_EQ(AS_FRAME_BYTES, 160);
    CHECK_EQ(AS_FRAME_RATE, 8000);
    CHECK_EQ(AS_FRAME_MS, 20);
}

int main(void)
{
    test_favs();
    test_default();
    test_parse_good();
    test_parse_trims_and_case();
    test_parse_bad();
    test_parse_overlong();
    test_write_roundtrip();
    test_write_masked();
    test_gate();
    test_never_connects();
    test_node_state();
    test_frame();
    return check_done("allstar");
}
