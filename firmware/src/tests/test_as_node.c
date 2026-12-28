/* app/as_node.c: the AllStar node that calls out, with the real wire
 * library (crates/iax2, the PC's build), against a far node written here
 * from RFC 5456's frames: registration first, the DNS look-up, the call,
 * voice both ways, the link messages, every way it ends, and that nothing
 * goes out while the gate is shut. Made-up node numbers and addresses.
 *
 * AS_PEER=ip:port ./test_as_node: the call part against a real Asterisk
 * there instead (docs/ALLSTAR.md "Tried against Asterisk"). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include "host.h"
#include "as_node.h"

static struct as_node n;
static const struct as_live up = { 1 }, down = { 0 };
static uint32_t now;

/* ---- the socket: what the node sent, and where to */
static struct {
    int open, opens, ready, sent;
    char host[80];
    uint32_t ip;
    uint16_t port;
    uint8_t last[400];
    int last_n;
    int regs, reg_no;
    uint32_t dns;
    int played;
    int16_t pcm[8000];
    int hush;                           /* the far node answers nothing */
} s;
static void far_rx(const uint8_t *p, int k);

static void io_open(void *a, const char *h, uint32_t ip, uint16_t port)
{
    (void)a;
    s.open = 1;
    s.opens++;
    snprintf(s.host, sizeof s.host, "%s", h);
    s.ip = ip;
    s.port = port;
}
static void io_close(void *a) { (void)a; s.open = 0; }
static int io_ready(void *a) { (void)a; return s.ready; }
static int real_fd = -1;
static struct sockaddr_in real_to;
static int io_send(void *a, const uint8_t *p, int k)
{
    (void)a;
    CHECK(s.open);
    s.sent++;
    s.last_n = k;
    memcpy(s.last, p, (size_t)k);
    if (real_fd >= 0)
        sendto(real_fd, p, (size_t)k, 0, (struct sockaddr *)&real_to, sizeof real_to);
    else if (s.port != 53 && !s.hush)
        far_rx(p, k);
    return 1;
}
static uint32_t io_dns(void *a) { (void)a; return s.dns; }
static int io_reg(void *a) { (void)a; if (s.reg_no) return -1; s.regs++; return 0; }
static void io_play(void *a, const int16_t *p, int k)
{
    (void)a;
    for (int i = 0; i < k; i++)
        s.pcm[s.played++ % 8000] = p[i];
}
static const struct as_node_io io = { 0, io_open, io_close, io_ready, io_send, io_dns, io_reg, io_play };

/* ---- the far node: full frames as RFC 5456 8.1.1 has them */
static struct {
    uint16_t us;                        /* the caller's call number */
    uint8_t o, i;                       /* its sequence numbers */
    int news, reject, hangups, texts, voices, mute;
    char text[64];
    char called[16], calling[16], user[16];
    uint8_t q[16][300];
    int qn[16], qw, qr;
} far;

