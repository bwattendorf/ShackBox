/* dextra.c: DExtra's packets, built and parsed, and the link's state
 * against a simulated reflector. The byte arrays are written here from the
 * layouts dextra.h quotes; the callsigns are placeholders. */
#include "host.h"
#include "../app/dextra.c"

static int same_bytes(const uint8_t *a, const uint8_t *b, int n)
{
    for (int i = 0; i < n; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

static void calls(void)
{
    char c[9];

    CHECK_EQ(dextra_call8("N0CALL", c), 0);
    CHECK_STR(c, "N0CALL  ");
    CHECK_EQ(dextra_call8("w1aw", c), 0);
    CHECK_STR(c, "W1AW    ");
    CHECK_EQ(dextra_call8("AB1CDEFG", c), 0);       /* 8: the field full */
    CHECK_STR(c, "AB1CDEFG");
    CHECK_EQ(dextra_call8("AB1CDEFGH", c), -1);     /* 9: too long */
    CHECK_STR(c, "");
    CHECK_EQ(dextra_call8("N0CALL/P", c), -1);      /* no '/' in D-STAR's 8 */
    CHECK_EQ(dextra_call8("", c), -1);

    char r[7];
    CHECK_EQ(dextra_ref("xrf012", r), 0);
    CHECK_STR(r, "XRF012");
    CHECK_EQ(dextra_ref("XRF12", r), -1);
    CHECK_EQ(dextra_ref("XRF0123", r), -1);
    CHECK_EQ(dextra_ref("REF001", r), -1);          /* DPlus: not here */
    CHECK_EQ(dextra_ref("XRFA12", r), -1);
    CHECK_STR(r, "");

    /* dextra_dstar_ref: XRF and XLX accepted (both link as DExtra),
     * REF and DCS refused */
    int xlx = -1;
    CHECK_EQ(dextra_dstar_ref("xrf012", r, &xlx), 0);
    CHECK_STR(r, "XRF012");
    CHECK_EQ(xlx, 0);
    CHECK_EQ(dextra_dstar_ref("xlx307", r, &xlx), 0);
    CHECK_STR(r, "XLX307");
    CHECK_EQ(xlx, 1);
    CHECK_EQ(dextra_dstar_ref("XLXusa", r, &xlx), 0);   /* XLX: letters allowed */
    CHECK_STR(r, "XLXUSA");
    CHECK_EQ(xlx, 1);
    CHECK_EQ(dextra_dstar_ref("xlx012", r, 0), 0);      /* is_xlx may be NULL */
    CHECK_STR(r, "XLX012");
    xlx = -1;
    CHECK_EQ(dextra_dstar_ref("XRFusa", r, &xlx), -1);  /* XRF: digits only */
    CHECK_STR(r, "");
    CHECK_EQ(xlx, 0);
    CHECK_EQ(dextra_dstar_ref("REF001", r, &xlx), -1);  /* DPlus: no open link */
    CHECK_EQ(dextra_dstar_ref("DCS002", r, &xlx), -1);  /* DCS: no open link */
    CHECK_EQ(dextra_dstar_ref("XLX30", r, &xlx), -1);   /* too short */
    CHECK_EQ(dextra_dstar_ref("XLX3070", r, &xlx), -1); /* too long */
    CHECK_EQ(dextra_dstar_ref("", r, &xlx), -1);

    char h[40];
    dextra_ref_host("XRF012", h, sizeof h);
    CHECK_STR(h, "xrf012.xreflector.net");
    dextra_ref_host("XRF012", h, 8);                /* cut, ended */
    CHECK_STR(h, "xrf012.");

    CHECK(dextra_host_ok("xrf012.xreflector.net"));
    CHECK(dextra_host_ok("192.0.2.7"));
    CHECK(dextra_host_ok("A-B.EXAMPLE"));
    CHECK(!dextra_host_ok(""));
    CHECK(!dextra_host_ok(".example"));
    CHECK(!dextra_host_ok("example."));
    CHECK(!dextra_host_ok("a..b"));
    CHECK(!dextra_host_ok("a.-b"));
    CHECK(!dextra_host_ok("a b"));
    CHECK(!dextra_host_ok("0123456789012345678901234567890123456789"));   /* 40 */

    uint32_t ip = 0;
    CHECK(dextra_ipv4("192.0.2.7", &ip));
    CHECK_EQ(ip, 0xC0000207u);
    CHECK(dextra_ipv4("0.0.0.0", &ip));
    CHECK(!dextra_ipv4("256.0.0.1", &ip));
    CHECK(!dextra_ipv4("1.2.3", &ip));
    CHECK(!dextra_ipv4("1.2.3.4.5", &ip));
    CHECK(!dextra_ipv4("1.2.3.4 ", &ip));
    CHECK(!dextra_ipv4("1..3.4", &ip));
    CHECK(!dextra_ipv4("0001.2.3.4", &ip));
    CHECK(!dextra_ipv4("xrf012.xreflector.net", &ip));
}

static const char CALL[9] = "N0CALL  ";

static void packets(void)
{
    uint8_t p[16];
    static const uint8_t link_c[11] = { 'N', '0', 'C', 'A', 'L', 'L', ' ', ' ', 'B', 'C', 0 };
    static const uint8_t unlink[11] = { 'N', '0', 'C', 'A', 'L', 'L', ' ', ' ', 'B', ' ', 0 };
    static const uint8_t poll[9] = { 'N', '0', 'C', 'A', 'L', 'L', ' ', ' ', 0 };

    CHECK_EQ(dextra_link_packet(p, CALL, 'C'), 11);
    CHECK(same_bytes(p, link_c, 11));
    CHECK_EQ(dextra_link_packet(p, CALL, ' '), 11);
    CHECK(same_bytes(p, unlink, 11));
    CHECK_EQ(dextra_poll_packet(p, CALL), 9);
    CHECK(same_bytes(p, poll, 9));
}

/* the reflector's answers and stream packets, made here */
static int ack(uint8_t *p, char mod, const char *word)
{
    dextra_link_packet(p, CALL, mod);
    p[10] = (uint8_t)word[0];
    p[11] = (uint8_t)word[1];
    p[12] = (uint8_t)word[2];
    p[13] = 0;
    return 14;
}

static int dsvt_header(uint8_t *p, uint16_t id)
{
    static const char h[40] = "\0\0\0XRF012 GXRF012 CCQCQCQ  W1AW    TEST";

    memset(p, 0, 56);
    memcpy(p, "DSVT", 4);
    p[4] = 0x10;
    p[8] = 0x20;
    p[10] = p[11] = 1;
    p[12] = (uint8_t)id;
    p[13] = (uint8_t)(id >> 8);
    p[14] = 0x80;
    memcpy(p + 15, h, 39);              /* the P_FCS left 0: not checked */
    return 56;
}

static int dsvt_voice(uint8_t *p, uint16_t id, int seq, int last)
{
    memset(p, 0, 27);
    memcpy(p, "DSVT", 4);
    p[4] = 0x20;
    p[8] = 0x20;
    p[10] = p[11] = 1;
    p[12] = (uint8_t)id;
    p[13] = (uint8_t)(id >> 8);
    p[14] = (uint8_t)(seq | (last ? DSVT_LAST : 0));
    for (int i = 0; i < 9; i++)
        p[15 + i] = (uint8_t)(seq * 16 + i);
    p[24] = 0x16;
    p[25] = 0x29;
    p[26] = 0xF5;                       /* filler 0x66 scrambled */
    return 27;
}

static void parsing(void)
{
    uint8_t p[64];
    struct dsvt v;
    int n;

    n = ack(p, 'C', "ACK");
    CHECK_EQ(dextra_parse(p, n, CALL, 'C', &v), DX_ACK);
    CHECK_EQ(dextra_parse(p, n, CALL, 'D', &v), DX_JUNK);       /* for another module */
    n = ack(p, 'C', "NAK");
    CHECK_EQ(dextra_parse(p, n, CALL, 'C', &v), DX_REFUSED);
    n = ack(p, ' ', "ACK");
    CHECK_EQ(dextra_parse(p, n, CALL, 'C', &v), DX_UNLINKED);
    n = ack(p, 'C', "ACK");
    p[0] = 'W';                         /* someone else's */
    CHECK_EQ(dextra_parse(p, n, CALL, 'C', &v), DX_JUNK);
    dextra_poll_packet(p, "XRF012  ");
    CHECK_EQ(dextra_parse(p, 9, CALL, 'C', &v), DX_POLL);

    n = dsvt_header(p, 0x1234);
    CHECK_EQ(dextra_parse(p, n, CALL, 'C', &v), DX_HEADER);
    CHECK_EQ(v.id, 0x1234);
    CHECK(v.hdr == p + 15);
    CHECK_EQ(dextra_parse(p, n - 1, CALL, 'C', &v), DX_JUNK);  /* short */
    p[4] = 0x20;
    CHECK_EQ(dextra_parse(p, n, CALL, 'C', &v), DX_JUNK);      /* a header's size, voice's type */
    n = dsvt_voice(p, 0x1234, 20, 1);
    CHECK_EQ(dextra_parse(p, n, CALL, 'C', &v), DX_VOICE);
    CHECK_EQ(v.seq, 20);
    CHECK_EQ(v.last, 1);
    CHECK(v.ambe == p + 15 && v.slow == p + 24);
    p[14] = 21;                         /* no such counter */
    CHECK_EQ(dextra_parse(p, n, CALL, 'C', &v), DX_JUNK);
    p[14] = 3;
    p[0] = 'X';
    CHECK_EQ(dextra_parse(p, n, CALL, 'C', &v), DX_JUNK);      /* not DSVT */

    /* anything else: junk, never a crash */
    for (n = 0; n < 64; n++) {
        for (int i = 0; i < 64; i++)
            p[i] = (uint8_t)(i * 37 + n);
        CHECK(dextra_parse(p, n, CALL, 'C', &v) != DX_ACK || n == 14);
    }
    CHECK_EQ(dextra_parse(0, 27, CALL, 'C', &v), DX_JUNK);
    CHECK_EQ(dextra_parse(p, -1, CALL, 'C', &v), DX_JUNK);
}

/* ------------------------------------------------------------ the simulated reflector */

static struct {
    int accept;                         /* answers link requests with ACK (0: NAK, -1: silent) */
    int up;                             /* running (a restart: down, then up knowing no one) */
    int linked;
    char mod;
    int links, unlinks, polls, junk;
} ref;

/* a packet from the client */
static void ref_rx(const uint8_t *p, int n)
{
    if (!ref.up)
        return;
    if (n == 11 && !memcmp(p, CALL, 8)) {
        if (p[9] == ' ') {
            ref.unlinks++;
            ref.linked = 0;
        } else {
            ref.links++;
            ref.mod = (char)p[9];
            ref.linked = ref.accept > 0;
        }
    } else if (n == 9 && !memcmp(p, CALL, 8)) {
        ref.polls++;
    } else {
        ref.junk++;
    }
}

/* the client's side: the link stepped until it has nothing to send */
static struct dxl l;
static uint32_t t;

static void client(int net)
{
    uint8_t out[DEXTRA_LINK_LEN];
    int n, guard = 0;

    while ((n = dxl_step(&l, t, net, out)) > 0 && guard++ < 4) {
        uint8_t reply[14];

        ref_rx(out, n);
        if (ref.up && n == 11 && out[9] != ' ' && ref.accept >= 0) {
            int k = ack(reply, (char)out[9], ref.accept ? "ACK" : "NAK");
            struct dsvt v;

            dxl_heard(&l, t, dextra_parse(reply, k, l.call8, l.mod, &v));
        }
    }
    CHECK(guard < 4);                   /* never a burst */
}

/* @ms pass, 100 ms at a time; the reflector's keep-alive every 3 s while it has us */
static void run(uint32_t ms, int net)
{
    for (uint32_t end = t + ms; t < end; t += 100) {
        if (ref.up && ref.linked && t % 3000 == 0) {
            uint8_t p[9];
            struct dsvt v;

            dextra_poll_packet(p, "XRF012  ");
            if (net)
                dxl_heard(&l, t, dextra_parse(p, 9, l.call8, l.mod, &v));
        }
        client(net);
    }
}

static void link_sm(void)
{
    memset(&ref, 0, sizeof ref);
    ref.accept = 1;
    ref.up = 1;
    t = 1000;
    dxl_init(&l);
    run(1000, 1);
    CHECK_EQ(l.state, DXL_OFF);         /* LINK off: nothing sent */
    CHECK_EQ(ref.links + ref.polls + ref.junk, 0);

    /* linked at once */
    dxl_want(&l, 1, CALL, 'C');
    run(100, 1);
    CHECK_EQ(l.state, DXL_LINKED);
    CHECK_EQ(ref.links, 1);
    CHECK_EQ(ref.mod, 'C');
    /* keep-alives every 5 s, and the reflector's keep it up */
    run(60000, 1);
    CHECK_EQ(l.state, DXL_LINKED);
    CHECK(ref.polls >= 11 && ref.polls <= 13);
    CHECK_EQ(ref.links, 1);

    /* the reflector restarts: it forgets us and goes quiet */
    ref.up = 0;
    ref.linked = 0;
    run(DXL_SILENT_MS + 200, 1);
    CHECK_EQ(l.state, DXL_WAITING);
    CHECK_STR(l.why, "reflector silent");
    CHECK_EQ(l.losses, 1);
    ref.up = 1;
    run(DXL_BACKOFF_MS + 200, 1);
    CHECK_EQ(l.state, DXL_LINKED);      /* linked again, soon */
    CHECK_EQ(ref.links, 2);

    /* Wi-Fi lost: nothing sent, the state says so; linked again once back */
    int before = ref.links + ref.polls + ref.unlinks;
    run(20000, 0);
    CHECK_EQ(l.state, DXL_NO_NET);
    CHECK_EQ(ref.links + ref.polls + ref.unlinks, before);
    run(200, 1);
    CHECK_EQ(l.state, DXL_LINKED);

    /* another module: unlink, then link there */
    ref.unlinks = 0;
    dxl_want(&l, 1, CALL, 'D');
    run(200, 1);
    CHECK_EQ(ref.unlinks, 1);
    CHECK_EQ(ref.mod, 'D');
    CHECK_EQ(l.state, DXL_LINKED);

    /* LINK off: one unlink, then silence */
    dxl_want(&l, 0, CALL, 'D');
    run(100, 1);
    CHECK_EQ(ref.unlinks, 2);
    CHECK_EQ(l.state, DXL_OFF);
    before = ref.links + ref.polls + ref.unlinks + ref.junk;
    run(30000, 1);
    CHECK_EQ(ref.links + ref.polls + ref.unlinks + ref.junk, before);
}

static void no_answer_and_refusal(void)
{
    memset(&ref, 0, sizeof ref);
    ref.up = 1;
    ref.accept = -1;                    /* silent */
    t = 5000;
    dxl_init(&l);
    dxl_want(&l, 1, CALL, 'A');
    run(DXL_ANSWER_MS * DXL_TRIES + 200, 1);
    CHECK_EQ(ref.links, DXL_TRIES);     /* a few requests, 2 s apart */
    CHECK_EQ(l.state, DXL_WAITING);
    CHECK_STR(l.why, "no answer");
    /* then backing off: 5 s, 10 s, 20 s ... at most 60 s, never a busy loop */
    run(60000, 1);
    CHECK(ref.links <= DXL_TRIES * 4);
    int before = ref.links;
    run(10 * 60000, 1);
    CHECK(ref.links - before <= 10 * DXL_TRIES + DXL_TRIES);
    CHECK(ref.links - before >= 8 * DXL_TRIES);
    CHECK_EQ(l.backoff, DXL_BACKOFF_MAX);

    /* refused: waits, then tries again */
    memset(&ref, 0, sizeof ref);
    ref.up = 1;
    ref.accept = 0;
    dxl_init(&l);
    dxl_want(&l, 1, CALL, 'A');
    run(100, 1);
    CHECK_EQ(l.state, DXL_WAITING);
    CHECK(l.refused);
    CHECK_STR(l.why, "refused");
    CHECK_EQ(ref.links, 1);
    run(DXL_BACKOFF_MS + 100, 1);
    CHECK_EQ(ref.links, 2);
    ref.accept = 1;
    run(DXL_BACKOFF_MS * 2 + 100, 1);
    CHECK_EQ(l.state, DXL_LINKED);
    CHECK(!l.refused);

    /* switching off: the unlink handed over, nothing more */
    uint8_t out[11];
    CHECK_EQ(dxl_unlink_now(&l, out), 11);
    CHECK_EQ(out[9], ' ');
    CHECK_EQ(l.state, DXL_OFF);
    CHECK_EQ(dxl_unlink_now(&l, out), 0);
    CHECK_EQ(dxl_step(&l, t, 1, out), 0);

    /* no call: LINK on does nothing */
    dxl_init(&l);
    dxl_want(&l, 1, "", 'A');
    CHECK_EQ(dxl_step(&l, t, 1, out), 0);
    CHECK_EQ(l.state, DXL_OFF);
    dxl_want(&l, 1, CALL, 0);           /* nor without a module */
    CHECK_EQ(dxl_step(&l, t, 1, out), 0);
    /* a call shorter than 8 (or "", hotspot.c with no call set): read
       only to its end, nothing past it taken (ASan found 7 bytes read past
       "" in the simulator) */
    {
        static const char shortc[16] = { 'A', 'B', 0, 'X', 'X', 'X', 'X', 'X', 'X', 'X', 'X' };
        static const char empty[16] = { 0, 'Y', 'Y', 'Y', 'Y', 'Y', 'Y', 'Y', 'Y' };

        dxl_want(&l, 0, shortc, 'A');
        CHECK_STR(l.want_call, "AB");
        for (int i = 2; i <= DEXTRA_CALL_LEN; i++)
            CHECK_EQ(l.want_call[i], 0);
        dxl_want(&l, 1, empty, 'A');
        CHECK_EQ(l.want, 0);
        for (int i = 0; i <= DEXTRA_CALL_LEN; i++)
            CHECK_EQ(l.want_call[i], 0);
    }
}

/* the relay's packets, byte by byte against [K]'s list, and back
 * through dextra_parse; the header against dstar_core's own P_FCS check */
static const char no_call[9] = "";

static void relay(void)
{
    uint8_t h[41], b[56], ambe[9], slow[3];
    struct dsvt v;
    char f[9];
    static const uint8_t head[12] = { 'D', 'S', 'V', 'T', 0x10, 0, 0, 0, 0x20, 0, 1, 1 };
    static const uint8_t voice[12] = { 'D', 'S', 'V', 'T', 0x20, 0, 0, 0, 0x20, 0, 1, 1 };

    CHECK_EQ(dextra_relay_header(h, "xrf012", 'C', "K1ABC   ", "N0CALL", "705"), 0);
    dstar_field(h + DSTAR_H_RPT2, 8, f);
    CHECK_STR(f, "XRF012 C");
    dstar_field(h + DSTAR_H_RPT1, 8, f);
    CHECK_STR(f, "K1ABC  B");
    dstar_field(h + DSTAR_H_YOUR, 8, f);
    CHECK_STR(f, "CQCQCQ");
    dstar_field(h + DSTAR_H_MY1, 8, f);
    CHECK_STR(f, "N0CALL");
    dstar_field(h + DSTAR_H_MY2, 4, f);
    CHECK_STR(f, "705");
    uint8_t chk[41];
    memcpy(chk, h, 41);
    dstar_header_fcs(chk);
    CHECK(!memcmp(chk + 39, h + 39, 2));
    CHECK_EQ(dextra_relay_header(h, "REF001", 'C', "K1ABC   ", "N0CALL", ""), -1);
    CHECK_EQ(dextra_relay_header(h, "XRF012", 0, "K1ABC   ", "N0CALL", ""), -1);
    CHECK_EQ(dextra_relay_header(h, "XRF012", 'C', no_call, "N0CALL", ""), -1);
    dextra_relay_header(h, "XRF012", 'C', "K1ABC   ", "N0CALL", "705");

    CHECK_EQ(dsvt_header_packet(b, 0x1234, h), 56);
    CHECK(!memcmp(b, head, 12));
    CHECK_EQ(b[12], 0x34);
    CHECK_EQ(b[13], 0x12);
    CHECK_EQ(b[14], 0x80);
    CHECK(!memcmp(b + 15, h, 41));
    CHECK_EQ(dextra_parse(b, 56, "K1ABC   ", 'C', &v), DX_HEADER);
    CHECK_EQ(v.id, 0x1234);
    CHECK(v.hdr == b + 15);

    for (int i = 0; i < 9; i++)
        ambe[i] = (uint8_t)(0x11 * i);
    slow[0] = 0x70;
    slow[1] = 0x4F;
    slow[2] = 0x93;
    CHECK_EQ(dsvt_voice_packet(b, 0x1234, 7, 0, ambe, slow), 27);
    CHECK(!memcmp(b, voice, 12));
    CHECK_EQ(b[12], 0x34);
    CHECK_EQ(b[14], 7);
    CHECK(!memcmp(b + 15, ambe, 9));
    CHECK(!memcmp(b + 24, slow, 3));
    CHECK_EQ(dextra_parse(b, 27, "K1ABC   ", 'C', &v), DX_VOICE);
    CHECK_EQ(v.seq, 7);
    CHECK_EQ(v.last, 0);
    dsvt_voice_packet(b, 0x1234, 20, 1, ambe, slow);
    CHECK_EQ(b[14], 20 | 0x40);         /* [K]: the last frame's counter plus 0x40 */
    CHECK_EQ(dextra_parse(b, 27, "K1ABC   ", 'C', &v), DX_VOICE);
    CHECK_EQ(v.seq, 20);
    CHECK_EQ(v.last, 1);
    dsvt_voice_packet(b, 1, 21, 0, ambe, slow);         /* out of range: 0 */
    CHECK_EQ(b[14], 0);
}

int main(void)
{
    relay();
    calls();

    packets();
    parsing();
    link_sm();
    no_answer_and_refusal();
    return check_done("test_dextra");
}
