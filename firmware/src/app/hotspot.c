/* MENU > HOTSPOT: see hotspot.h.
 *
 * The task "hotspot", made the first time the page opens (hotspot_open;
 * never at start-up): every HS_TICK_MS, or at once when a datagram
 * comes, it
 *   - takes the settings (our call, the reflector, its module, its host)
 *     and LINK, and asks the Wi-Fi task for the socket (wifi/udp_peer.h);
 *   - runs the link (dextra.h: link request, keep-alive, unlink; the
 *     only packets ever sent);
 *   - hands each datagram from the reflector to dextra_parse(), the
 *     stream's to dvstream.h, which gives the AMBE frames back at 20 ms;
 *     those go to the vocoder as the radio's own D-STAR receiver's do
 *     (drivers/call_rx.h call_rx_frame, codec 2), and the call to the call
 *     display and RX history as its messages (call_rx_post: CI_ALIVE every
 *     ALIVE_MS, CI_TEXT for each field, CI_END), mode CALL_DSTAR;
 *   - keeps a copy of all that for the page (hotspot_status).
 * A network stream that starts while the call display has another call
 * (the radio's own D-STAR receiver) is not played: dvs_drop.
 *
 * Its stack: HS_STACK words. Its deepest path is a LOGI (log.c's
 * formatting) under the loop's locals (a datagram, 57 bytes; a few short
 * strings); the status and the stream are static, not on the stack. Its
 * high-water mark goes in the log at each call's end, and in "hotspot". */
#define LOG_TAG "hotspot"
#include "FreeRTOS.h"
#include "task.h"
#include "heap_room.h"
#include "queue.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "settings.h"
#include "call_rx.h"
#include "gps.h"
#include "timeset.h"
#include "tz_clock.h"
#include "station.h"
#include "udp_peer.h"
#include "wifi.h"
#include "web.h"
#include "hotspot_json.h"
#include "dextra.h"
#include "dvstream.h"
#include "hotspot.h"
#include "hs_net.h"
#include "scout_run.h"
#include "nt.h"
#include "hs_card.h"

#define HS_STACK    1280                /* words: 5 KB; 2368 bytes deep (tools/stack_depth.py) */
#define HS_TICK_MS  5                   /* the frames are 20 ms apart */
#define HS_IDLE_MS  50                  /* LINK off: a slower look */
#define RXQ_N       24                  /* datagrams waiting: ~0.5 s of voice */
#define ALIVE_MS    500                 /* as dv_call.c: call_rx.c ends a call after 1.5 s without */
#define UNLINK_MS   500                 /* the unlink's time to go before the socket closes */
#define OWN_END_MS  2000                /* call_rx.c ends a call 1.5 s after its last word */
#define PUBLISH_MS  100                 /* the page's copy, at most this often */
#define CI_ALIVE    1                   /* call_rx.c's message types */
#define CI_END      2
#define CI_TEXT     4

struct rx_pkt {
    uint8_t n;
    uint8_t b[HS_NET_PKT_MAX];          /* the longest datagram of any network (YSFD) */
};

static TaskHandle_t task;
static QueueHandle_t rxq;
static volatile int link_on;            /* LINK */
static volatile int off_asked, off_done;
static volatile uint32_t rx_dropped;    /* datagrams the queue had no room for */

/* the task's own (static: not on its stack) */
static struct dxl lk;
static struct dvstream ds;
static struct hs_status work;           /* built here, copied to shown */
static int posting;                     /* our call is on the call display */
static uint32_t alive_at, ended_at, unlink_at;
static uint8_t pending;                 /* call fields still to post (bits CALL_T_*) */
static int sock_open;
static uint32_t linked_at, published_at;
static int cur_net = HSN_DEXTRA;        /* hs_net.h: the network the settings ask for */
static const char *net_why = "";        /* hs_net_configure's: why LINK cannot go */
static uint8_t out_pkt[HS_NET_OUT_MAX]; /* a packet to send: static, not on the stack */

/* what the page sees */
static struct hs_status shown;

/* Network Terminal (nt.h): who we are, for its PTT and its packets */
static struct nt_ctx nt_x;
static struct nt_tx_ctx nt_t;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