static void far_put(const uint8_t *p, int k)
{
    memcpy(far.q[far.qw % 16], p, (size_t)k);
    far.qn[far.qw++ % 16] = k;
}
static void far_full(int type, int sub, const void *pay, int k)
{
    uint8_t b[300] = { 0x80 | 7, 9, (uint8_t)(far.us >> 8), (uint8_t)far.us };

    b[4] = (uint8_t)(now >> 24), b[5] = (uint8_t)(now >> 16), b[6] = (uint8_t)(now >> 8), b[7] = (uint8_t)now;
    b[8] = far.o, b[9] = far.i, b[10] = (uint8_t)type, b[11] = (uint8_t)sub;
    if (k)
        memcpy(b + 12, pay, (size_t)k);
    if (!(type == 6 && sub == 4))       /* an ACK takes no number */
        far.o++;
    far_put(b, 12 + k);
}
static void ie(const uint8_t *p, int k, int id, char *out)
{
    *out = 0;
    for (int i = 12; i + 1 < k; i += 2 + p[i + 1])
        if (p[i] == id && p[i + 1] < 16 && i + 2 + p[i + 1] <= k) {
            memcpy(out, p + i + 2, p[i + 1]);
            out[p[i + 1]] = 0;
        }
}
static void far_rx(const uint8_t *p, int k)
{
    int type, sub;

    if (!(p[0] & 0x80)) {               /* a mini frame: voice */
        far.voices++;
        CHECK_EQ(k, 4 + 160);
        return;
    }
    type = p[10], sub = p[11] & 0x7F;
    if (type == 6 && sub == 4)
        return;
    if (type == 6 && sub == 1) {        /* NEW */
        memset(&far, 0, sizeof far);
        far.news = 1;
        far.us = (uint16_t)((p[0] & 0x7F) << 8 | p[1]);
        ie(p, k, 1, far.called);
        ie(p, k, 2, far.calling);
        ie(p, k, 6, far.user);
    }
    far.i = (uint8_t)(p[8] + 1);
    far_full(6, 4, 0, 0);
    if (type == 6 && sub == 1) {
        static const uint8_t fmt[] = { 9, 4, 0, 0, 0, 4 };

        if (s.reg_no == 99) {
            far_full(6, 6, 0, 0);       /* REJECT */
            return;
        }
        far_full(6, 7, fmt, sizeof fmt);        /* ACCEPT, mu-law */
        far_full(4, 4, 0, 0);                   /* ANSWER */
    } else if (type == 6 && sub == 5) {
        far.hangups++;
    } else if (type == 6 && sub == 2) {
        far_full(6, 3, 0, 0);                   /* PONG */
    } else if (type == 7) {
        far.texts++;
        snprintf(far.text, sizeof far.text, "%.*s", k - 12, (const char *)p + 12);
    } else if (type == 2) {
        far.voices++;
        CHECK_EQ(k, 12 + 160);
        CHECK_EQ(sub, 4);
    }
}
static void run(int ms)
{
    for (int t = 0; t < ms; t += 20) {
        now += 20;
        while (far.qr != far.qw) {
            as_node_rx(&n, far.q[far.qr % 16], far.qn[far.qr % 16], now);
            far.qr++;
        }
        as_node_tick(&n, &up, now);
    }
}

static struct as_cfg cfg(void)
{
    struct as_cfg c;

    as_cfg_default(&c);
    c.on = 1;
    c.node = 63001;
    strcpy(c.pw, "made-up");
    return c;
}
/* the DNS answer to the question sent: an SRV record, port 4570, and the
 * name's address when @a */
static void dns_answer(int a, int none)
{
    uint8_t b[512];
    int k = s.last_n;
    static const uint8_t name[] = "\3hub\7example\3net";

    memcpy(b, s.last, (size_t)k);
    b[2] = 0x81, b[3] = none ? 0x83 : 0x80;
    b[7] = none ? 0 : 1;
    if (!none) {
        const uint8_t h[] = { 0xC0, 12, 0, 33, 0, 1, 0, 0, 0, 60, 0, (uint8_t)(6 + sizeof name), 0, 10, 0, 10,
                              4570 >> 8, 4570 & 255 };
        int at = k + (int)sizeof h;

        memcpy(b + k, h, sizeof h);
        memcpy(b + at, name, sizeof name);
        k = at + (int)sizeof name;
        if (a) {
            const uint8_t r[] = { (uint8_t)(0xC0 | at >> 8), (uint8_t)at, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 192, 0, 2, 7 };

            b[11] = 1;
            memcpy(b + k, r, sizeof r);
            k += (int)sizeof r;
        }
    }
    as_node_rx(&n, b, k, now);
}
static void fresh(void)
{
    struct as_cfg c = cfg();

    memset(&s, 0, sizeof s);
    memset(&far, 0, sizeof far);
    s.ready = 1;
    s.dns = 0x08080808;
    as_node_init(&n, &io);
    as_node_cfg(&n, &c);
}
static void link_up(void)
{
    fresh();
    CHECK_EQ(as_node_connect(&n, 2000, &up, now), 0);
    run(20);
    as_node_reg(&n, 1, AS_REG_OK, 179, now);
    run(20);
    dns_answer(1, 0);
    run(200);
    CHECK_EQ(n.phase, ASP_UP);
}

