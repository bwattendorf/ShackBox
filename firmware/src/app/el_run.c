/* EchoLink on the radio: see el_run.h. Nothing here keys the transmitter. */
#define LOG_TAG "echolink"
#include "FreeRTOS.h"
#include "task.h"
#include "el_run.h"
#include "as_run.h"
#include "gps.h"
#include "heap_room.h"
#include "hotspot.h"
#include "lib.h"
#include "log.h"
#include "net_audio.h"
#include "nt.h"
#include "radio.h"
#include "remote.h"
#include "settings.h"
#include "tcp_stream.h"
#include "timeset.h"
#include "tx_guard.h"
#include "udp_peer.h"
#include "wifi.h"

#define STACK   2560                    /* words */
#define SOUND   4                       /* udp_peer.h's: EchoLink's own two */
#define CONTROL 5
#define RX_N    4096                    /* datagrams waiting, bytes with their lengths */
#define GATHER  1920                    /* 240 ms gathered before it plays: 80 ms packets, and jitter */

struct run {
    struct el_node n;                   /* the task's */
    uint8_t rx[RX_N];                   /* Wi-Fi task -> the task: which, 2 bytes of length, the bytes */
    volatile uint32_t rx_wr, rx_rd;
    struct sbx_el_entry found[EL_FOUND];        /* shown (critical section) */
    uint32_t n_found;
};
static struct run *volatile R;
static TaskHandle_t task;

/* asked by the GUI task (critical section) */
static struct el_cfg cfg;
static char station[EL_CALL];
static uint8_t have_cfg;
static char want[EL_CALL];
static uint8_t want_what;               /* 1 look for, 2 call, 0 END */
static volatile uint32_t cfg_gen, want_gen;
static volatile uint8_t session;        /* connected, not ENDed: the PTT is ours */
static struct el_status shown;
static volatile uint32_t lost;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* ------------------------------------------------------------ the Wi-Fi task */

static void datagram(int control, const uint8_t *p, int n)
{
    struct run *r = R;
    uint32_t w;

    if (!r || n <= 0)
        return;
    w = r->rx_wr;
    if (RX_N - (w - r->rx_rd) < (uint32_t)n + 3) {
        lost++;
        return;
    }
    r->rx[w++ % RX_N] = (uint8_t)control;
    r->rx[w++ % RX_N] = (uint8_t)(n >> 8);
    r->rx[w++ % RX_N] = (uint8_t)n;
    for (int i = 0; i < n; i++)
        r->rx[w++ % RX_N] = p[i];
    __asm__ volatile("" ::: "memory");
    r->rx_wr = w;
}

static void el_sound_in(const uint8_t *p, int n)
{
    datagram(0, p, n);
}

static void el_control_in(const uint8_t *p, int n)
{
    datagram(1, p, n);
}

/* ------------------------------------------------------------ the task */

static int io_tcp_open(void *a, const char *host, uint16_t port)
{
    (void)a;
    return tcp_stream_open(host, port, TCP_STREAM_PLAIN, 0);
}

static int io_tcp_state(void *a)
{
    (void)a;
    switch (tcp_stream_state(0)) {
    case TCPS_OPENING: return 0;
    case TCPS_OPEN:    return 1;
    case TCPS_CLOSED:  return 2;
    default:           return -1;
    }
}

static int io_tcp_write(void *a, const uint8_t *p, int n)
{
    (void)a;
    return tcp_stream_write(p, n);
}

static int io_tcp_read(void *a, uint8_t *p, int cap)
{
    (void)a;
    return tcp_stream_read(p, cap);
}

static void io_tcp_close(void *a)
{
    (void)a;
    tcp_stream_close();
}

static int io_udp_open(void *a, uint32_t ip)
{
    (void)a;
    R->rx_rd = R->rx_wr;                /* the last station's */
    if (udp_peer_open_n(SOUND, "", ip, SBX_EL_PORT_SOUND, SBX_EL_PORT_SOUND, el_sound_in) &&
        udp_peer_open_n(CONTROL, "", ip, SBX_EL_PORT_CONTROL, SBX_EL_PORT_CONTROL, el_control_in))
        return 0;
    udp_peer_close_n(SOUND);
    return -1;
}

static void io_udp_close(void *a)
{
    (void)a;
    udp_peer_close_n(SOUND);
    udp_peer_close_n(CONTROL);
}

static int io_udp_ready(void *a)
{
    struct udp_peer_info s, c;

    (void)a;
    udp_peer_info_n(SOUND, &s);
    udp_peer_info_n(CONTROL, &c);
    return s.state == UDPP_OPEN && c.state == UDPP_OPEN;
}

static void io_udp_send(void *a, int control, const uint8_t *p, int n)
{
    (void)a;
    if (!udp_peer_send_n(control ? CONTROL : SOUND, p, n))
        lost++;
}

static void io_play(void *a, const int16_t *p, int n)
{
    (void)a;
    na_play(NA_ECHOLINK, p, n);
}