static void publish(void)
{
    work.changes++;
    taskENTER_CRITICAL();
    shown = work;
    taskEXIT_CRITICAL();
}

/* the Wi-Fi task: a datagram from the reflector */
static void rx_in(const uint8_t *p, int n)
{
    static struct rx_pkt k;             /* the Wi-Fi task's alone: not on its stack */

    if (n <= 0 || n > (int)sizeof k.b) {
        rx_dropped++;
        return;
    }
    k.n = (uint8_t)n;
    memcpy(k.b, p, (unsigned)n);
    if (xQueueSend(rxq, &k, 0) != pdTRUE)
        rx_dropped++;
}

/* ------------------------------------------------------------ the call display */

static void post_mode(int type)
{
    uint8_t m = CALL_DSTAR;

    call_rx_post(type, &m, 1);
}

static const char *field_text(int f)
{
    switch (f) {
    case CALL_T_SRC: return ds.call.my;
    case CALL_T_DST: return ds.call.ur;
    case CALL_T_SFX: return ds.call.sfx;
    case CALL_T_RPT1: return ds.call.rpt1;
    case CALL_T_RPT2: return ds.call.rpt2;
    case CALL_T_MSG: return ds.call.msg;
    }
    return "";
}

/* the fields not yet posted, as call_rx's queue takes them */
static void post_fields(void)
{
    for (int f = CALL_T_SRC; f <= CALL_T_MSG && pending; f++) {
        uint8_t p[2 + 24];
        const char *t = field_text(f);
        int n = 0;

        if (!(pending & 1 << f))
            continue;
        p[0] = CALL_DSTAR;
        p[1] = (uint8_t)f;
        while (t[n] && n < 24) {
            p[2 + n] = (uint8_t)t[n];
            n++;
        }
        if (!call_rx_post(CI_TEXT, p, 2 + n))
            return;                     /* full: the rest next time */
        pending &= (uint8_t)~(1 << f);
    }
}

static void copy_call(struct hs_call *c, uint32_t now)
{
    memcpy(c->my, ds.call.my, sizeof c->my);
    memcpy(c->sfx, ds.call.sfx, sizeof c->sfx);
    memcpy(c->ur, ds.call.ur, sizeof c->ur);
    memcpy(c->rpt1, ds.call.rpt1, sizeof c->rpt1);
    memcpy(c->rpt2, ds.call.rpt2, sizeof c->rpt2);
    memcpy(c->msg, ds.call.msg, sizeof c->msg);
    c->dur_ms = now - c->start_ms;
    if (!c->clock[0]) {
        timeset_local(c->clock, sizeof c->clock, &gps, now, tz_clock_offset_q());
        timeset_utc(c->utc, sizeof c->utc, &gps, now);
    }
}

/* our call over (@how: why): the call display told, the call in the list */
static void finish(uint32_t now, const char *how)
{
    if (!posting)
        return;
    post_fields();
    post_mode(CI_END);
    posting = 0;
    ended_at = now | 1;
    copy_call(&work.last, now);
    work.last.active = 0;
    memmove(&work.recent[1], &work.recent[0], (HOTSPOT_RECENT - 1) * sizeof work.recent[0]);
    work.recent[0] = work.last;
    if (work.recent_n < HOTSPOT_RECENT)
        work.recent_n++;
    LOGI("call %s %s after %lu s: %lu frames, %lu lost, %lu filled, %lu muted, %lu late "
         "(stack: %u bytes never used)", work.last.my, how, (unsigned long)(work.last.dur_ms / 1000),
         (unsigned long)ds.frames, (unsigned long)ds.lost, (unsigned long)ds.filled, (unsigned long)ds.muted,
         (unsigned long)ds.late, (unsigned)(uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t)));
}

