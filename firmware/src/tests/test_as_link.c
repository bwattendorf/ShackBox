/* AllStar Link's registration, node look-up and link messages
 * (app/as_link.c): the request and every documented answer, DNS packets
 * whole, cut short at every byte and spoilt, the texts. Nothing connects. */
#include "host.h"
#include "lib.h"
#include "as_link.h"

/* lib.h's names are the radio's: these three by hand */
void *malloc(__SIZE_TYPE__ n);
void free(void *p);
char *strstr(const char *a, const char *b);

static struct as_cfg cfg(const char *pw)
{
    struct as_cfg c;

    as_cfg_default(&c);
    c.on = 1;
    c.node = 63001;
    format(c.pw, sizeof c.pw, "%s", pw);
    return c;
}

static void test_build(void)
{
    struct as_cfg c = cfg("not-a-real-one");
    char o[AS_REG_OUT], small[200];
    const char *body = "{\"port\":4569,\"data\":{\"nodes\":{\"63001\":{\"node\":\"63001\",\"passwd\":"
                       "\"not-a-real-one\",\"remote\":0}}}}";
    char want[AS_REG_OUT];
    int n = as_reg_build(&c, o, sizeof o);

    format(want, sizeof want, "POST /v1/register HTTP/1.0\r\nHost: register.allstarlink.org\r\nUser-Agent: ShackBox\r\n"
           "Content-Type: application/json\r\nContent-Length: %d\r\nConnection: close\r\n\r\n%s", (int)strlen(body), body);
    CHECK_EQ(n, (int)strlen(want));
    CHECK_STR(o, want);

    /* too small: refused, and nothing of the password left in it */
    CHECK_EQ(as_reg_build(&c, small, sizeof small), -1);
    CHECK_STR(small, "");

    format(c.host, sizeof c.host, "host.test");
    CHECK(as_reg_build(&c, o, sizeof o) > 0 && strstr(o, "\r\nHost: host.test\r\n") != 0);
    format(c.host, sizeof c.host, "a b");
    CHECK_EQ(as_reg_build(&c, o, sizeof o), -1);
    format(c.host, sizeof c.host, "a\r\nX: y");
    CHECK_EQ(as_reg_build(&c, o, sizeof o), -1);

    c = cfg("a\"b\\c\x01");             /* its own quotes stay inside the string */
    CHECK(as_reg_build(&c, o, sizeof o) > 0 && strstr(o, "\"passwd\":\"a\\\"b\\\\c\\u0001\",") != 0);
    for (int i = 0; i < AS_PW - 1; i++)
        c.pw[i] = 1;                    /* the longest it can become: fits */
    c.pw[AS_PW - 1] = 0;
    c.host[0] = 0;
    CHECK(as_reg_build(&c, o, sizeof o) > 0);

    c = cfg("");
    CHECK_EQ(as_reg_build(&c, o, sizeof o), -1);
    c = cfg("x");
    c.node = 0;
    CHECK_EQ(as_reg_build(&c, o, sizeof o), -1);
}

static enum as_reg rd(const char *s, uint32_t node, uint32_t *r)
{
    return as_reg_read(s, (int)strlen(s), node, r);
}

static void test_read(void)
{
    static const char ok[] = "{\"ipaddr\":\"192.0.2.1\",\"port\":4569,\"refresh\":179,"
                             "\"data\":[\"63001 successfully registered @192.0.2.1:4569.\"]}";
    uint32_t r = 0;

    CHECK_EQ(rd(ok, 63001, &r), AS_REG_OK);
    CHECK_EQ(r, 179);
    CHECK_EQ(rd(ok, 3001, &r), AS_REG_UNCLEAR);         /* another node's message */
    CHECK_EQ(rd(ok, 6300, &r), AS_REG_UNCLEAR);
    CHECK_EQ(rd("{\"refresh\": 179,\"data\":[\"63001 failed authentication. Please check your password and node number.\"]}",
                63001, &r), AS_REG_BAD_LOGIN);
    CHECK_EQ(rd("{\"data\":[\"1999 not allowed. Please remove nodes below 2000 from aslreg.conf or iax.conf.\"]}",
                1999, &r), AS_REG_NOT_ALLOWED);
    CHECK_EQ(r, AS_REFRESH_DEF);
    CHECK_EQ(rd("{\"refresh\":0}", 1, &r), AS_REG_UNCLEAR);
    CHECK_EQ(r, AS_REFRESH_DEF);
    rd("{\"refresh\":1}", 1, &r);
    CHECK_EQ(r, AS_REFRESH_MIN);
    rd("{\"refresh\":99999999999999}", 1, &r);
    CHECK_EQ(r, AS_REFRESH_MAX);
    CHECK_EQ(rd("", 1, &r), AS_REG_UNCLEAR);
    CHECK_EQ(rd("<html>busy</html>", 63001, &r), AS_REG_UNCLEAR);
    for (int n = 0; n < (int)sizeof ok - 1; n++) {      /* cut anywhere: no crash, OK only once it says so */
        char *t = malloc((uint32_t)n + 1);

        memcpy(t, ok, (uint32_t)n);
        CHECK(as_reg_read(t, n, 63001, &r) == (n >= (int)(strstr(ok, "registered @") - ok) + 10 ? AS_REG_OK : AS_REG_UNCLEAR));
        free(t);
    }
}

