/* hbp.c and sha256.c: the DMR Homebrew packets built and parsed from the
 * layouts hbp.h quotes, and the login against a simulated master. The IDs,
 * callsigns and the password are placeholders; the master is this file's,
 * no network. SHA-256 against FIPS 180-4's examples; RPTK's hash against
 * one computed apart (Python's hashlib) for the challenge [H]'s MSTACK
 * example carries, 0a 7e d4 98. */
#include "host.h"
#include "../app/sha256.c"
#include "../app/hbp.c"

#define ID   310000101u
#define PASS "passw0rd"

static int has(const char *s, const char *w)
{
    for (; *s; s++)
        if (!strncmp(s, w, strlen(w)))
            return 1;
    return 0;
}

static int hex_is(const uint8_t *b, const char *hex)
{
    for (int i = 0; hex[2 * i]; i++) {
        unsigned v = 0;

        for (int k = 0; k < 2; k++) {
            char c = hex[2 * i + k];

            v = v * 16 + (unsigned)(c <= '9' ? c - '0' : c - 'a' + 10);
        }
        if (b[i] != v)
            return 0;
    }
    return 1;
}

static void sha(void)
{
    uint8_t h[32];
    static uint8_t mill[1000];
    struct sha256 s;

    sha256("abc", 3, h);
    CHECK(hex_is(h, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    sha256("", 0, h);
    CHECK(hex_is(h, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, h);
    CHECK(hex_is(h, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    /* a million 'a', in pieces that do not fall on the blocks */
    memset(mill, 'a', sizeof mill);
    sha256_init(&s);
    for (int i = 0; i < 1000; i++)
        sha256_add(&s, mill, 1000);
    sha256_end(&s, h);
    CHECK(hex_is(h, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
    sha256_init(&s);
    sha256_add(&s, "ab", 2);
    sha256_add(&s, "c", 1);
    sha256_end(&s, h);
    CHECK(hex_is(h, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    CHECK_EQ(s.bits, 0);                /* wiped */
}

static struct hbp_config cfg(void)
{
    struct hbp_config c = { "K1ABC", 446500000, 446500000, 1, 1, 0, 0, 0, "", "ShackBox", "" };

    return c;
}

static void packets(void)
{
    uint8_t b[400];
    static const uint8_t rptl[8] = { 'R', 'P', 'T', 'L', 0x00, 0x00, 0x22, 0x11 };     /* [H]'s example, ID 8721 */
    static const uint8_t ch[4] = { 0x0a, 0x7e, 0xd4, 0x98 };

    CHECK_EQ(hbp_rptl(b, 8721), 8);
    CHECK(!memcmp(b, rptl, 8));
    CHECK_EQ(hbp_rptk(b, ID, ch, PASS), 40);
    CHECK(!memcmp(b, "RPTK", 4));
    CHECK_EQ(get32(b + 4), ID);
    CHECK(hex_is(b + 8, "831878ed0730099ee00f419362c2c7a5b83d738ebbc285e52524933bb20e0aff"));
    CHECK_EQ(hbp_ping(b, ID), 11);
    CHECK(!memcmp(b, "RPTPING", 7));
    CHECK_EQ(get32(b + 7), ID);
    CHECK_EQ(hbp_rptcl(b, ID), 9);
    CHECK(!memcmp(b, "RPTCL", 5));
    CHECK_EQ(get32(b + 5), ID);

    CHECK_EQ(hbp_rpto(b, sizeof b, ID, "TS2=91;"), 15);
    CHECK(!memcmp(b, "RPTO", 4));
    CHECK(!memcmp(b + 8, "TS2=91;", 7));
    CHECK_EQ(hbp_rpto(b, sizeof b, ID, "a\nb"), -1);
    CHECK_EQ(hbp_rpto(b, 10, ID, "TS2=91;"), -1);
    char long_opts[HBP_OPTS_MAX + 2];
    memset(long_opts, 'x', sizeof long_opts - 1);
    long_opts[sizeof long_opts - 1] = 0;
    CHECK_EQ(hbp_rpto(b, sizeof b, ID, long_opts), -1);

    /* RPTC: [V]'s offsets, 302 bytes */
    struct hbp_config c = cfg();
    c.lat_e6 = 42360083;
    c.lon_e6 = -71058880;
    c.height_m = 7;
    c.cc = 3;
    c.power_dbm = 0;
    memset(b, 0xEE, sizeof b);
    CHECK_EQ(hbp_rptc(b, ID, &c), 302);
    CHECK(!memcmp(b, "RPTC", 4));
    CHECK_EQ(get32(b + 4), ID);
    CHECK(!memcmp(b + 8, "K1ABC   ", 8));
    CHECK(!memcmp(b + 16, "446500000", 9));
    CHECK(!memcmp(b + 25, "446500000", 9));
    CHECK(!memcmp(b + 34, "00", 2));
    CHECK(!memcmp(b + 36, "03", 2));
    CHECK(!memcmp(b + 38, "42.3601 ", 8));
    CHECK(!memcmp(b + 46, "-71.0589 ", 9));
    CHECK(!memcmp(b + 55, "007", 3));
    CHECK(!memcmp(b + 58, "                    ", 20));
    CHECK(!memcmp(b + 78, "ShackBox           ", 19));
    CHECK_EQ(b[97], '4');
    CHECK_EQ(b[98], ' ');
    CHECK_EQ(b[221], ' ');
    CHECK(!memcmp(b + 222, "ShackBox  ", 10));
    CHECK(!memcmp(b + 262, "ShackBox hotspot ", 17));
    CHECK_EQ(b[301], ' ');
    CHECK_EQ(b[302], 0xEE);             /* nothing past the end */
    for (int i = 8; i < 302; i++)
        CHECK(b[i] >= 0x20 && b[i] <= 0x7E);
    /* out of range values held in their fields */
    c.cc = 0;
    c.power_dbm = 200;
    c.height_m = 5000;
    c.rx_hz = 1440000000;
    c.lat_e6 = 0;
    c.lon_e6 = 0;
    c.description = "a\tb";
    hbp_rptc(b, ID, &c);
    CHECK(!memcmp(b + 36, "01", 2));
    CHECK(!memcmp(b + 34, "99", 2));
    CHECK(!memcmp(b + 55, "999", 3));
    CHECK(!memcmp(b + 16, "440000000", 9));
    CHECK(!memcmp(b + 38, "0.0000  ", 8));
    CHECK(!memcmp(b + 78, "a b", 3));

    /* DMRD both ways */
    uint8_t burst[33];
    for (int i = 0; i < 33; i++)
        burst[i] = (uint8_t)(i * 7 + 1);
    struct hbp_dmrd d = { 0x12, 3100001, 91, ID, 2, 0, HBP_FT_VOICE, 3, 0xDEADBEEF, burst }, e;
    CHECK_EQ(hbp_dmrd(b, &d), 55);
    CHECK(!memcmp(b, "DMRD", 4));
    CHECK_EQ(b[4], 0x12);
    CHECK_EQ(get24(b + 5), 3100001);
    CHECK_EQ(get24(b + 8), 91);
    CHECK_EQ(get32(b + 11), ID);
    CHECK_EQ(b[15], 0x83);              /* slot 2, group, voice, D */
    CHECK_EQ(get32(b + 16), 0xDEADBEEF);
    CHECK(!memcmp(b + 20, burst, 33));
    CHECK_EQ(b[53], 0);
    CHECK_EQ(b[54], 0);
    uint32_t v = 0;
    CHECK_EQ(hbp_parse(b, 55, ID, &v, &e), HBP_DMRD);
    CHECK_EQ(e.seq, 0x12);
    CHECK_EQ(e.src, 3100001);
    CHECK_EQ(e.dst, 91);
    CHECK_EQ(e.slot, 2);
    CHECK_EQ(e.priv, 0);
    CHECK_EQ(e.frame_type, HBP_FT_VOICE);
    CHECK_EQ(e.dtype, 3);
    CHECK_EQ(e.stream, 0xDEADBEEF);
    CHECK(e.burst == b + 20);
    CHECK_EQ(hbp_parse(b, 53, ID, &v, &e), HBP_DMRD);       /* [H]'s 53 */
    CHECK_EQ(hbp_parse(b, 52, ID, &v, &e), HBP_JUNK);
    CHECK_EQ(hbp_parse(b, 56, ID, &v, &e), HBP_JUNK);
    d.slot = 1;
    d.priv = 1;
    d.frame_type = HBP_FT_DATA_SYNC;
    d.dtype = 2;                        /* terminator with LC */
    hbp_dmrd(b, &d);
    CHECK_EQ(b[15], 0x62);
    hbp_parse(b, 55, ID, &v, &e);
    CHECK_EQ(e.slot, 1);
    CHECK_EQ(e.priv, 1);
    CHECK_EQ(e.frame_type, HBP_FT_DATA_SYNC);
    CHECK_EQ(e.dtype, 2);
    b[15] = 0xB0;                       /* frame type 3: unused */
    CHECK_EQ(hbp_parse(b, 55, ID, &v, &e), HBP_JUNK);
}

static void parsing(void)
{
    uint8_t b[20];
    uint32_t v = 0;
    struct hbp_dmrd d;
    /* [H]'s MSTACK example: ID 00040178, challenge 0a7ed498 */
    static const uint8_t mstack[14] = { 0x4d, 0x53, 0x54, 0x41, 0x43, 0x4b, 0x00, 0x04, 0x01, 0x78,
                                        0x0a, 0x7e, 0xd4, 0x98 };

    CHECK_EQ(hbp_parse(mstack, 14, 0x00040178, &v, &d), HBP_ACK);
    CHECK_EQ(v, 0x0a7ed498);
    CHECK_EQ(hbp_parse(mstack, 14, ID, &v, &d), HBP_JUNK);      /* not ours */
    memcpy(b, "RPTACK", 6);
    put32(b + 6, 0x11223344);
    CHECK_EQ(hbp_parse(b, 10, ID, &v, &d), HBP_ACK);
    CHECK_EQ(v, 0x11223344);
    CHECK_EQ(hbp_parse(b, 9, ID, &v, &d), HBP_JUNK);
    memcpy(b, "MSTNAK", 6);
    CHECK_EQ(hbp_parse(b, 6, ID, &v, &d), HBP_NAK);
    put32(b + 6, ID);
    CHECK_EQ(hbp_parse(b, 10, ID, &v, &d), HBP_NAK);            /* [H]'s, with the ID */
    put32(b + 6, ID + 1);
    CHECK_EQ(hbp_parse(b, 10, ID, &v, &d), HBP_JUNK);
    memcpy(b, "MSTPONG", 7);
    put32(b + 7, ID);
    CHECK_EQ(hbp_parse(b, 11, ID, &v, &d), HBP_PONG);
    memcpy(b, "RPTPONG", 7);
    CHECK_EQ(hbp_parse(b, 11, ID, &v, &d), HBP_PONG);
    CHECK_EQ(hbp_parse(b, 11, ID + 1, &v, &d), HBP_JUNK);
    memcpy(b, "MSTCL", 5);
    put32(b + 5, ID);
    CHECK_EQ(hbp_parse(b, 9, ID, &v, &d), HBP_CLOSE);
    CHECK_EQ(hbp_parse(b, 9, ID + 1, &v, &d), HBP_JUNK);
    CHECK_EQ(hbp_parse(b, 0, ID, &v, &d), HBP_JUNK);
    CHECK_EQ(hbp_parse((const uint8_t *)"RPT", 3, ID, &v, &d), HBP_JUNK);
}

/* a simulated master: answers each packet as [V] says */
static struct hbl l;
static uint32_t t;
static int sent_rptl, sent_rptk, sent_rptc, sent_rpto, sent_ping, sent_rptcl;
static uint8_t last_rptk[40];
static int master_up, master_naks_pass;

static void master(const uint8_t *p, int n)
{
    uint8_t a[16];
    uint32_t v = 0;
    struct hbp_dmrd d;
    enum hbp_kind k;

    if (n == 8 && !memcmp(p, "RPTL", 4))
        sent_rptl++;                    /* counted whether the master hears or not */
    if (!master_up)
        return;
    if (n == 8 && !memcmp(p, "RPTL", 4)) {
        memcpy(a, "RPTACK", 6);
        put32(a + 6, 0x0a7ed498);       /* the challenge */
    } else if (n == 40 && !memcmp(p, "RPTK", 4)) {
        sent_rptk++;
        memcpy(last_rptk, p, 40);
        if (master_naks_pass) {
            memcpy(a, "MSTNAK", 6);
            k = hbp_parse(a, 6, ID, &v, &d);
            hbl_heard(&l, t, k, v);
            return;
        }
        memcpy(a, "RPTACK", 6);
        put32(a + 6, ID);
    } else if (n == 302 && !memcmp(p, "RPTC", 4)) {
        sent_rptc++;
        memcpy(a, "RPTACK", 6);
        put32(a + 6, ID);
    } else if (n >= 8 && !memcmp(p, "RPTO", 4)) {
        sent_rpto++;
        memcpy(a, "RPTACK", 6);
        put32(a + 6, ID);
    } else if (n == 11 && !memcmp(p, "RPTPING", 7)) {
        sent_ping++;
        memcpy(a, "MSTPONG", 7);
        put32(a + 7, ID);
        k = hbp_parse(a, 11, ID, &v, &d);
        hbl_heard(&l, t, k, v);
        return;
    } else if (n == 9 && !memcmp(p, "RPTCL", 5)) {
        sent_rptcl++;
        return;
    } else {
        return;
    }
    k = hbp_parse(a, 10, ID, &v, &d);
    hbl_heard(&l, t, k, v);
}

/* @ms of time in 100 ms steps, every packet to the master */
static void run(uint32_t ms, int net)
{
    for (uint32_t e = 0; e <= ms; e += 100, t += 100) {
        uint8_t out[HBP_OUT_MAX];
        int n;

        while ((n = hbl_step(&l, t, net, out)) > 0)
            master(out, n);
    }
}

static void zero_counts(void)
{
    sent_rptl = sent_rptk = sent_rptc = sent_rpto = sent_ping = sent_rptcl = 0;
}

static void link_sm(void)
{
    struct hbp_config c = cfg();

    hbl_init(&l);
    t = 1000;
    master_up = 1;
    master_naks_pass = 0;
    zero_counts();
    hbl_want(&l, 1, ID, PASS, "", &c);
    run(0, 0);
    CHECK_EQ(l.state, HBL_NO_NET);
    run(300, 1);
    CHECK_EQ(l.state, HBL_LINKED);
    CHECK_EQ(sent_rptl, 1);
    CHECK_EQ(sent_rptk, 1);
    CHECK_EQ(sent_rptc, 1);
    CHECK_EQ(sent_rpto, 0);             /* no options */
    CHECK(hex_is(last_rptk + 8, "831878ed0730099ee00f419362c2c7a5b83d738ebbc285e52524933bb20e0aff"));
    CHECK_EQ(l.logins, 1);
    /* pings and pongs keep it */
    run(HBL_SILENT_MS * 2, 1);
    CHECK_EQ(l.state, HBL_LINKED);
    CHECK(sent_ping >= (HBL_SILENT_MS * 2) / HBL_PING_MS - 1);
    /* the master goes silent: lost, then back */
    master_up = 0;
    run(HBL_SILENT_MS + 200, 1);
    CHECK_EQ(l.state, HBL_WAITING);
    CHECK_EQ(l.losses, 1);
    master_up = 1;
    run(HBL_BACKOFF_MS + 500, 1);
    CHECK_EQ(l.state, HBL_LINKED);
    CHECK_EQ(l.logins, 2);

    /* options: sent after RPTC, linked after their ACK */
    zero_counts();
    hbl_want(&l, 1, ID, PASS, "TS2=91;", &c);
    run(300, 1);
    CHECK_EQ(sent_rptcl, 1);            /* a change: closed, logged in again */
    CHECK_EQ(sent_rptl, 1);
    CHECK_EQ(sent_rpto, 1);
    CHECK_EQ(l.state, HBL_LINKED);
    /* the same settings again: nothing */
    zero_counts();
    hbl_want(&l, 1, ID, PASS, "TS2=91;", &c);
    run(300, 1);
    CHECK_EQ(sent_rptl + sent_rptcl, 0);

    /* MSTNAK while linked: log in again at once */
    zero_counts();
    {
        uint8_t a[6];
        uint32_t v = 0;
        struct hbp_dmrd d;

        memcpy(a, "MSTNAK", 6);
        hbl_heard(&l, t, hbp_parse(a, 6, ID, &v, &d), v);
    }
    run(300, 1);
    CHECK_EQ(l.state, HBL_LINKED);
    CHECK_EQ(sent_rptl, 1);

    /* a wrong password: refused, not tried again for HBL_NAK_MS */
    zero_counts();
    master_naks_pass = 1;
    hbl_want(&l, 1, ID, "wrong", "", &c);
    run(500, 1);
    CHECK_EQ(l.state, HBL_WAITING);
    CHECK_STR(l.why, "password refused: check it and DMR ID");
    CHECK(!has(l.why, "wrong"));
    {                                   /* each step's refusal says which (#268) */
        static struct hbl r;
        static const struct { enum hbl_state at; const char *why; } step[] = {
            { HBL_LOGIN, "DMR ID refused: check it and ESSID" }, { HBL_AUTH, "password refused: check it and DMR ID" },
            { HBL_CONFIG, "setup refused: check CC, FREQ, OPTIONS" }, { HBL_OPTIONS, "setup refused: check CC, FREQ, OPTIONS" } };

        for (unsigned i = 0; i < sizeof step / sizeof step[0]; i++) {
            hbl_init(&r);
            r.want = 1;
            r.state = step[i].at;
            hbl_heard(&r, 1000, HBP_NAK, 0);
            CHECK_EQ(r.state, HBL_WAITING);
            CHECK_STR(r.why, step[i].why);
        }
    }
    int tries = sent_rptl;
    run(HBL_NAK_MS - 1000, 1);
    CHECK_EQ(sent_rptl, tries);
    master_naks_pass = 0;
    hbl_want(&l, 1, ID, PASS, "", &c);
    run(1500, 1);
    CHECK_EQ(l.state, HBL_LINKED);

    /* LINK off: RPTCL, the password wiped */
    zero_counts();
    hbl_want(&l, 0, ID, PASS, "", &c);
    run(100, 1);
    CHECK_EQ(sent_rptcl, 1);
    CHECK_EQ(l.state, HBL_OFF);
    CHECK_EQ(l.pass[0], 0);
    run(HBL_PING_MS * 2, 1);
    CHECK_EQ(sent_ping, 0);

    /* no master at all: HBL_TRIES requests, then a wait that doubles */
    hbl_init(&l);
    master_up = 0;
    zero_counts();
    hbl_want(&l, 1, ID, PASS, "", &c);
    run(HBL_ANSWER_MS * HBL_TRIES + 500, 1);
    CHECK_EQ(sent_rptl, HBL_TRIES);
    CHECK_EQ(l.state, HBL_WAITING);
    CHECK_EQ(l.backoff, HBL_BACKOFF_MS);
    run(HBL_BACKOFF_MS + HBL_ANSWER_MS * HBL_TRIES + 500, 1);
    CHECK_EQ(l.backoff, HBL_BACKOFF_MS * 2);

    /* switching off while linked: RPTCL now, the password wiped */
    master_up = 1;
    hbl_init(&l);
    hbl_want(&l, 1, ID, PASS, "", &c);
    run(300, 1);
    CHECK_EQ(l.state, HBL_LINKED);
    uint8_t out[9];
    CHECK_EQ(hbl_close_now(&l, out), 9);
    CHECK(!memcmp(out, "RPTCL", 5));
    CHECK_EQ(l.pass[0], 0);
    CHECK_EQ(hbl_close_now(&l, out), 0);

    /* what is not wanted: no ID, no password, no call, a password too long */
    hbl_init(&l);
    hbl_want(&l, 1, 0, PASS, "", &c);
    CHECK(!l.want);
    hbl_want(&l, 1, ID, "", "", &c);
    CHECK(!l.want);
    struct hbp_config nc = c;
    nc.call[0] = 0;
    hbl_want(&l, 1, ID, PASS, "", &nc);
    CHECK(!l.want);
    char lp[HBP_PASS_MAX + 2];
    memset(lp, 'p', sizeof lp - 1);
    lp[sizeof lp - 1] = 0;
    hbl_want(&l, 1, ID, lp, "", &c);
    CHECK(!l.want);
    CHECK_STR(hbl_state_name(HBL_LINKED), "linked");
    CHECK_STR(hbl_state_name(42), "?");
}

int main(void)
{
    sha();
    packets();
    parsing();
    link_sm();
    return check_done("test_hbp");
}
