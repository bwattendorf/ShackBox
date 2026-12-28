/* AllStar Link on the radio: see as_run.h. Nothing here keys the
 * transmitter. */
#define LOG_TAG "allstar"
#include "FreeRTOS.h"
#include "task.h"
#include "as_run.h"
#include "gps.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "net_get.h"
#include "nt.h"
#include "nt_mic.h"
#include "radio.h"
#include "remote.h"
#include "timeset.h"
#include "tx_guard.h"
#include "udp_peer.h"
#include "wifi.h"

#define STACK   2560                    /* words */
#define PEER    3                       /* udp_peer.h's: AllStar's own */
#define RX_N    4096                    /* datagrams waiting, bytes with their lengths */
#define MIC_N   2048                    /* 8 kHz: 256 ms */
#define PCM_N   4096                    /* 8 kHz heard: 512 ms */
#define PCM_GO  800                     /* 100 ms gathered before it plays: the network's jitter */
#define PCM_OLD_MS 200                  /* less than that and no more coming: played as it is */
#define AHEAD_MS 60                     /* the speaker's ring filled this far */
#define BUF     2048                    /* the registration's request, then its answer */

struct run {
    struct as_node n;                   /* the task's */
    struct nt_dec dec;                  /* the radio task's */
    uint8_t rx[RX_N];                   /* Wi-Fi task -> the task: 2 bytes of length, the bytes */
    volatile uint32_t rx_wr, rx_rd;
    int16_t mic[MIC_N];                 /* radio task -> the task */
    volatile uint32_t mic_wr, mic_rd;
    int16_t pcm[PCM_N];                 /* the task -> voc task */
    volatile uint32_t pcm_wr, pcm_rd;
    volatile uint32_t pcm_ms;           /* when the last came */
    struct net_get g;
    uint8_t buf[BUF];
};
static struct run *volatile R;
static TaskHandle_t task;

/* asked by the GUI task (critical section) */
static struct as_cfg cfg;
static uint8_t have_cfg;
static volatile uint32_t cfg_gen, want_node, want_gen;
static volatile uint8_t session;        /* connected, not ENDed: the PTT is ours */
static struct as_status shown;
/* the PTT: the radio task says pressed; the task says a talk is on */
static volatile uint8_t ptt, talk;
static volatile uint32_t lost;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* ------------------------------------------------------------ the radio task */

static void as_ptt_edge(int edge)
{
    ptt = edge == 1;
    if (!edge)
        talk = 0;                       /* let go: nothing more is taken, at once */
}

static void (*volatile poll_before)(void);

static void as_radio_poll(void)
{
    static uint8_t probe;

    if (poll_before)
        poll_before();                  /* Network Terminal's: a talk of its own to end */
    if (talk == probe)
        return;
    probe = talk;
    if (probe && R)
        nt_dec_init(&R->dec);
    radio_src_stream(probe);            /* the microphone at 48 kHz; nothing keyed */
}

void as_mic_sample(int16_t s)
{
    struct run *r = R;
    int16_t o;

    if (!talk || !r || !nt_dec_put(&r->dec, s, &o))
        return;
    if (r->mic_wr - r->mic_rd >= MIC_N) {
        lost++;
        return;
    }
    r->mic[r->mic_wr % MIC_N] = o;
    __asm__ volatile("" ::: "memory");  /* the sample before the index */
    r->mic_wr++;
}

/* ------------------------------------------------------------ the voc task */

int as_voc_pull(int16_t *out, int ahead_ms)
{
    static uint8_t going;
    struct run *r = R;
    uint32_t n;

    if (!r)
        return 0;
    n = r->pcm_wr - r->pcm_rd;
    if (radio_tx.on || talk) {          /* half duplex; and nothing over a transmission */
        r->pcm_rd = r->pcm_wr;
        going = 0;
        return 0;
    }
    if (n < AS_FRAME_SAMPLES) {
        going = 0;
        return 0;
    }
    if (!going && n < PCM_GO && now_ms() - r->pcm_ms < PCM_OLD_MS)
        return 0;
    if (going && ahead_ms >= AHEAD_MS)
        return 0;
    going = 1;
    for (int i = 0; i < AS_FRAME_SAMPLES; i++)
        out[i] = r->pcm[(r->pcm_rd + (uint32_t)i) % PCM_N];
    __asm__ volatile("" ::: "memory");
    r->pcm_rd += AS_FRAME_SAMPLES;
    return 1;
}

