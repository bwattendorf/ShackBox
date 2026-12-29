/* app/as_run.c: AllStar on the radio, its task as it is, over a stand-in
 * for the protocol (as_node.c has its own test, against a far node and a
 * real Asterisk) and for the Wi-Fi's socket:
 *  - nothing opens and the PTT stays the transmitter's while the gate is
 *    shut, or while Network Terminal has the PTT;
 *  - from CONNECT to END the PTT comes here, also when the link is lost in
 *    between; it is the transmitter's again only after END;
 *  - the microphone's probe is on while talking and off after;
 *  - what is heard waits for its first 100 ms, is played in order, and
 *    never while the radio transmits or the operator talks;
 *  - a long datagram arrives whole; the registration goes over a checked
 *    link and its password is wiped after. */
#include "rtos.h"
#include "lib.h"
#include "../app/net_audio.c"
#define now_ms as_now_ms
#define lost as_lost
#include "../app/as_run.c"
#undef now_ms
#undef lost

struct gps_state gps;
struct radio_tx_state radio_tx;
int same_text(const char *a, const char *b) { (void)a, (void)b; return 0; }
uint32_t parse_number(const char *t, int base, int *ok) { (void)t, (void)base; *ok = 0; return 0; }
#define ms host_rtos_ticks              /* the clock */
static uint32_t ip = 1;
static int nt_on, tx_enable = 1, src_on, src_calls;
void (*volatile radio_net_poll)(void);
void (*volatile radio_net_ptt)(int edge);

uint32_t timeset_unix(const struct gps_state *g, uint32_t now) { (void)g; return 1797600000u + now / 1000; }
uint32_t wifi_address(int *o) { (void)o; return ip; }
void wifi_status(struct wifi_status *w) { memset(w, 0, sizeof *w); w->dns = 0x01020304; }
int nt_is_on(void) { return nt_on; }
int tx_guard_enabled(void) { return tx_enable ? TXG_ENABLE_ON : 0; }
void radio_src_stream(int on) { src_on = on; src_calls++; }
void log_write(enum log_level level, const char *tag, const char *fmt, ...) { (void)level, (void)tag, (void)fmt; }
void say(const char *fmt, ...) { (void)fmt; }

/* ---- the socket */
static struct { int open, opens, sent, ready; uint16_t port, local; void (*rx)(const uint8_t *, int); } u;
int udp_peer_open_n(int k, const char *h, uint32_t i, uint16_t port, uint16_t local, udp_peer_rx_fn rx)
{
    (void)h, (void)i;
    CHECK_EQ(k, 3);                     /* never one of the hotspot's */
    u.open = 1, u.opens++, u.port = port, u.local = local, u.rx = rx;
    return 1;
}
void udp_peer_close_n(int k) { CHECK_EQ(k, 3); u.open = 0; }
int udp_peer_send_n(int k, const void *p, int n) { (void)p, (void)n; CHECK_EQ(k, 3); u.sent++; return 1; }
void udp_peer_info_n(int k, struct udp_peer_info *i) { (void)k; memset(i, 0, sizeof *i); i->state = u.open ? UDPP_OPEN : 0; }

/* ---- the registration's request */
static int has(const char *h, const char *w)
{
    for (; *h; h++)
        if (!strncmp(h, w, strlen(w)))
            return 1;
    return 0;
}
static int ng_steps, ng_wiped;
int net_get_send(struct net_get *g, const char *host, uint8_t *buf, int cap, int n, uint32_t utc, uint32_t t)
{
    (void)cap, (void)t;
    CHECK(!strcmp(host, AS_REG_HOST));
    CHECK(has((char *)buf, "POST /v1/register HTTP/1.0"));
    CHECK(n > 0 && utc > 1700000000u);
    g->buf = buf;
    return g->r = NG_BUSY;
}
int net_get_step(struct net_get *g, uint32_t t) { (void)t; return ++ng_steps < 3 ? NG_BUSY : (g->r = NG_LOST); }
const uint8_t *net_get_body(const struct net_get *g, uint32_t *n) { *n = 0; return g->buf; }
void net_get_wipe(void *p, uint32_t n) { memset(p, 0, n); ng_wiped++; }