static void test_gate(void)
{
    struct as_cfg c;

    fresh();
    c = cfg();
    c.on = 0;
    as_node_cfg(&n, &c);
    CHECK_EQ(as_node_connect(&n, 2000, &up, now), -1);
    c = cfg();
    c.pw[0] = 0;
    as_node_cfg(&n, &c);
    CHECK_EQ(as_node_connect(&n, 2000, &up, now), -1);
    c = cfg();
    as_node_cfg(&n, &c);
    CHECK_EQ(as_node_connect(&n, 2000, &down, now), -1);
    CHECK_EQ(as_node_connect(&n, 0, &up, now), -1);
    CHECK_EQ(as_node_connect(&n, 63001, &up, now), -1);         /* ourselves */
    run(5000);
    CHECK_EQ(s.sent + s.regs + s.opens, 0);                     /* nothing at all went out */
}

static void test_call(void)
{
    int16_t pcm[160];
    int v;

    fresh();
    CHECK_EQ(as_node_connect(&n, 2000, &up, now), 0);
    CHECK_EQ(n.phase, ASP_REGISTER);
    run(20);
    CHECK_EQ(s.regs, 1);
    run(3000);
    CHECK_EQ(s.regs, 1);                                        /* one at a time */
    CHECK_EQ(s.opens, 0);                                       /* not called before it is registered */
    as_node_reg(&n, 1, AS_REG_OK, 179, now);
    CHECK_EQ(n.phase, ASP_LOOKUP);
    CHECK_EQ(s.ip, 0x08080808);
    CHECK_EQ(s.port, 53);
    run(20);
    CHECK_EQ(s.sent, 1);
    dns_answer(1, 0);
    CHECK_EQ(n.phase, ASP_CALL);
    CHECK_EQ(s.ip, 0xC0000207);
    CHECK_EQ(s.port, 4570);
    run(200);
    CHECK_EQ(n.phase, ASP_UP);
    CHECK_STR(far.called, "2000");
    CHECK_STR(far.calling, "63001");
    CHECK_STR(far.user, "radio");

    /* the greeting answered; a message kept */
    far_full(7, 0, "!NEWKEY1!", 10);
    run(100);
    CHECK_EQ(far.texts, 1);
    far_full(7, 0, "M 2000 0 net at eight", 22);
    run(40);
    CHECK_STR(n.message, "net at eight");

    /* heard */
    CHECK_EQ(as_node_heard(&n, now), 0);
    {
        uint8_t u[160];

        memset(u, 0x80, sizeof u);                              /* full scale */
        far_full(2, 4, u, sizeof u);
    }
    run(20);
    CHECK_EQ(s.played, 160);
    CHECK(s.pcm[0] > 30000 || s.pcm[0] < -30000);
    CHECK_EQ(as_node_heard(&n, now), 1);
    run(400);
    CHECK_EQ(as_node_heard(&n, now), 0);

    /* talking: refused with Transmit OFF or the radio on the air */
    memset(pcm, 1, sizeof pcm);
    CHECK_EQ(as_node_ptt(&n, 1, 0, 0, now), 0);
    CHECK_EQ(n.talk_why, AST_TX_OFF);
    CHECK_EQ(as_node_ptt(&n, 1, 1, 1, now), 0);
    CHECK_EQ(n.talk_why, AST_RF_BUSY);
    as_node_voice(&n, pcm, now);
    CHECK_EQ(far.voices, 0);                                    /* no PTT, no voice */
    CHECK_EQ(as_node_ptt(&n, 1, 1, 0, now), 1);
    for (int i = 0; i < 50; i++) {
        run(20);
        as_node_voice(&n, pcm, now);
        as_node_talk_tick(&n, 1, 0, now);
    }
    CHECK_EQ(far.voices, 50);
    CHECK_EQ(n.talking, 1);
    /* half duplex: what comes while we talk is not played */
    v = s.played;
    {
        uint8_t u[160] = { 0 };

        far_full(2, 4, u, sizeof u);
    }
    run(20);
    CHECK_EQ(s.played, v);
    as_node_ptt(&n, 0, 1, 0, now);
    as_node_voice(&n, pcm, now);
    CHECK_EQ(far.voices, 50);

    /* the limits: no microphone, 3 minutes, Transmit turned OFF */
    CHECK_EQ(as_node_ptt(&n, 1, 1, 0, now), 1);
    run(1000);
    as_node_talk_tick(&n, 1, 0, now);
    CHECK_EQ(n.talking, 0);
    CHECK_EQ(n.talk_why, AST_NO_MIC);
    CHECK_EQ(as_node_ptt(&n, 1, 1, 0, now), 1);
    for (int i = 0; i < 9100 && n.talking; i++) {
        run(20);
        as_node_voice(&n, pcm, now);
        as_node_talk_tick(&n, 1, 0, now);
    }
    CHECK_EQ(n.talk_why, AST_TIMEOUT);
    CHECK_EQ(as_node_ptt(&n, 1, 1, 0, now), 1);
    as_node_talk_tick(&n, 0, 0, now);
    CHECK_EQ(n.talk_why, AST_TX_OFF);

    /* registered again as it runs out, the link staying up */
    CHECK_EQ(s.regs, 2);
    as_node_reg(&n, 1, AS_REG_OK, 179, now);
    run(178000);
    CHECK_EQ(s.regs, 2);
    run(2000);
    CHECK_EQ(s.regs, 3);
    CHECK_EQ(n.phase, ASP_UP);

    /* ended by us: the message, the hangup, and nothing after */
    as_node_disconnect(&n, now);
    CHECK_STR(far.text, "!!DISCONNECT!!");
    CHECK_EQ(far.hangups, 1);
    CHECK_EQ(n.phase, ASP_IDLE);
    CHECK_EQ(s.open, 0);
    v = s.sent + s.regs;
    as_node_reg(&n, 1, AS_REG_OK, 179, now);
    run(400000);
    CHECK_EQ(s.sent + s.regs, v);
}