static int io_minutes(void *a)
{
    uint32_t utc = timeset_unix(&gps, now_ms());
    struct settings s;

    (void)a;
    settings_get(&s);
    return (int)((utc + 86400u + (uint32_t)(s.utc_offset_q * 900)) / 60u % 1440u);
}

static void publish(struct run *r)
{
    static struct el_status s;          /* off its stack */
    uint32_t now = now_ms();

    memset(&s, 0, sizeof s);
    s.phase = r->n.phase;
    s.end = r->n.end;
    s.signed_in = r->n.signed_in;
    s.talk_why = r->n.talk_why;
    s.finds = r->n.finds;
    s.stations = r->n.stations;
    s.lost = lost + na_lost();
    memcpy(s.what, r->n.what, sizeof s.what);
    if (r->n.phase == ELP_UP) {
        s.up_s = (now - r->n.up_at) / 1000;
        s.talking = r->n.s.talking;
        s.talk_s = s.talking ? (now - r->n.talk_at) / 1000 : 0;
        s.hearing = r->n.s.hearing;
        s.other_codec = r->n.s.other_codec;
        s.heard = r->n.s.heard;
        s.sent = r->n.s.sent;
        s.texts = r->n.s.texts;
        memcpy(s.who, r->n.s.who, sizeof s.who);
        memcpy(s.name, r->n.s.name, sizeof s.name);
        memcpy(s.text, r->n.s.text, sizeof s.text);
    }
    taskENTER_CRITICAL();
    if (shown.finds != s.finds || shown.phase != s.phase) {
        r->n_found = r->n.finds && r->n.phase != ELP_LIST ? r->n.n_found : 0;
        memcpy(r->found, r->n.found, sizeof r->found);
    }
    shown = s;
    taskEXIT_CRITICAL();
}

/* what the GUI task asked for since */
static void asked(struct run *r, int wifi)
{
    static struct el_cfg c;
    static uint32_t cg, wg;
    char what[EL_CALL], st[EL_CALL];
    uint8_t w;
    uint32_t g;

    if (cg != cfg_gen) {
        taskENTER_CRITICAL();
        c = cfg;
        memcpy(st, station, sizeof st);
        cg = cfg_gen;
        taskEXIT_CRITICAL();
        el_node_cfg(&r->n, &c, st);
        memset(&c, 0, sizeof c);        /* the password */
    }
    taskENTER_CRITICAL();
    memcpy(what, want, sizeof what);
    w = want_what;
    g = want_gen;
    taskEXIT_CRITICAL();
    if (wg == g)
        return;
    wg = g;
    if (!w)
        el_node_disconnect(&r->n, now_ms());
    else if (w == 1 ? el_node_search(&r->n, what, wifi, now_ms()) : el_node_connect(&r->n, what, wifi, now_ms()))
        LOGW("not done: %s", el_block_text(el_gate(&r->n.cfg, r->n.my, wifi)));
}

static void el_task(void *arg)
{
    static uint8_t dg[UDP_PEER_BIG_IN];
    static int16_t pcm[NA_FRAME];
    uint8_t was = 0, phase = 0, end = 0;
    struct run *r = R;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the library is built hard-float (VFP, NEON) */
    for (;;) {
        int wifi = wifi_address(0) != 0;
        int tx_on = tx_guard_enabled() == TXG_ENABLE_ON;
        int mine = na_owner() == NA_ECHOLINK;

        vTaskDelay(pdMS_TO_TICKS(10));
        asked(r, wifi);
        while (r->rx_rd != r->rx_wr) {
            uint32_t at = r->rx_rd;
            int control = r->rx[at % RX_N];
            int n = r->rx[(at + 1) % RX_N] << 8 | r->rx[(at + 2) % RX_N];

            __asm__ volatile("" ::: "memory");
            for (int i = 0; i < n && i < (int)sizeof dg; i++)
                dg[i] = r->rx[(at + 3 + (uint32_t)i) % RX_N];
            r->rx_rd = at + 3 + (uint32_t)n;
            el_node_rx(&r->n, control, dg, n < (int)sizeof dg ? n : (int)sizeof dg, now_ms());
        }
        el_node_tick(&r->n, wifi, now_ms());
        /* the talk: the PTT's edge, its limits, the voice */
        if (!mine && was) {
            was = 0;                    /* ENDed with the PTT down */
            el_node_ptt(&r->n, 0, tx_on, 0, now_ms());
        }
        if (mine && na_ptt() != was) {
            was = !was;
            na_mic_flush();
            na_talk(el_node_ptt(&r->n, was, tx_on, radio_tx.on != 0, now_ms()));
            if (was && !r->n.s.talking)
                LOGW("PTT: %s", el_talk_text(r->n.talk_why));
        }
        el_node_talk_tick(&r->n, tx_on, radio_tx.on != 0, now_ms());
        if (mine && !r->n.s.talking)
            na_talk(0);
        while (mine && na_mic(pcm))
            el_node_voice(&r->n, pcm, now_ms());
        if (phase != r->n.phase || end != r->n.end) {
            phase = r->n.phase;
            end = r->n.end;
            LOGI("%s %s%s%s", r->n.what, el_phase_text(phase), end ? ": " : "", el_end_text(end));
        }
        publish(r);
    }
}

