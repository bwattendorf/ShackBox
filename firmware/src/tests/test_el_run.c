/* app/el_run.c: EchoLink on the radio, its task as it is, with el_node.c,
 * the real library and net_audio.c, over stand-ins for the radio and the
 * Wi-Fi's sockets (the far end: tests/el_far.h):
 *  - EchoLink is alone or it is not on: refused while the hotspot, Network
 *    Terminal or AllStar is linked;
 *  - from the touch on a station to END the PTT comes here, also when the
 *    contact is lost in between, and never to the transmitter;
 *  - the voice goes out and comes in whole; the microphone's probe is on
 *    only while talking. */
#include "rtos.h"
#include "lib.h"
#include "../app/net_audio.c"
#define now_ms el_now_ms
#include "../app/el_run.c"
#undef now_ms
#include "el_far.h"

struct gps_state gps;
struct radio_tx_state radio_tx;
#define ms host_rtos_ticks
static uint32_t ip = 1;
static int nt_on, hs_on, tx_enable = 1, src_on;
void (*volatile radio_net_poll)(void);
void (*volatile radio_net_ptt)(int edge);

int same_text(const char *a, const char *b) { return !strcmp(a, b); }
uint32_t timeset_unix(const struct gps_state *g, uint32_t now) { (void)g; return 1797600000u + now / 1000; }
uint32_t wifi_address(int *o) { (void)o; return ip; }
int nt_is_on(void) { return nt_on; }
void hotspot_status(struct hs_status *h) { memset(h, 0, sizeof *h); h->link_on = hs_on; }
int tx_guard_enabled(void) { return tx_enable ? TXG_ENABLE_ON : 0; }
void radio_src_stream(int on) { src_on = on; }
void settings_get(struct settings *s) { memset(s, 0, sizeof *s); strcpy(s->ft8_call, "Q9ABC"); s->utc_offset_q = -20; }
static char logged[60000];
static int logged_n;
static void keep(const char *fmt, va_list a)
{
    logged_n += vformat(logged + logged_n, sizeof logged - (unsigned)logged_n, fmt, a);
}
void log_write(enum log_level level, const char *tag, const char *fmt, ...)
{
    va_list a;

    (void)level, (void)tag;
    va_start(a, fmt);
    keep(fmt, a);
    va_end(a);
}
void say(const char *fmt, ...)
{
    va_list a;

    va_start(a, fmt);
    keep(fmt, a);
    va_end(a);
}

/* ---- the sockets */
int tcp_stream_open(const char *h, uint16_t p, int sec, uint32_t utc) { (void)sec, (void)utc; return far_open(h, p); }
enum tcp_stream_state tcp_stream_state(int *e)
{
    int s = far_state();

    (void)e;
    return s < 0 ? TCPS_REFUSED : s == 0 ? TCPS_OPENING : s == 1 ? TCPS_OPEN : TCPS_CLOSED;
}
int tcp_stream_write(const uint8_t *p, int n) { return far_write(p, n); }
int tcp_stream_read(uint8_t *p, int cap) { return far_read(p, cap); }
void tcp_stream_close(void) { far_close(); }
static udp_peer_rx_fn rx[2];
static int uo[2];
int udp_peer_open_n(int k, const char *h, uint32_t i, uint16_t port, uint16_t local, udp_peer_rx_fn f)
{
    CHECK(k == 4 || k == 5);            /* never the hotspot's or AllStar's */
    CHECK(!h[0] && i == 0x0A000002);
    CHECK(port == (k == 4 ? 5198 : 5199) && local == port);
    uo[k - 4] = 1;
    rx[k - 4] = f;
    return 1;
}
void udp_peer_close_n(int k) { uo[k - 4] = 0; }
int udp_peer_send_n(int k, const void *p, int n) { CHECK(uo[k - 4]); far_station(k == 5, p, n); return 1; }
void udp_peer_info_n(int k, struct udp_peer_info *i) { memset(i, 0, sizeof *i); i->state = uo[k - 4] ? UDPP_OPEN : 0; }

static void run(int t)
{
    while (t-- > 0) {
        ms += 10;
        if (radio_net_poll)
            radio_net_poll();           /* the radio task's turn */
        for (int i = 0; i < far.waiting; i++)
            if (uo[far.from_control[i]])
                rx[far.from_control[i]](far.from[i], far.from_n[i]);
        far.waiting = 0;
        host_tasks_run(1);
    }
}