static void stream_events(uint32_t now)
{
    if (ds.started) {
        ds.started = 0;
        /* the call display busy, and not with our own last call (its end
         * may wait in call_rx.c's queue): the radio's receiver has it */
        if (call_rx_active() && !posting && (!ended_at || now - ended_at > OWN_END_MS)) {
            LOGI("a stream while the radio shows another call: not played");
            dvs_drop(&ds, now);
            work.ignored++;
        } else {
            posting = 1;
            post_mode(CI_ALIVE);
            alive_at = now;
            pending = 0x7E;             /* CALL_T_SRC .. CALL_T_MSG */
            memset(&work.last, 0, sizeof work.last);
            work.last.start_ms = now;
            work.last.active = 1;
            work.have_last = 1;
            work.streams++;
            LOGI("call: %s/%s UR %s RPT1 %s RPT2 %s", ds.call.my, ds.call.sfx, ds.call.ur, ds.call.rpt1,
                 ds.call.rpt2);
        }
    }
    if (ds.changed) {
        ds.changed = 0;
        if (posting) {
            pending = 0x7E;
            if (ds.call.msg[0])
                LOGI("message: %s", ds.call.msg);
        }
    }
    if (posting && ds.active && now - alive_at >= ALIVE_MS) {
        post_mode(CI_ALIVE);
        alive_at = now;
    }
    if (posting)
        post_fields();
    if (posting && ds.active)
        copy_call(&work.last, now);
    if (ds.ended) {
        static const char *const how[] = { "", "ended", "timed out", "too long: ignored" };

        finish(now, how[ds.ended <= 3 ? ds.ended : 0]);
        ds.ended = 0;
    }
}

/* ------------------------------------------------------------ the task */

static void datagram(const struct rx_pkt *k, uint32_t now)
{
    struct dsvt v;
    enum dextra_kind kind;

    if (cur_net != HSN_DEXTRA) {
        hs_net_datagram(k->b, k->n, now);
        return;
    }
    kind = dextra_parse(k->b, k->n, lk.call8, lk.mod, &v);
    if (lk.state != DXL_LINKED && lk.state != DXL_LINKING && kind != DX_UNLINKED)
        return;                         /* not linked: nothing of the reflector's is played */
    dxl_heard(&lk, now, kind);
    if (kind == DX_HEADER)
        dvs_header(&ds, now, v.id, v.hdr);
    else if (kind == DX_VOICE)
        dvs_voice(&ds, now, v.id, v.seq, v.last, v.ambe, v.slow);
}

/* the frames due: to the vocoder */
static void play(uint32_t now)
{
    uint8_t f[9];
    enum dvs_out r;

    while ((r = dvs_tick(&ds, now, f)) != DVS_NOTHING) {
        if (r == DVS_MUTE || !posting || nt_talking())
            continue;                   /* silence: no frame (or we talk: half duplex) */
        if (call_rx_frame)
            call_rx_frame(2, f, 9);     /* D-STAR's AMBE, as the radio's receiver gives it */
        work.frames++;
    }
}

static enum hs_link link_state(const struct udp_peer_info *u)
{
    if (!work.wifi_on || !work.my_ip || u->state == UDPP_NO_NET)
        return HS_NO_WIFI;
    if (u->state == UDPP_RESOLVING || (u->state == UDPP_CLOSED && lk.want))
        return HS_RESOLVING;
    if (u->state == UDPP_NO_ADDRESS)
        return HS_NO_ADDRESS;
    if (cur_net != HSN_DEXTRA) {
        const char *why;
        uint32_t at;

        switch (hs_net_link(&why, &at)) {
        case 2: return HS_LINKED;
        case 3: return HS_WAITING;
        default: return HS_LINKING;
        }
    }
    switch (lk.state) {
    case DXL_LINKING: return HS_LINKING;
    case DXL_LINKED: return HS_LINKED;
    case DXL_WAITING: return HS_WAITING;
    default: return HS_RESOLVING;
    }
}

/* Network Terminal's view of the settings (nt.h): our call and IDs,
 * where a talk goes. @call "" when not valid. */