static void test_ends(void)
{
    struct as_cfg c;
    int v;

    /* a refused password: once, never again by itself */
    fresh();
    as_node_connect(&n, 2000, &up, now);
    run(20);
    as_node_reg(&n, 1, AS_REG_BAD_LOGIN, 179, now);
    CHECK_EQ(n.end, ASE_REG_REFUSED);
    run(700000);
    CHECK_EQ(s.regs, 1);
    c = cfg();
    strcpy(c.pw, "another");
    as_node_cfg(&n, &c);
    CHECK_EQ(as_node_connect(&n, 2000, &up, now), 0);           /* the operator changed it: asked again */
    run(20);
    CHECK_EQ(s.regs, 2);

    /* no answer from the registration server */
    fresh();
    as_node_connect(&n, 2000, &up, now);
    for (int i = 0; i < 100 && n.phase == ASP_REGISTER; i++) {
        run(1000);
        if (n.reg_busy)
            as_node_reg(&n, 0, AS_REG_OK, 0, now);
    }
    CHECK_EQ(n.end, ASE_REG_FAILED);
    CHECK(s.regs >= 2 && s.regs <= 3);
    CHECK_EQ(s.opens, 0);

    /* no such node; no answer from the DNS: three questions */
    fresh();
    as_node_connect(&n, 2000, &up, now);
    run(20);
    as_node_reg(&n, 1, AS_REG_OK, 179, now);
    run(20);
    dns_answer(0, 1);
    CHECK_EQ(n.end, ASE_NO_NODE);
    CHECK_EQ(as_node_connect(&n, 2001, &up, now), 0);
    v = s.sent;
    run(15000);
    CHECK_EQ(n.end, ASE_NO_NET);
    CHECK_EQ(s.sent - v, 3);

    /* the name only: the socket finds its address; not found */
    CHECK_EQ(as_node_connect(&n, 2000, &up, now), 0);
    run(20);
    dns_answer(0, 0);
    CHECK_EQ(s.ip, 0);
    CHECK_STR(s.host, "hub.example.net");
    s.ready = -1;
    run(20);
    CHECK_EQ(n.end, ASE_NO_NODE);

    /* it does not answer; it refuses */
    s.ready = 1;
    s.hush = 1;
    as_node_connect(&n, 2000, &up, now);
    run(20);
    dns_answer(1, 0);
    run(25000);
    CHECK_EQ(n.end, ASE_NO_ANSWER);
    s.hush = 0;
    s.reg_no = 99;
    n.reg_at = now + 1000000;
    as_node_connect(&n, 2000, &up, now);
    run(20);
    dns_answer(1, 0);
    run(200);
    CHECK_EQ(n.end, ASE_REFUSED);

    /* linked, then: ended by them (both ways), lost, Wi-Fi gone */
    link_up();
    far_full(7, 0, "!!DISCONNECT!!", 15);
    run(60);
    CHECK_EQ(n.end, ASE_BY_THEM);
    link_up();
    far_full(6, 5, 0, 0);
    run(60);
    CHECK_EQ(n.end, ASE_BY_THEM);
    link_up();
    s.hush = 1;
    run(40000);
    CHECK_EQ(n.end, ASE_LOST);
    link_up();
    CHECK_EQ(as_node_ptt(&n, 1, 1, 0, now), 1);
    as_node_tick(&n, &down, now);
    CHECK_EQ(n.end, ASE_NO_NET);
    CHECK_EQ(n.talking, 0);
    CHECK_EQ(as_node_ptt(&n, 1, 1, 0, now), 0);

    /* rubbish from the network: nothing breaks, the link stands */
    link_up();
    for (int i = 0; i < 20000; i++) {
        uint8_t b[400];
        int k = rand() % 400;

        for (int j = 0; j < k; j++)
            b[j] = (uint8_t)rand();
        if (k > 11 && (b[0] & 0x80))
            b[10] = 200;                                        /* no type there is: a lucky HANGUP would be obeyed */
        as_node_rx(&n, b, k, now);
    }
    CHECK_EQ(n.phase, ASP_UP);
    for (int i = -1; i <= ASP_N; i++)
        CHECK(as_phase_text(i)[0]);
    for (int i = 1; i < ASE_N; i++)
        CHECK(as_end_text(i)[0] && strcmp(as_end_text(i), "?"));
    for (int i = 1; i < AST_N; i++)
        CHECK(as_talk_text(i)[0] && strcmp(as_talk_text(i), "?"));
}