static void test_wait(void)
{
    static const uint32_t w[] = { 30, 60, 120, 240, 480, 600, 600 };

    CHECK_EQ(as_reg_wait(AS_REG_OK, 179, 0), 179);
    for (int i = 0; i < 7; i++)
        CHECK_EQ(as_reg_wait(AS_REG_UNCLEAR, 179, i + 1), w[i]);
    CHECK_EQ(as_reg_wait(AS_REG_UNCLEAR, 179, 1000000), 600);
    CHECK_EQ(as_reg_wait(AS_REG_BAD_LOGIN, 179, 1), 0); /* a refused password is not sent again */
    CHECK_EQ(as_reg_wait(AS_REG_NOT_ALLOWED, 179, 1), 0);
}

static uint8_t pk[600];
static int pn;
static void b(int v) { pk[pn++] = (uint8_t)v; }
static void w16(int v) { b(v >> 8); b(v & 255); }
static void lab(const char *s) { b((int)strlen(s)); for (; *s; s++) b(*s); }

/* the answer: the question again, an SRV (its name a pointer), an A */
static int answer(int prio2, int with_a)
{
    int tgt;

    pn = as_srv_query(63001, 0x1234, pk, sizeof pk);
    pk[2] = 0x81;
    pk[3] = 0x80;
    pk[7] = (uint8_t)(prio2 >= 0 ? 2 : 1);
    pk[11] = (uint8_t)with_a;
    w16(0xC00C); w16(33); w16(1); w16(0); w16(60);
    w16(6 + 10 + 2);                    /* 4 words of node, then a pointer into the question */
    w16(10); w16(0); w16(4570);
    tgt = pn;
    lab("Node63001");
    w16(0xC000 | (12 + 5 + 5 + 6));     /* "nodes.allstarlink.org" in the question */
    if (prio2 >= 0) {
        w16(0xC00C); w16(33); w16(1); w16(0); w16(60); w16(6 + 5);
        w16(prio2); w16(0); w16(4999); lab("two"); b(0);
    }
    if (with_a) {
        w16(0xC000 | tgt); w16(1); w16(1); w16(0); w16(60); w16(4);
        b(192); b(0); b(2); b(77);
    }
    return pn;
}