/* ---- the protocol: what as_run.c calls of as_node.h */
static struct { int cfg, conn, disc, rx, rx_n, reg, voice; int16_t first; uint8_t last_rx; } c;
static int link_up;
void as_node_init(struct as_node *n, const struct as_node_io *io) { memset(n, 0, sizeof *n); n->io = *io; }
void as_node_cfg(struct as_node *n, const struct as_cfg *k) { n->cfg = *k; c.cfg++; }
int as_node_connect(struct as_node *n, uint32_t node, const struct as_live *l, uint32_t t)
{
    (void)t;
    if (!as_may_connect(&n->cfg, l))
        return -1;
    c.conn++;
    n->to = node;
    n->phase = ASP_REGISTER;
    n->io.reg(n->io.arg);
    n->io.open(n->io.arg, "", 0x7F000001, 4569);
    return 0;
}
void as_node_disconnect(struct as_node *n, uint32_t t) { (void)t; c.disc++; n->phase = ASP_IDLE; n->talking = 0; n->io.close(n->io.arg); }
void as_node_tick(struct as_node *n, const struct as_live *l, uint32_t t)
{
    (void)l, (void)t;
    if (n->phase == ASP_REGISTER && link_up)
        n->phase = ASP_UP;
    if (n->phase == ASP_UP && !link_up)
        n->phase = ASP_IDLE, n->end = ASE_LOST, n->talking = 0;
}
void as_node_rx(struct as_node *n, const uint8_t *p, int k, uint32_t t) { (void)n, (void)t; c.rx++; c.rx_n = k; c.last_rx = p[k - 1]; }
void as_node_reg(struct as_node *n, int http, enum as_reg r, uint32_t f, uint32_t t) { (void)n, (void)r, (void)f, (void)t; c.reg++; CHECK_EQ(http, 0); }
int as_node_ptt(struct as_node *n, int down, int on, int txing, uint32_t t)
{
    (void)t;
    return n->talking = down && on && !txing && n->phase == ASP_UP;
}
void as_node_talk_tick(struct as_node *n, int on, int txing, uint32_t t) { (void)t; if (!on || txing) n->talking = 0; }
void as_node_voice(struct as_node *n, const int16_t *p, uint32_t t) { (void)n, (void)t; if (!c.voice++) c.first = p[0]; }
int as_node_heard(const struct as_node *n, uint32_t t) { (void)n, (void)t; return 0; }
const char *as_phase_text(int p) { (void)p; return ""; }
const char *as_end_text(int e) { (void)e; return ""; }
const char *as_talk_text(int w) { (void)w; return ""; }

static void run(int t)
{
    while (t-- > 0) {
        ms += 10;
        if (radio_net_poll)
            radio_net_poll();           /* the radio task's turn */
        host_tasks_run(1);
    }
}

static void mic(int samples, int16_t v)
{
    for (int i = 0; i < samples; i++)
        na_mic_sample(v);
}