/* the same against a real Asterisk at @peer that echoes: a tone sent comes back */
static void test_real(const char *peer)
{
    char ip[32] = "";
    unsigned port = 0, t0;
    int16_t pcm[160];
    long e = 0;

    fresh();
    sscanf(peer, "%31[0-9.]:%u", ip, &port);
    real_fd = socket(AF_INET, SOCK_DGRAM, 0);
    real_to.sin_family = AF_INET;
    real_to.sin_port = htons((uint16_t)port);
    inet_pton(AF_INET, ip, &real_to.sin_addr);
    n.reg_ok = 1;
    n.reg_at = now + 10000000;
    CHECK_EQ(as_node_connect(&n, 2000, &up, now), 0);
    as_node_tick(&n, &up, now);
    dns_answer(1, 0);
    t0 = now;
    for (int i = 0; i < 400 && (n.phase != ASP_IDLE || i < 5); i++) {
        uint8_t b[1500];
        ssize_t k;

        usleep(20000);
        now += 20;
        while ((k = recv(real_fd, b, sizeof b, MSG_DONTWAIT)) > 0)
            as_node_rx(&n, b, (int)k, now);
        as_node_tick(&n, &up, now);
        if (n.phase == ASP_UP && now - t0 > 1000 && now - t0 < 3000) {
            as_node_ptt(&n, 1, 1, 0, now);
            for (int j = 0; j < 160; j++)
                pcm[j] = j % 8 < 4 ? 8000 : -8000;              /* 1 kHz */
            as_node_voice(&n, pcm, now);
        } else if (n.talking) {
            as_node_ptt(&n, 0, 1, 0, now);
        }
        if (now - t0 == 6000)
            as_node_disconnect(&n, now);
    }
    for (int i = 0; i < 8000; i++)
        e += abs(s.pcm[i]);
    printf("real: end \"%s\", sent %u voice frames, came back %u, level %ld, message \"%s\"\n", as_end_text(n.end),
           (unsigned)n.tx_frames, (unsigned)n.rx_frames, e / 8000, n.message);
    CHECK_EQ(n.end, ASE_BY_US);
    CHECK(n.tx_frames > 80);
    CHECK(n.rx_frames > n.tx_frames * 9 / 10);
    close(real_fd);
    real_fd = -1;
}

int main(void)
{
    now = 0xFFFFF000u;                                          /* the clock goes round under all of it */
    if (getenv("AS_PEER")) {
        test_real(getenv("AS_PEER"));
        return check_done("as_node (Asterisk)");
    }
    test_gate();
    test_call();
    test_ends();
    return check_done("as_node");
}