/* ------------------------------------------------------------ the Wi-Fi task */

static void as_datagram(const uint8_t *p, int n)
{
    struct run *r = R;
    uint32_t w;

    if (!r || n <= 0)
        return;
    w = r->rx_wr;
    if (RX_N - (w - r->rx_rd) < (uint32_t)n + 2) {
        lost++;
        return;
    }
    r->rx[w++ % RX_N] = (uint8_t)(n >> 8);
    r->rx[w++ % RX_N] = (uint8_t)n;
    for (int i = 0; i < n; i++)
        r->rx[w++ % RX_N] = p[i];
    __asm__ volatile("" ::: "memory");
    r->rx_wr = w;
}

/* ------------------------------------------------------------ the task */

static void io_open(void *a, const char *host, uint32_t ip, uint16_t port)
{
    (void)a;
    R->rx_rd = R->rx_wr;                /* the last peer's */
    udp_peer_open_n(PEER, host, ip, port, port == 53 ? 0 : R->n.cfg.port, as_datagram);
}

static void io_close(void *a)
{
    (void)a;
    udp_peer_close_n(PEER);
}

static int io_ready(void *a)
{
    struct udp_peer_info i;

    (void)a;
    udp_peer_info_n(PEER, &i);
    return i.state == UDPP_OPEN ? 1 : i.state == UDPP_NO_ADDRESS && !i.no_socket ? -1 : 0;
}

static int io_send(void *a, const uint8_t *p, int n)
{
    (void)a;
    if (udp_peer_send_n(PEER, p, n))
        return 1;
    lost++;
    return 0;
}

static uint32_t io_dns(void *a)
{
    struct wifi_status w;

    (void)a;
    wifi_status(&w);
    return w.dns;
}

static int io_reg(void *a)
{
    struct run *r = R;
    uint32_t utc = timeset_unix(&gps, now_ms());
    int n;

    (void)a;
    if (r->g.r == NG_BUSY)
        return -1;
    n = as_reg_build(&r->n.cfg, (char *)r->buf, sizeof r->buf);
    if (n < 0)
        return -1;
    return net_get_send(&r->g, r->n.cfg.host[0] ? r->n.cfg.host : AS_REG_HOST, r->buf, sizeof r->buf, n, utc,
                        now_ms()) == NG_BUSY ? 0 : -1;
}

static void io_play(void *a, const int16_t *p, int n)
{
    struct run *r = R;

    (void)a;
    r->pcm_ms = now_ms();
    if (r->pcm_wr - r->pcm_rd > PCM_N - (uint32_t)n) {
        lost++;
        return;
    }
    for (int i = 0; i < n; i++)
        r->pcm[(r->pcm_wr + (uint32_t)i) % PCM_N] = p[i];
    __asm__ volatile("" ::: "memory");
    r->pcm_wr += (uint32_t)n;
}

/* the registration under way: its answer read */
static void reg_step(struct run *r)
{
    int s = net_get_step(&r->g, now_ms());

    if (s == NG_BUSY)
        return;
    if (s == NG_OK || s == NG_CUT) {
        uint32_t refresh = 0;
        uint32_t n = 0;
        const char *b = (const char *)net_get_body(&r->g, &n);
        enum as_reg a = as_reg_read(b, (int)n, r->n.cfg.node, &refresh);

        LOGI("registration: %s", as_reg_text(a));
        as_node_reg(&r->n, 1, a, refresh, now_ms());
    } else {
        LOGW("registration: no answer (%d, HTTP %d)", s, r->g.http);   /* net_get.h NG_* */
        as_node_reg(&r->n, 0, AS_REG_UNCLEAR, 0, now_ms());
    }
    net_get_wipe(r->buf, sizeof r->buf);
    r->g.r = NG_IDLE;
}