static void nt_settings(const struct settings *s, const char *call)
{
    memset(&nt_x, 0, sizeof nt_x);
    memset(&nt_t, 0, sizeof nt_t);
    format(nt_x.call, sizeof nt_x.call, "%s", call);
    nt_x.dmr_id = s->dmr_id;
    nt_x.tg = s->hsx_tg;
    format(nt_t.call, sizeof nt_t.call, "%s", call);
    memcpy(nt_t.ref, s->hs_ref, sizeof nt_t.ref - 1);
    nt_t.mod = s->hs_mod >= 'A' && s->hs_mod <= 'Z' ? (char)s->hs_mod : 'A';
    nt_t.src = s->dmr_id;
    nt_t.dst = s->hsx_tg;
    nt_t.rptr = hs_dmr_hotspot_id(s->dmr_id, s->hsx_essid <= 99 ? s->hsx_essid : 0);   /* as hs_net's login */
    nt_t.slot = s->hsx_slot == 1 ? 1 : 2;
    nt_t.cc = s->hsx_cc >= 1 && s->hsx_cc <= 15 ? s->hsx_cc : 1;
}

static void nt_send(void *arg, const uint8_t *p, int n)
{
    (void)arg;
    if (!udp_peer_send(p, n))
        LOGW("a Terminal packet not queued");
}

/* the settings and LINK into the link and the socket */
static void configure(uint32_t now)
{
    struct settings s;
    char call[STATION_CALL_MAX + 1], call8[DEXTRA_CALL_LEN + 1], ref[DEXTRA_REF_LEN + 1];
    char host[DEXTRA_HOST_MAX + 1];
    uint32_t ip = 0;
    int ok_call, ok_ref, want;
    char mod;

    settings_get(&s);
    s.ft8_call[sizeof s.ft8_call - 1] = 0;
    s.hs_ref[sizeof s.hs_ref - 1] = 0;
    s.hs_host[sizeof s.hs_host - 1] = 0;
    ok_call = !station_call(s.ft8_call, call, sizeof call) && !dextra_call8(call, call8);
    ok_ref = !dextra_ref(s.hs_ref, ref);
    mod = s.hs_mod >= 'A' && s.hs_mod <= 'Z' ? (char)s.hs_mod : 'A';
    if (s.hs_host[0])
        format(host, sizeof host, "%s", s.hs_host);
    else if (ok_ref)
        dextra_ref_host(ref, host, sizeof host);
    else
        host[0] = 0;
    if (!dextra_ipv4(host, &ip))
        ip = 0;
    cur_net = hs_net_of(&s);
    nt_settings(&s, ok_call ? call : "");
    if (cur_net != HSN_DEXTRA) {
        /* DMR / YSF / M17 (hs_net.h): the host is SET's hotspot server */
        uint16_t port;
        const char *why;
        uint32_t at;

        s.hsx_host[sizeof s.hsx_host - 1] = 0;
        format(host, sizeof host, "%s", s.hsx_host);
        if (!dextra_ipv4(host, &ip))
            ip = 0;
        port = s.hsx_port ? s.hsx_port : hs_net_port(cur_net);
        want = link_on && ok_call && host[0] && !off_asked;
        dxl_want(&lk, 0, "", mod);
        hs_net_configure(cur_net, &s, ok_call ? call : "", want, &net_why);
        want = want && !net_why[0];
        work.ref[0] = 0;
        hs_net_where(work.ref, sizeof work.ref);
        work.mod = ' ';
        format(work.host, sizeof work.host, "%s", host);
        work.link_on = link_on;
        if (want) {
            udp_peer_open(ip ? "" : host, ip, port, port, rx_in);
            sock_open = 1;
            unlink_at = 0;
        } else if (sock_open && !hs_net_link(&why, &at)) {
            if (!unlink_at)
                unlink_at = now | 1;
            if (udp_peer_idle() || now - unlink_at > UNLINK_MS) {
                udp_peer_close();
                sock_open = 0;
                unlink_at = 0;
                LOGI("unlinked; socket closed");
            }
        }
        if (!link_on)
            work.link = HS_OFF;
        else if (!ok_call)
            work.link = HS_NO_CALL;
        else if (!host[0] || net_why[0])
            work.link = HS_NO_REF;
        return;
    }
    want = link_on && ok_call && ok_ref && !off_asked;
    hs_net_configure(HSN_DEXTRA, &s, "", 0, &net_why);     /* the others let go */
    memcpy(work.ref, s.hs_ref, sizeof work.ref);
    work.mod = mod;
    format(work.host, sizeof work.host, "%s", host);
    work.link_on = link_on;
    dxl_want(&lk, want, ok_call ? call8 : "", mod);
    if (want) {
        udp_peer_open(ip ? "" : host, ip, DEXTRA_PORT, DEXTRA_PORT, rx_in);
        sock_open = 1;
        unlink_at = 0;
    } else if (sock_open && lk.state == DXL_OFF) {
        /* the unlink (dxl_step's) out first, then the socket closed */
        if (!unlink_at)
            unlink_at = now | 1;
        if (udp_peer_idle() || now - unlink_at > UNLINK_MS) {
            udp_peer_close();
            sock_open = 0;
            unlink_at = 0;
            LOGI("unlinked; socket closed");
        }
    }
    if (!link_on)
        work.link = HS_OFF;
    else if (!ok_call)
        work.link = HS_NO_CALL;
    else if (!ok_ref)
        work.link = HS_NO_REF;
}