static void test_dns(void)
{
    static const uint8_t q[] = "\x12\x34\x01\x00\x00\x01\x00\x00\x00\x00\x00\x00\x04_iax\x04_udp\x05" "63001"
                               "\x05nodes\x0b" "allstarlink\x03org\x00\x00\x21\x00\x01";
    struct as_srv s;
    uint8_t o[AS_DNS_OUT];
    int n = as_srv_query(63001, 0x1234, o, sizeof o);

    CHECK_EQ(n, (int)sizeof q - 1);
    CHECK(!memcmp(o, q, sizeof q - 1));
    CHECK(as_srv_query(AS_NODE_MAX, 1, o, sizeof o) > 0);
    CHECK_EQ(as_srv_query(0, 1, o, sizeof o), -1);
    CHECK_EQ(as_srv_query(AS_NODE_MAX + 1, 1, o, sizeof o), -1);
    CHECK_EQ(as_srv_query(63001, 1, o, 40), -1);

    n = answer(-1, 1);
    CHECK_EQ(as_srv_read(pk, n, 63001, 0x1234, &s), AS_DNS_OK);
    CHECK_EQ(s.port, 4570);
    CHECK_STR(s.name, "node63001.nodes.allstarlink.org");
    CHECK_EQ(s.ip, 0xC000024Du);
    CHECK_EQ(as_srv_read(pk, n, 63001, 0x1235, &s), AS_DNS_BAD);        /* not our question */
    CHECK_EQ(as_srv_read(pk, n, 63002, 0x1234, &s), AS_DNS_BAD);
    for (int k = 0; k < n; k++) {       /* cut short anywhere (its own heap block: ASan) */
        uint8_t *t = malloc((uint32_t)k + 1);

        memcpy(t, pk, (uint32_t)k);
        CHECK(as_srv_read(t, k, 63001, 0x1234, &s) == AS_DNS_BAD);
        free(t);
    }
    pk[2] |= 2;                         /* "cut short" said by the server */
    CHECK_EQ(as_srv_read(pk, n, 63001, 0x1234, &s), AS_DNS_BAD);

    n = answer(-1, 0);
    CHECK_EQ(as_srv_read(pk, n, 63001, 0x1234, &s), AS_DNS_OK);
    CHECK_EQ(s.ip, 0);
    n = answer(5, 0);                   /* the lower priority number is the one to use */
    CHECK_EQ(as_srv_read(pk, n, 63001, 0x1234, &s), AS_DNS_OK);
    CHECK_STR(s.name, "two");
    n = answer(20, 0);
    CHECK_EQ(as_srv_read(pk, n, 63001, 0x1234, &s), AS_DNS_OK);
    CHECK_EQ(s.port, 4570);

    n = as_srv_query(63001, 7, pk, sizeof pk);          /* no such node on line */
    pk[2] = 0x81;
    pk[3] = 0x83;
    CHECK_EQ(as_srv_read(pk, n, 63001, 7, &s), AS_DNS_NONE);
    pk[3] = 0x80;
    CHECK_EQ(as_srv_read(pk, n, 63001, 7, &s), AS_DNS_NONE);
    pk[3] = 0x82;
    CHECK_EQ(as_srv_read(pk, n, 63001, 7, &s), AS_DNS_BAD);

    /* a name that points at itself, and one byte spoilt at a time: it ends */
    n = answer(5, 1);
    pk[n - 16] = 0xC0;
    pk[n - 15] = (uint8_t)(n - 16);
    as_srv_read(pk, n, 63001, 0x1234, &s);
    for (int at = 12; at < n; at++)
        for (int v = 0; v < 256; v++) {
            uint8_t *t = malloc((uint32_t)n);
            int r;

            memcpy(t, pk, (uint32_t)n);
            t[at] = (uint8_t)v;
            r = as_srv_read(t, n, 63001, 0x1234, &s);
            if (!(r == AS_DNS_BAD || r == AS_DNS_NONE || (r == AS_DNS_OK && s.name[0] && s.port)))
                CHECK_EQ(r, AS_DNS_BAD);
            free(t);
        }
    CHECK(1);
}

static void test_text(void)
{
    char r[AS_TEXT_REPLY];
    static const struct { const char *in; enum as_text k; const char *out; } t[] = {
        { "!NEWKEY!", AS_TXT_KEYS, "!NEWKEY!" },        { "!NEWKEY1!", AS_TXT_KEYS, "!NEWKEY1!" },
        { "!IAXKEY!", AS_TXT_KEYS, "!IAXKEY! 1 1 0 0" }, { "!IAXKEY! 0 1 0 0", AS_TXT_KEYS, "!IAXKEY! 1 1 0 0" },
        { "!!DISCONNECT!!", AS_TXT_DISCONNECT, "" },    { "L T2000,R2001", AS_TXT_LINKS, "" },
        { "L", AS_TXT_LINKS, "" },                      { "L ", AS_TXT_LINKS, "" },
        { "K? * 2000 0 0", AS_TXT_KEYED, "" },          { "K 2000 2001 1 5", AS_TXT_KEYED, "" },
        { "T 2000 COMPLETE", AS_TXT_TELEMETRY, "" },    { "M 2000 hello", AS_TXT_MESSAGE, "" },
        { "", AS_TXT_OTHER, "" },                       { "Later", AS_TXT_OTHER, "" },
        { "!NEWKEY1!x", AS_TXT_OTHER, "" },             { "X 1", AS_TXT_OTHER, "" },
    };

    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        CHECK_EQ(as_text_in(t[i].in, (int)strlen(t[i].in), r), t[i].k);
        CHECK_STR(r, t[i].out);
        CHECK_EQ(as_text_in(t[i].in, (int)strlen(t[i].in) + 1, r), t[i].k);     /* with its NUL */
        CHECK_STR(r, t[i].out);
    }
}

int main(void)
{
    test_build();
    test_read();
    test_wait();
    test_dns();
    test_text();
    return check_done("as_link");
}