static void publish(struct run *r, uint8_t block)
{
    struct as_status s;
    uint32_t now = now_ms();

    memset(&s, 0, sizeof s);
    s.phase = r->n.phase;
    s.end = r->n.end;
    s.talking = r->n.talking;
    s.talk_why = r->n.talk_why;
    s.heard = (uint8_t)as_node_heard(&r->n, now);
    s.reg_ok = r->n.reg_ok;
    s.block = block;
    s.to = r->n.to;
    s.up_s = r->n.phase == ASP_UP ? (now - r->n.up_t0) / 1000 : 0;
    s.talk_s = r->n.talking ? (now - r->n.talk_t0) / 1000 : 0;
    s.rx_frames = r->n.rx_frames;
    s.tx_frames = r->n.tx_frames;
    s.lost = lost;
    memcpy(s.message, r->n.message, sizeof s.message);
    taskENTER_CRITICAL();
    shown = s;
    taskEXIT_CRITICAL();
}

static void as_task(void *arg)
{
    static struct as_cfg c;             /* the task's copy: off its stack */
    static uint8_t dg[UDP_PEER_BIG_IN];
    static int16_t pcm[AS_FRAME_SAMPLES];
    uint32_t cg = 0, wg = 0, node, g;
    uint8_t was = 0, phase = 0;
    struct run *r = R;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the library is built hard-float (VFP, NEON) */
    for (;;) {
        struct as_live live = { wifi_address(0) != 0 };
        int tx_on = tx_guard_enabled() == TXG_ENABLE_ON;

        vTaskDelay(pdMS_TO_TICKS(10));
        if (cg != cfg_gen) {
            taskENTER_CRITICAL();
            c = cfg;
            cg = cfg_gen;
            taskEXIT_CRITICAL();
            as_node_cfg(&r->n, &c);
            net_get_wipe(&c, sizeof c);
        }
        taskENTER_CRITICAL();
        node = want_node;
        g = want_gen;
        taskEXIT_CRITICAL();
        if (wg != g) {
            wg = g;
            if (!node)
                as_node_disconnect(&r->n, now_ms());
            else if (as_node_connect(&r->n, node, &live, now_ms()))
                LOGW("not connected: %s", as_block_text(as_gate(&r->n.cfg, &live)));
        }
        while (r->rx_rd != r->rx_wr) {
            uint32_t at = r->rx_rd;
            int n = r->rx[at % RX_N] << 8 | r->rx[(at + 1) % RX_N];

            __asm__ volatile("" ::: "memory");
            for (int i = 0; i < n && i < (int)sizeof dg; i++)
                dg[i] = r->rx[(at + 2 + (uint32_t)i) % RX_N];
            r->rx_rd = at + 2 + (uint32_t)n;
            as_node_rx(&r->n, dg, n < (int)sizeof dg ? n : (int)sizeof dg, now_ms());
        }
        if (r->g.r == NG_BUSY)
            reg_step(r);
        as_node_tick(&r->n, &live, now_ms());
        /* the talk: the PTT's edge, its limits, the voice */
        if (ptt != was) {
            was = ptt;
            r->mic_rd = r->mic_wr;
            talk = (uint8_t)as_node_ptt(&r->n, was, tx_on, radio_tx.on != 0, now_ms());
            if (was && !talk)
                LOGW("PTT: %s", as_talk_text(r->n.talk_why));
        }
        as_node_talk_tick(&r->n, tx_on, radio_tx.on != 0, now_ms());
        if (!r->n.talking || !ptt)
            talk = 0;
        while (r->mic_wr - r->mic_rd >= AS_FRAME_SAMPLES) {
            for (int i = 0; i < AS_FRAME_SAMPLES; i++)
                pcm[i] = r->mic[(r->mic_rd + (uint32_t)i) % MIC_N];
            __asm__ volatile("" ::: "memory");
            r->mic_rd += AS_FRAME_SAMPLES;
            as_node_voice(&r->n, pcm, now_ms());
        }
        if (phase != r->n.phase) {
            phase = r->n.phase;
            LOGI("node %lu: %s%s%s", (unsigned long)r->n.to, as_phase_text(phase), r->n.end ? ": " : "",
                 as_end_text(r->n.end));
        }
        publish(r, (uint8_t)as_gate(&r->n.cfg, &live));
    }
}

/* ------------------------------------------------------------ the page, the console */