/* switching off or restarting: the unlink, twice (UDP may lose one), out,
 * the socket closed, the call ended */
static void switch_off(uint32_t now)
{
    uint8_t out[DEXTRA_LINK_LEN];
    int n = dxl_unlink_now(&lk, out);

    if (cur_net != HSN_DEXTRA && (n = hs_net_close_now(out_pkt)) > 0) {
        udp_peer_send(out_pkt, n);
        udp_peer_send(out_pkt, n);
        for (uint32_t t0 = now_ms(); !udp_peer_idle() && now_ms() - t0 < UNLINK_MS;)
            vTaskDelay(pdMS_TO_TICKS(10));
        LOGI("unlinked (switching off)");
        n = 0;
    }
    if (n) {
        udp_peer_send(out, n);
        udp_peer_send(out, n);
        for (uint32_t t0 = now_ms(); !udp_peer_idle() && now_ms() - t0 < UNLINK_MS;)
            vTaskDelay(pdMS_TO_TICKS(10));
        LOGI("unlinked (switching off)");
    }
    udp_peer_close();
    sock_open = 0;
    finish(now, "cut off (switching off)");
    dvs_drop(&ds, now);
}

/* the Wi-Fi task: /hotspot.json, from the copy the task made (shown) */
static struct hs_status web_copy;       /* the Wi-Fi task's: not on its stack */
static int web_json(char *out, int size)
{
    hotspot_status(&web_copy);
    return hs_json(out, size, &web_copy);
}