/* ------------------------------------------------------------ the page, the console */

void el_run_cfg(const struct el_cfg *c)
{
    struct settings s;

    settings_get(&s);
    taskENTER_CRITICAL();
    cfg = *c;
    format(station, sizeof station, "%s", s.ft8_call);
    have_cfg = 1;
    cfg_gen++;
    taskEXIT_CRITICAL();
}

int el_run_have_cfg(void)
{
    return have_cfg;
}

void el_run_cfg_get(struct el_cfg *c)
{
    taskENTER_CRITICAL();
    *c = cfg;
    taskEXIT_CRITICAL();
}

static const struct el_node_io el_io = {
    0, io_tcp_open, io_tcp_state, io_tcp_write, io_tcp_read, io_tcp_close, io_udp_open, io_udp_close, io_udp_ready,
    io_udp_send, io_play, io_minutes,
};

static int start(void)
{
    struct run *r = R;

    if (!r) {
        if (!heap_room(sizeof *r) || !(r = pvPortMalloc(sizeof *r)))
            return -1;
        memset(r, 0, sizeof *r);
        el_node_init(&r->n, &el_io);
        R = r;
    }
    if (!task && (!heap_room(STACK * 4 + 512) ||
                  xTaskCreate(el_task, "echolink", STACK, 0, tskIDLE_PRIORITY + 1, &task) != pdPASS)) {
        task = 0;
        return -1;
    }
    return 0;
}

static enum el_block gate(void)         /* the GUI task: it alone writes cfg */
{
    return el_gate(&cfg, station, wifi_address(0) != 0);
}

static void ask(int w, const char *what)
{
    taskENTER_CRITICAL();
    format(want, sizeof want, "%s", what);
    want_what = (uint8_t)w;
    want_gen++;
    taskEXIT_CRITICAL();
}

int el_run_search(const char *what)
{
    if (gate() != EL_READY)
        return EL_RUN_GATE;
    if (!what[0])
        return EL_RUN_CALL;
    if (start())
        return EL_RUN_ROOM;
    ask(1, what);
    return EL_RUN_OK;
}

int el_run_connect(const char *to)
{
    char call[EL_CALL];
    struct hs_status hs;

    if (gate() != EL_READY)
        return EL_RUN_GATE;
    if (!el_call(to, call) || !strcmp(call, el_my_call(&cfg, station)))
        return EL_RUN_CALL;
    /* never two voice networks at once (EchoLink's access policy, item 4) */
    hotspot_status(&hs);
    if (hs.link_on || nt_is_on() || na_other_has(NA_ECHOLINK))
        return EL_RUN_OTHER;
    if (start() || !na_take(NA_ECHOLINK, GATHER))
        return EL_RUN_ROOM;
    session = 1;
    ask(2, call);
    LOGI("the PTT talks to EchoLink, never on the air");
    return EL_RUN_OK;
}

void el_run_end(void)
{
    if (!session)
        return;
    na_give(NA_ECHOLINK);               /* the PTT back to the transmitter */
    session = 0;
    ask(0, "");
}

int el_run_on(void)
{
    return session;
}

void el_run_status(struct el_status *s)
{
    taskENTER_CRITICAL();
    *s = shown;
    taskEXIT_CRITICAL();
    s->on = session;
    s->block = (uint8_t)gate();
}

int el_run_found(struct sbx_el_entry *e, int cap)
{
    struct run *r = R;
    int n;

    if (!r)
        return 0;
    taskENTER_CRITICAL();
    n = (int)r->n_found < cap ? (int)r->n_found : cap;
    memcpy(e, r->found, (size_t)n * sizeof *e);
    taskEXIT_CRITICAL();
    return n;
}

int cmd_echolink(int argc, char **argv)
{
    static const char *const no[] = { "", "", "another voice network is linked, or has the PTT: end it first",
                                      "no memory", "not a call sign to call" };
    static struct el_status s;
    int r = EL_RUN_OK;

    if (argc == 2 && same_text(argv[0], "connect"))
        r = el_run_connect(argv[1]);
    else if (argc == 2 && same_text(argv[0], "find"))
        r = el_run_search(argv[1]);
    else if (argc == 1 && same_text(argv[0], "end"))
        el_run_end();
    else if (argc)
        return CMD_USAGE;
    el_run_status(&s);
    if (r)
        say("not done: %s\n", r == EL_RUN_GATE ? el_block_text(s.block) : no[r]);
    say("echolink: %s; %s %s%s%s\n", s.on ? "ON, the PTT talks to it" : "off", s.what, el_phase_text(s.phase),
        s.end ? ", " : "", el_end_text(s.end));
    say("%s; heard %lu, sent %lu packets, lost %lu; %lu stations in the last list\n",
        s.talking ? "TALKING" : s.hearing ? "the other station is talking" : el_talk_text(s.talk_why),
        (unsigned long)s.heard, (unsigned long)s.sent, (unsigned long)s.lost, (unsigned long)s.stations);
    say("nothing is transmitted on the air\n");
    return CMD_OK;
}