int main(void)
{
    static struct el_cfg k;
    static struct el_status s;
    struct sbx_el_entry e[4];
    int16_t f[NA_FRAME];
    char *connect[] = { "connect", "Q1DEMO-R" }, *find[] = { "find", "demo" }, *end[] = { "end" };
    int got = 0;

    ms = 1000;
    strcpy(far.pw, "seCret77");
    /* as delivered: refused, nothing opened, the PTT untouched */
    CHECK_EQ(el_run_connect("Q1DEMO-R"), EL_RUN_GATE);
    el_cfg_default(&k);
    el_run_cfg(&k);
    CHECK_EQ(el_run_connect("Q1DEMO-R"), EL_RUN_GATE);
    k.on = 1;
    strcpy(k.pw, "seCret77");
    el_run_cfg(&k);
    ip = 0;
    CHECK_EQ(el_run_search("demo"), EL_RUN_GATE);
    ip = 1;
    CHECK_EQ(el_run_connect("Q9ABC"), EL_RUN_CALL);     /* itself */
    CHECK_EQ(el_run_search(""), EL_RUN_CALL);

    /* never two voice networks at once */
    hs_on = 1;
    CHECK_EQ(el_run_connect("Q1DEMO-R"), EL_RUN_OTHER);
    hs_on = 0, nt_on = 1;
    CHECK_EQ(el_run_connect("Q1DEMO-R"), EL_RUN_OTHER);
    nt_on = 0;
    CHECK(na_take(NA_ALLSTAR, 0));
    CHECK_EQ(el_run_connect("Q1DEMO-R"), EL_RUN_OTHER);
    na_give(NA_ALLSTAR);
    CHECK(!radio_net_ptt && !el_run_on() && !far.opens && !host_tasks_made);

    /* a search leaves the PTT the transmitter's */
    CHECK_EQ(cmd_echolink(2, find), CMD_OK);
    run(200);
    el_run_status(&s);
    CHECK(s.end == ELE_LISTED && s.stations == 4 && el_run_found(e, 4) == 2 && !radio_net_ptt);
    CHECK_STR(e[0].call, "Q1DEMO-R");

    /* a touch on a station: the PTT is ours at once, before it answers */
    CHECK_EQ(el_run_connect("q1demo-r"), EL_RUN_OK);
    CHECK(el_run_on() && radio_net_ptt && na_owner() == NA_ECHOLINK && !na_take(NA_ALLSTAR, 0));
    radio_net_ptt(1);
    run(1);
    CHECK(!src_on);
    radio_net_ptt(0);
    run(100);
    el_run_status(&s);
    CHECK_EQ(s.phase, ELP_UP);
    CHECK_STR(s.who, "Q1DEMO-R");

    /* talking */
    radio_net_ptt(1);
    run(2);
    CHECK_EQ(src_on, 1);
    for (int i = 0; i < 50; i++) {
        for (int j = 0; j < 960; j++)
            na_mic_sample(1000);
        run(2);
    }
    CHECK(far.sounds >= 11 && far.sounds <= 12);
    el_run_status(&s);
    CHECK_EQ(s.talking, 1);
    CHECK(s.talk_s == 1 || s.talk_s == 2);
    radio_net_ptt(0);
    run(2);
    CHECK(!src_on && (far.sounds == 12 || far.sounds == 13));
    tx_enable = 0;                              /* Transmit OFF: no talk */
    radio_net_ptt(1);
    run(3);
    CHECK(!src_on);
    radio_net_ptt(0);
    tx_enable = 1;
    run(2);

    /* heard, in the speaker's time */
    for (int i = 0; i < 10; i++) {
        far_sound();
        run(8);
        while (na_voc_pull(f, 0))
            got++;
    }
    run(30);                                    /* the last ones: played though no more come */
    while (na_voc_pull(f, 0))
        got++;
    CHECK_EQ(got, 40);                          /* 0.8 s, all of it */

    /* it goes: the PTT stays here until END */
    far_bye();
    run(100);
    el_run_status(&s);
    CHECK(s.phase == ELP_IDLE && s.end == ELE_BY_THEM && !uo[0] && !uo[1]);
    CHECK(el_run_on() && radio_net_ptt);
    radio_net_ptt(1);
    run(3);
    CHECK(!src_on);
    CHECK_EQ(cmd_echolink(1, end), CMD_OK);
    CHECK(!el_run_on() && !radio_net_ptt && !na_owner());
    run(2);

    /* END in the middle of a talk */
    CHECK_EQ(cmd_echolink(2, connect), CMD_OK);
    run(1200);
    radio_net_ptt(1);
    run(2);
    CHECK_EQ(src_on, 1);
    el_run_end();
    run(100);
    CHECK(!src_on && !uo[0] && !uo[1] && far.byes >= 2);
    el_run_status(&s);
    CHECK(!s.on && !s.talking);

    /* a flood on the socket: bounded, counted */
    CHECK_EQ(el_run_connect("Q1DEMO-R"), EL_RUN_OK);
    run(1200);
    for (int i = 0; i < 100; i++)
        rx[0](far.in, 200);
    CHECK(R->rx_wr - R->rx_rd <= RX_N && lost > 0);
    run(5);
    el_run_end();
    run(100);
    CHECK_EQ(host_tasks_made, 1);
    CHECK(cmd_echolink(2, end) == CMD_USAGE);

    /* the password was sent, and said nowhere else */
    CHECK(far_find(far.last, "seCret77") && logged[0] && !far_find(logged, "seCret77"));
    return check_done("test_el_run");
}