static void hotspot_task(void *arg)
{
    enum hs_link was = HS_OFF;
    uint32_t cfg_at = 0;

    (void)arg;
    for (;;) {
        struct rx_pkt k;
        struct udp_peer_info u;
        uint8_t out[DEXTRA_LINK_LEN];
        uint32_t now;
        int n, busy = lk.want || ds.active || (cur_net != HSN_DEXTRA && (link_on || hs_net_active()));

        if (xQueueReceive(rxq, &k, pdMS_TO_TICKS(busy ? HS_TICK_MS : HS_IDLE_MS)) == pdTRUE) {
            now = now_ms();
            datagram(&k, now);
            while (xQueueReceive(rxq, &k, 0) == pdTRUE)
                datagram(&k, now);
        }
        now = now_ms();
        if (off_asked) {
            if (!off_done) {
                switch_off(now);
                off_done = 1;
            }
            continue;
        }
        if (!cfg_at || now - cfg_at >= 100) {
            cfg_at = now | 1;
            configure(now);
        }
        udp_peer_info(&u);
        while ((n = dxl_step(&lk, now, u.state == UDPP_OPEN, out)) > 0) {
            if (!udp_peer_send(out, n))
                LOGW("a packet not queued");
            if (n == DEXTRA_LINK_LEN && out[9] == ' ')
                LOGI("unlink %s from %s", lk.call8, work.ref);
            else if (n == DEXTRA_LINK_LEN)
                LOGI("link request: %s to %s %c (try %d)", lk.call8, work.ref, lk.mod, lk.tries);
        }
        if (!lk.want && ds.active) {    /* unlinked: the call stops */
            finish(now, "cut off (unlinked)");
            dvs_drop(&ds, now);
        }
        play(now);
        stream_events(now);
        if (cur_net != HSN_DEXTRA) {    /* DMR / YSF / M17 (hs_net.h) */
            const char *why;
            uint32_t at;
            int st;

            while ((n = hs_net_step(now, u.state == UDPP_OPEN, out_pkt)) > 0)
                if (!udp_peer_send(out_pkt, n))
                    LOGW("a packet not queued");
            hs_net_play(now);
            st = hs_net_link(&why, &at);
            if (st && link_on)
                work.link = link_state(&u);
            work.why = why[0] ? why : net_why;
            work.retry_s = st == 3 && (int32_t)(at - now) > 0 ? (at - now + 999) / 1000 : u.retry_ms / 1000;
        }
        /* the page's copy */
        if (lk.want)
            work.link = link_state(&u);
        work.ip = u.ip;
        work.my_ip = wifi_address(&work.wifi_on);
        work.web = work.my_ip && web_listening();
        if (cur_net == HSN_DEXTRA) {
            work.why = lk.why ? lk.why : "";
            work.retry_s = lk.state == DXL_WAITING && (int32_t)(lk.retry_at - now) > 0
                           ? (lk.retry_at - now + 999) / 1000 : u.retry_ms / 1000;
        }
        work.lost = ds.lost;
        work.polls = lk.polls;
        work.stack_free = (uint32_t)(uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t));
        if (work.link != was) {
            if (work.link == HS_LINKED) {
                linked_at = now;
                LOGI("linked to %s %c (stack: %lu bytes never used)", work.ref, work.mod,
                     (unsigned long)work.stack_free);
            } else if (work.link == HS_WAITING) {
                LOGW("not linked: %s; again in %lu s", work.why, (unsigned long)work.retry_s);
            } else if (work.link == HS_NO_CALL) {
                LOGW("LINK: no My Call (SET > My Station)");
            } else if (work.link == HS_NO_WIFI) {
                LOGW("LINK: Wi-Fi not connected");
            }
            was = work.link;
            published_at = 0;           /* at once */
        }
        work.linked_s = work.link == HS_LINKED ? (now - linked_at) / 1000 : 0;
        /* Network Terminal (nt.h): the link for its PTT; what it said, out */
        nt_x.net = (uint8_t)cur_net;
        nt_x.linked = work.link == HS_LINKED;
        nt_t.net = (uint8_t)cur_net;
        nt_publish(&nt_x, &nt_t);
        nt_net_run(nt_send, 0);
        if (!published_at || now - published_at >= PUBLISH_MS) {
            published_at = now | 1;
            publish();
        }
    }
}

/* ------------------------------------------------------------ the page's calls */

void hotspot_open(void)
{
    if (task)
        return;
    if (!rxq && heap_room(RXQ_N * sizeof(struct rx_pkt) + 256))
        rxq = xQueueCreate(RXQ_N, sizeof(struct rx_pkt));
    if (!rxq) {
        LOGW("no room for the hotspot's queue");
        return;
    }
    dxl_init(&lk);
    dvs_init(&ds);
    hs_net_init();
    hs_card_request();                  /* the card's HOTSPOT.TXT (the DMR password) with the map's files */
    if (!heap_room(HEAP_TASK(HS_STACK)) ||
        xTaskCreate(hotspot_task, "hotspot", HS_STACK, 0, tskIDLE_PRIORITY + 1, &task) != pdPASS) {
        task = 0;
        LOGW("no room for the hotspot task");
        return;
    }
    web_set_hotspot(web_json);          /* /hotspot from now on, if the web server runs */
    LOGI("started; heap free %lu bytes", (unsigned long)xPortGetFreeHeapSize());
}

void hotspot_link(int on)
{
    if (!task)
        return;
    if (on && scout_run_running()) {   /* one receiver: Scout has it (scout_run.h) */
        LOGW("LINK refused: Scout is running");
        return;
    }
    link_on = !!on;
    LOGI("LINK %s", on ? "on" : "off");
}