void as_run_cfg(const struct as_cfg *c)
{
    taskENTER_CRITICAL();
    cfg = *c;
    have_cfg = 1;
    cfg_gen++;
    taskEXIT_CRITICAL();
}

int as_run_have_cfg(void)
{
    return have_cfg;
}

void as_run_cfg_get(struct as_cfg *c)
{
    taskENTER_CRITICAL();
    *c = cfg;
    taskEXIT_CRITICAL();
}

static const struct as_node_io as_io = { 0, io_open, io_close, io_ready, io_send, io_dns, io_reg, io_play };

static int start(void)
{
    struct run *r = R;

    if (!r) {
        if (!heap_room(sizeof *r) || !(r = pvPortMalloc(sizeof *r)))
            return -1;
        memset(r, 0, sizeof *r);
        as_node_init(&r->n, &as_io);
        R = r;
    }
    if (!task && (!heap_room(STACK * 4 + 512) ||
                  xTaskCreate(as_task, "allstar", STACK, 0, tskIDLE_PRIORITY + 1, &task) != pdPASS)) {
        task = 0;
        return -1;
    }
    return 0;
}

int as_run_connect(uint32_t node)
{
    struct as_live live = { wifi_address(0) != 0 };
    struct as_cfg *c = &cfg;            /* written by this task alone */

    if (!node || node > AS_NODE_MAX || node == c->node)
        return AS_RUN_NODE;
    if (!as_may_connect(c, &live))
        return AS_RUN_GATE;
    if (nt_is_on())
        return AS_RUN_TERMINAL;
    if (start())
        return AS_RUN_ROOM;
    session = 1;
    if (radio_net_poll != as_radio_poll) {
        poll_before = radio_net_poll;
        radio_net_poll = as_radio_poll;
    }
    radio_net_ptt = as_ptt_edge;        /* the PTT is AllStar's: never a key-up */
    taskENTER_CRITICAL();
    want_node = node;
    want_gen++;
    taskEXIT_CRITICAL();
    LOGI("the PTT talks to AllStar, never on the air");
    return AS_RUN_OK;
}

void as_run_end(void)
{
    if (!session)
        return;
    ptt = talk = 0;                     /* the radio task's poll takes the probe off */
    radio_net_ptt = 0;                  /* the PTT back to the transmitter */
    session = 0;
    taskENTER_CRITICAL();
    want_node = 0;
    want_gen++;
    taskEXIT_CRITICAL();
}

int as_run_on(void)
{
    return session;
}

void as_run_status(struct as_status *s)
{
    struct as_live live = { wifi_address(0) != 0 };

    taskENTER_CRITICAL();
    *s = shown;
    taskEXIT_CRITICAL();
    s->on = session;
    s->block = (uint8_t)as_gate(&cfg, &live);
}

int cmd_allstar(int argc, char **argv)
{
    static const char *const no[] = { "", "", "Network Terminal has the PTT: turn it off first", "no memory",
                                      "not a node to call" };
    struct as_status s;
    int ok = 1, r;

    if (argc == 2 && same_text(argv[0], "connect")) {
        uint32_t node = parse_number(argv[1], 10, &ok);

        if (!ok)
            return CMD_USAGE;
        r = as_run_connect(node);
        as_run_status(&s);
        if (r)
            say("not connected: %s\n", r == AS_RUN_GATE ? as_block_text(s.block) : no[r]);
    } else if (argc == 1 && same_text(argv[0], "end")) {
        as_run_end();
    } else if (argc) {
        return CMD_USAGE;
    }
    as_run_status(&s);
    say("allstar: %s; node %lu: %s%s%s\n", s.on ? "ON, the PTT talks to it" : "off", (unsigned long)s.to,
        as_phase_text(s.phase), s.end ? ", " : "", as_end_text(s.end));
    say("%s; heard %lu, sent %lu frames, lost %lu\n",
        s.talking ? "TALKING" : s.heard ? "someone is talking" : as_talk_text(s.talk_why), (unsigned long)s.rx_frames,
        (unsigned long)s.tx_frames, (unsigned long)s.lost);
    say("nothing is transmitted on the air\n");
    return CMD_OK;
}