int main(void)
{
    struct as_cfg k;
    struct as_status s;
    int16_t pcm[AS_FRAME_SAMPLES], ramp[AS_FRAME_SAMPLES];
    static uint8_t big[UDP_PEER_BIG_IN];

    ms = 1000;
    /* nothing set: refused, nothing opened, the PTT untouched */
    CHECK_EQ(as_run_connect(2000), AS_RUN_GATE);
    as_cfg_default(&k);
    k.node = 1999;
    strcpy(k.pw, "made-up");
    as_run_cfg(&k);
    CHECK_EQ(as_run_connect(2000), AS_RUN_GATE);        /* OFF, as delivered */
    k.on = 1;
    as_run_cfg(&k);
    ip = 0;
    CHECK_EQ(as_run_connect(2000), AS_RUN_GATE);        /* no Wi-Fi */
    ip = 1;
    CHECK_EQ(as_run_connect(1999), AS_RUN_NODE);        /* itself */
    CHECK_EQ(as_run_connect(0), AS_RUN_NODE);
    nt_on = 1;
    CHECK_EQ(as_run_connect(2000), AS_RUN_TERMINAL);
    nt_on = 0;
    CHECK(na_take(NA_ECHOLINK, 0));                     /* EchoLink is on: never both */
    CHECK_EQ(as_run_connect(2000), AS_RUN_OTHER);
    na_give(NA_ECHOLINK);
    CHECK(!radio_net_ptt && !as_run_on() && !u.opens && !host_tasks_made);

    /* CONNECT: the PTT is ours at once, before the link is up */
    CHECK_EQ(as_run_connect(2000), AS_RUN_OK);
    CHECK(as_run_on() && radio_net_ptt != 0);
    run(2);
    CHECK_EQ(c.conn, 1);
    CHECK_EQ(u.port, 4569);
    CHECK(u.local == k.port);
    radio_net_ptt(1);                                   /* not up yet: no talk, and no transmission */
    run(3);
    CHECK_EQ(src_on, 0);
    radio_net_ptt(0);
    run(3);
    CHECK_EQ(c.reg, 1);                                 /* the registration ended: told, wiped */
    CHECK(R->buf[0] == 0 && ng_wiped);
    link_up = 1;
    run(2);
    as_run_status(&s);
    CHECK_EQ(s.phase, ASP_UP);
    CHECK_EQ(s.to, 2000);

    /* talking: the probe on, its sound at 8 kHz, off at the release */
    mic(4800, 1000);
    run(2);
    CHECK_EQ(c.voice, 0);                               /* not pressed: nothing taken */
    radio_net_ptt(1);
    run(2);
    CHECK_EQ(src_on, 1);
    mic(960 * 5, 1000);                                 /* 100 ms at 48 kHz */
    run(1);
    CHECK(c.voice >= 4 && c.voice <= 5);
    radio_net_ptt(0);
    run(2);
    CHECK_EQ(src_on, 0);
    c.voice = 0;
    mic(4800, 1000);
    run(2);
    CHECK_EQ(c.voice, 0);
    tx_enable = 0;                                      /* Transmit OFF: no talk */
    radio_net_ptt(1);
    run(3);
    CHECK_EQ(src_on, 0);
    radio_net_ptt(0);
    tx_enable = 1;
    run(2);

    /* heard: nothing until 100 ms are there, then in order */
    for (int f = 0; f < 4; f++) {
        for (int i = 0; i < AS_FRAME_SAMPLES; i++)
            ramp[i] = (int16_t)(f * AS_FRAME_SAMPLES + i);
        R->n.io.play(0, ramp, AS_FRAME_SAMPLES);
    }
    CHECK_EQ(na_voc_pull(pcm, 0), 0);
    for (int i = 0; i < AS_FRAME_SAMPLES; i++)
        ramp[i] = (int16_t)(4 * AS_FRAME_SAMPLES + i);
    R->n.io.play(0, ramp, AS_FRAME_SAMPLES);
    for (int f = 0; f < 5; f++) {
        if (f)
            CHECK_EQ(na_voc_pull(pcm, 100), 0);         /* the speaker's ring is full enough */
        CHECK_EQ(na_voc_pull(pcm, 0), 1);
        CHECK_EQ(pcm[0], f * AS_FRAME_SAMPLES);
        CHECK_EQ(pcm[AS_FRAME_SAMPLES - 1], f * AS_FRAME_SAMPLES + AS_FRAME_SAMPLES - 1);
    }
    CHECK_EQ(na_voc_pull(pcm, 0), 0);
    R->n.io.play(0, ramp, AS_FRAME_SAMPLES);           /* a last one alone: played after a while */
    CHECK_EQ(na_voc_pull(pcm, 0), 0);
    ms += 300;
    CHECK_EQ(na_voc_pull(pcm, 0), 1);
    for (int f = 0; f < 100; f++)                       /* nobody pulls: bounded, counted */
        R->n.io.play(0, ramp, AS_FRAME_SAMPLES);
    CHECK(A->pcm_wr - A->pcm_rd <= PCM_N && lost > 0);
    radio_tx.on = 1;                                    /* the radio transmits: dropped */
    CHECK_EQ(na_voc_pull(pcm, 0), 0);
    radio_tx.on = 0;
    CHECK_EQ(A->pcm_wr - A->pcm_rd, 0);

    /* datagrams: a hub's long list whole; the ring wraps */
    for (int i = 0; i < 40; i++) {
        big[sizeof big - 1] = (uint8_t)(i + 1);
        u.rx(big, sizeof big);
        run(1);
        CHECK_EQ(c.rx, i + 1);
        CHECK_EQ(c.rx_n, (int)sizeof big);
        CHECK_EQ(c.last_rx, i + 1);
    }

    /* the link lost while talking: the talk ends; the PTT stays ours */
    radio_net_ptt(1);
    run(2);
    CHECK_EQ(src_on, 1);
    link_up = 0;
    run(2);
    CHECK_EQ(src_on, 0);
    CHECK(as_run_on() && radio_net_ptt != 0);
    radio_net_ptt(0);
    radio_net_ptt(1);
    run(2);
    CHECK_EQ(src_on, 0);
    radio_net_ptt(0);

    /* END gives it back; once more is nothing */
    as_run_end();
    CHECK(!as_run_on() && !radio_net_ptt);
    run(2);
    CHECK_EQ(c.disc, 1);
    CHECK(!u.open && !src_on);
    as_run_end();
    run(2);
    CHECK_EQ(c.disc, 1);

    /* again: the same task and memory */
    link_up = 1;
    CHECK_EQ(as_run_connect(2001), AS_RUN_OK);
    run(3);
    CHECK_EQ(host_tasks_made, 1);
    CHECK_EQ(c.conn, 2);
    as_run_end();
    run(2);
    return check_done("test_as_run");
}