void hotspot_status(struct hs_status *s)
{
    struct settings st;

    if (task) {
        taskENTER_CRITICAL();
        *s = shown;
        taskEXIT_CRITICAL();
        s->started = 1;
        if (!s->changes) {              /* the task has not published yet */
            s->link = HS_OFF;
            s->why = "";
        }
        return;
    }
    memset(s, 0, sizeof *s);            /* not started: the settings only */
    settings_get(&st);
    memcpy(s->ref, st.hs_ref, sizeof s->ref - 1);
    s->mod = st.hs_mod >= 'A' && st.hs_mod <= 'Z' ? (char)st.hs_mod : 'A';
    memcpy(s->host, st.hs_host, sizeof s->host - 1);
    s->why = "";
}

void hotspot_off_wait(uint32_t ms)
{
    if (!task)
        return;                         /* never started: nothing to undo */
    off_asked = 1;
    for (uint32_t t0 = now_ms(); !off_done && now_ms() - t0 < ms;)
        vTaskDelay(pdMS_TO_TICKS(10));
}

const char *hotspot_set_ref(const char *ref)
{
    struct settings s;
    char r[DEXTRA_REF_LEN + 1];

    if (dextra_ref(ref, r))
        return "XRF and three digits";
    settings_get(&s);
    memset(s.hs_ref, 0, sizeof s.hs_ref);
    memcpy(s.hs_ref, r, DEXTRA_REF_LEN);
    settings_set(&s);
    return 0;
}

void hotspot_next_module(void)
{
    struct settings s;

    settings_get(&s);
    s.hs_mod = s.hs_mod >= 'A' && s.hs_mod < 'Z' ? s.hs_mod + 1 : s.hs_mod == 'Z' ? 'A' : 'B';
    settings_set(&s);
}

const char *hotspot_set_host(const char *host)
{
    struct settings s;

    if (host[0] && !dextra_host_ok(host))
        return "letters, digits, '.', '-'";
    settings_get(&s);
    memset(s.hs_host, 0, sizeof s.hs_host);
    memcpy(s.hs_host, host, strlen(host));
    settings_set(&s);
    return 0;
}

/* ------------------------------------------------------------ the console */

int cmd_hotspot(int argc, char **argv)
{
    struct hs_status s;
    struct udp_peer_info u;

    (void)argc;
    (void)argv;
    hotspot_status(&s);
    udp_peer_info(&u);
    if (!s.started) {
        say("hotspot: not started (MENU > DV GW opens it); heap free %lu bytes\n",
            (unsigned long)xPortGetFreeHeapSize());
        return CMD_OK;
    }
    say("hotspot: LINK %s, %s; %s %c via %s", s.link_on ? "on" : "off", hs_link_name(s.link), s.ref, s.mod,
        s.host[0] ? s.host : "-");
    if (s.ip)
        say(" (%lu.%lu.%lu.%lu)", (unsigned long)(s.ip >> 24), (unsigned long)(s.ip >> 16 & 255),
            (unsigned long)(s.ip >> 8 & 255), (unsigned long)(s.ip & 255));
    say("\n");
    if (s.why[0])
        say("last failure: %s; again in %lu s\n", s.why, (unsigned long)s.retry_s);
    say("calls %lu, frames played %lu, lost %lu, ignored %lu; keep-alives sent %lu\n",
        (unsigned long)s.streams, (unsigned long)s.frames, (unsigned long)s.lost, (unsigned long)s.ignored,
        (unsigned long)s.polls);
    say("udp: sent %lu, received %lu, dropped %lu (not the reflector's), queue full %lu\n",
        (unsigned long)u.sent, (unsigned long)u.received, (unsigned long)u.dropped, (unsigned long)rx_dropped);
    say("stack: %lu of %u bytes never used; heap free %lu bytes\n", (unsigned long)s.stack_free,
        (unsigned)(HS_STACK * sizeof(StackType_t)), (unsigned long)xPortGetFreeHeapSize());
    if (s.have_last)
        say("last: %s/%s UR %s RPT1 %s RPT2 %s \"%s\" %lu s%s\n", s.last.my, s.last.sfx, s.last.ur, s.last.rpt1,
            s.last.rpt2, s.last.msg, (unsigned long)(s.last.dur_ms / 1000), s.last.active ? " (on now)" : "");
    return CMD_OK;
}
