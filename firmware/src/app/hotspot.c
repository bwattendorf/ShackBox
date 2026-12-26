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
#include "refl_list.h"
#include "hs_set.h"
#include "hs_relay.h"
#include "hs_air.h"
#include "hotspot_tx.h"
#include "radio.h"
#include "tx_guard.h"
#include "dv_call.h"
#include "dv_feed.h"
#include "hs_xcode.h"
#include "voc_cmd.h"
#include "board.h"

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
static int posting;                     /* our call is on the call display */
static uint32_t alive_at, ended_at, unlink_at;
static uint8_t pending;                 /* call fields still to post (bits CALL_T_*) */
static int sock_open;
/* the host and port the socket was opened for (a change: leave_net first) */
static char open_host[DEXTRA_HOST_MAX + 1];
static uint16_t open_port;
static uint32_t linked_at, published_at;
static int cur_net = HSN_DEXTRA;        /* hs_net.h: the network the settings ask for */
static const char *net_why = "";        /* hs_net_configure's: why LINK cannot go */

/* what the page sees */

/* Network Terminal (nt.h): who we are, for its PTT and its packets */
static struct nt_ctx nt_x;
static struct nt_tx_ctx nt_t;

/* The RF side (docs/HOTSPOT_FULL.md): the tap's ring and the relay (RF ->
 * network, hs_relay.h), the network -> RF path (hs_air.h). Lent from the
 * heap when the task starts (it never ends), so they cost nothing until
 * MENU > DV GW first opens; the pointers the voc task reads are set once
 * and never freed under it. */
struct hs_lent {
    struct hs_rf_ring ring;
    struct hs_relay relay;
    struct hs_air air;
    struct dvstream ds;                 /* the D-STAR stream (DExtra) */
    struct hs_status work;              /* built here, copied to shown */
    struct hs_status web_copy;          /* the Wi-Fi task's: not on its stack */
    uint8_t out_pkt[HS_NET_OUT_MAX];    /* a packet to send: not on the stack */
    struct hs_status shown;             /* any task's copy (hotspot_status, under the lock) */
    struct rx_pkt rx;                   /* the Wi-Fi task's datagram: not on its stack */
    /* the transcoders (hs_xcode.h): the voc task's only; their memory is
       lent from the heap for a transcoded call's time */
    struct hs_xtap xtap;                /* RF -> network */
    struct hs_xair air_xl;              /* network -> RF (its memory: air.xc_mem) */
};
static struct hs_lent *lent;
static struct hs_cfg cfg;               /* the settings as hs_core takes them (configure) */
static struct hs_air_me air_me;
static struct hs_floor fl;
static uint32_t rf_last_ms;             /* the relay's last RF event */
static uint32_t rf_stream;              /* a stream ID a relayed call */
static uint32_t air_tick_ms;            /* the network -> RF path's clock, as the hooks see it */
static volatile uint32_t xtap_want;     /* the hotspot task's word for the tap (hs_xtap_want) */

static uint32_t now_ms(void);

/* the transcoders' memory (the heap, its floor kept: heap_room) and clock */
static void *xc_alloc(size_t n)
{
    return heap_room(n) ? pvPortMalloc(n) : 0;
}

static uint32_t xc_us(void)
{
    return ticks();
}

/* the guard's clock: the ticks (6 a microsecond), wrapping at 2^32 */
static const struct hs_xc_env xc_env = { xc_alloc, vPortFree, xc_us, TICKS_PER_MS / 1000 };

/* hs_air_begin (the hotspot task), before asking to key: the memory for a
 * transcoder, the heap's floor kept (integer code only: this task has no
 * VFP context; hs_xc_size is sizes only) */
static void *xc_take(int from, int to)
{
    size_t n = hs_xc_size(from, to);

    return n && heap_room(n) ? pvPortMalloc(n) : 0;
}

static int tap_put(void *arg, int type, int a, uint32_t src, uint32_t dst, const uint8_t *d, int n)
{
    return hs_rf_put(arg, type, a, src, dst, d, n);
}

/* the voc task: a copy of an RF call's events (dv_call.h), transcoded on
 * the way when the hotspot asks for it (hs_xcode.h) */
static void rf_tap(int type, int a, uint32_t src, uint32_t dst, const uint8_t *d, int n)
{
    if (lent)
        hs_xtap_event(&lent->xtap, &xc_env, xtap_want, now_ms(), type, a, src, dst, d, n, tap_put, &lent->ring);
}

/* the voc task, through hs_air_take: a transcoded network call's frame */
static int air_xc(struct hs_air *a, const uint8_t *in, int n, uint8_t *out)
{
    return hs_xc_air(&lent->air_xl, &xc_env, a, in, n, out);
}

/* the voc task, every pass: an RF call's transcoder lost with no end gives
 * its memory back (the network -> RF one is hs_air's, the hotspot task's) */
static void xc_tick(void)
{
    if (lent)
        hs_xtap_tick(&lent->xtap, &xc_env, now_ms());
}

/* the voc task, through modes/dv_feed.h: the network's next frame */
static int feed_take(int codec, uint8_t *f)
{
    return lent ? hs_air_take(&lent->air, codec, f) : 0;
}

static void ask(int seconds, int src)
{
    radio_tx_ask(seconds, src);         /* hs_air.c asks only with TXG_SRC_HOTSPOT */
}

static const struct hs_air_ops air_ops = { ask, tx_guard_keyed_src, tx_guard_enabled };

/* radio.h's mode as hs_core's, -1 not a DV mode */
static int hs_mode_of_radio(int m)
{
    switch (m) {
    case RADIO_DV: return HSM_DSTAR;
    case RADIO_DMR: return HSM_DMR;
    case RADIO_YSF: return HSM_YSF;
    case RADIO_P25: return HSM_P25;
    case RADIO_NXDN48:
    case RADIO_NXDN96: return HSM_NXDN;
    case RADIO_M17: return HSM_M17;
    }
    return -1;
}

static void radio_now(struct hs_air_radio *r)
{
    r->mode = hs_mode_of_radio(radio.mode);
    r->hz = radio.hz;
    r->rf_busy = dv_call_active() || (lent && lent->relay.state != HSRL_IDLE);  /* M17 has its own */
    r->nt_talking = nt_talking();
    r->other_tx = (radio_tx.on && tx_guard_keyed_src() != TXG_SRC_HOTSPOT) || radio_want_tx > 0 ||
                  voc_bench_on;         /* the voc task benched: it would feed nothing (voc_cmd.h) */
}

/* a network call (DExtra's stream or hs_net's): to the air too, if it may */
static void air_begin(const char *call, const char *sfx, uint32_t src, uint32_t dst, int priv)
{
    struct hs_air_radio r;
    struct hs_air_call c;
    int why;

    if (!lent)
        return;
    memset(&c, 0, sizeof c);
    format(c.call, sizeof c.call, "%s", call ? call : "");
    format(c.sfx, sizeof c.sfx, "%s", sfx ? sfx : "");
    c.src = src;
    c.dst = dst;
    c.priv = (uint8_t)(priv == 1);
    radio_now(&r);
    why = hs_air_begin(&lent->air, &cfg, &r, &air_me, &fl, &c, &air_ops, air_tick_ms);
    if (why == HSA_OK)
        LOGW("network call on the air (TXG_SRC_HOTSPOT asked, %d s at most)", air_me.tot_s);
    else if (cfg.rf_tx == 1)
        LOGI("network call not on the air: %s%s%s", hs_air_why_text(why), why == HSA_ROUTE ? ": " : "",
             why == HSA_ROUTE ? hs_why_text(lent->air.route_why) : "");
}

static int air_frame(const uint8_t *f)
{
    if (!lent || !hs_air_busy(&lent->air))
        return 0;
    hs_air_frame(&lent->air, f, &fl, air_tick_ms);
    return 1;
}

static void air_end(void)
{
    if (lent)
        hs_air_end(&lent->air);
}

static void net_begin(const char *call, uint32_t src, uint32_t dst, int priv)
{
    air_begin(call, "", src, dst, priv);
}

static const struct hs_net_hooks net_hooks = { net_begin, air_frame, air_end };

static void nt_send(void *arg, const uint8_t *p, int n);

/* every tick: the RF events to the relay, the transmitter's state */
static void rf_side(uint32_t now, int linked)
{
    struct hs_rf_ev e;
    struct hs_air_radio r;

    air_tick_ms = now;
    if (!lent)
        return;
    /* the tap's transcoding (hs_xcode.h), none for a call the relay would refuse */
    xtap_want = hs_relay_xc_want(hs_xtap_want(&cfg, linked && !nt_talking()), &nt_t, &fl, now);
    while (hs_rf_get(&lent->ring, &e)) {
        rf_last_ms = now;
        if (e.type == HSE_BEGIN)
            rf_stream = rf_stream * 1103515245u + 12345u + now;
        int was = lent->relay.state;

        if (hs_relay_event(&lent->relay, &e, &cfg, linked && !nt_talking(), &fl, now, &nt_t, rf_stream | 1,
                           nt_send, 0))
            tx_guard_auto_reply(TXG_SRC_HOTSPOT);   /* a call heard on RF: the hotspot's tries start again */
        if (was == HSRL_HEARD && lent->relay.state == HSRL_SENDING)
            LOGI("RF %s call relayed to %s", hs_mode_name(lent->relay.c.mode), hs_net_name(cfg.net));
        else if (was == HSRL_HEARD && lent->relay.state == HSRL_REFUSED && cfg.relay == 1)
            LOGI("RF %s call not relayed: %s", hs_mode_name(lent->relay.c.mode), hs_why_text(lent->relay.why));
        if (lent->relay.state == HSRL_REFUSED)
            lent->xtap.stop_id = hs_relay_tap_stop(&lent->relay);   /* its transcoder stops */
    }
    if (lent->relay.state == HSRL_SENDING && now - rf_last_ms >= HS_FLOOR_LOST_MS)
        hs_relay_lost(&lent->relay, &fl, now, nt_send, 0);     /* the receiver lost it with no end */
    radio_now(&r);
    hs_air_poll(&lent->air, &cfg, &r, &air_me, &fl, &air_ops, now);
    /* unattended keying (tx_guard.h): only with the lock open and RF TX on */
    tx_guard_hotspot_unattended(cfg.on == 1 && cfg.rf_tx == 1 && cfg.tx_unlocked == 1);
}

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

static void publish(void)
{
    lent->work.changes++;
    taskENTER_CRITICAL();
    lent->shown = lent->work;
    taskEXIT_CRITICAL();
}

/* the Wi-Fi task: a datagram from the reflector */
static void rx_in(const uint8_t *p, int n)
{
    struct rx_pkt *k = &lent->rx;       /* the socket is the task's: lent is there */

    if (n <= 0 || n > (int)sizeof k->b) {
        rx_dropped++;
        return;
    }
    k->n = (uint8_t)n;
    memcpy(k->b, p, (unsigned)n);
    if (xQueueSend(rxq, k, 0) != pdTRUE)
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
    case CALL_T_SRC: return lent->ds.call.my;
    case CALL_T_DST: return lent->ds.call.ur;
    case CALL_T_SFX: return lent->ds.call.sfx;
    case CALL_T_RPT1: return lent->ds.call.rpt1;
    case CALL_T_RPT2: return lent->ds.call.rpt2;
    case CALL_T_MSG: return lent->ds.call.msg;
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
    memcpy(c->my, lent->ds.call.my, sizeof c->my);
    memcpy(c->sfx, lent->ds.call.sfx, sizeof c->sfx);
    memcpy(c->ur, lent->ds.call.ur, sizeof c->ur);
    memcpy(c->rpt1, lent->ds.call.rpt1, sizeof c->rpt1);
    memcpy(c->rpt2, lent->ds.call.rpt2, sizeof c->rpt2);
    memcpy(c->msg, lent->ds.call.msg, sizeof c->msg);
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
    copy_call(&lent->work.last, now);
    lent->work.last.active = 0;
    memmove(&lent->work.recent[1], &lent->work.recent[0], (HOTSPOT_RECENT - 1) * sizeof lent->work.recent[0]);
    lent->work.recent[0] = lent->work.last;
    if (lent->work.recent_n < HOTSPOT_RECENT)
        lent->work.recent_n++;
    LOGI("call %s %s after %lu s: %lu frames, %lu lost, %lu filled, %lu muted, %lu late "
         "(stack: %u bytes never used)", lent->work.last.my, how, (unsigned long)(lent->work.last.dur_ms / 1000),
         (unsigned long)lent->ds.frames, (unsigned long)lent->ds.lost, (unsigned long)lent->ds.filled, (unsigned long)lent->ds.muted,
         (unsigned long)lent->ds.late, (unsigned)(uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t)));
}

static void stream_events(uint32_t now)
{
    if (lent->ds.started) {
        lent->ds.started = 0;
        /* the call display busy, and not with our own last call (its end
         * may wait in call_rx.c's queue): the radio's receiver has it */
        if (call_rx_active() && !posting && (!ended_at || now - ended_at > OWN_END_MS)) {
            LOGI("a stream while the radio shows another call: not played");
            dvs_drop(&lent->ds, now);
            lent->work.ignored++;
        } else {
            posting = 1;
            post_mode(CI_ALIVE);
            alive_at = now;
            pending = 0x7E;             /* CALL_T_SRC .. CALL_T_MSG */
            memset(&lent->work.last, 0, sizeof lent->work.last);
            lent->work.last.start_ms = now;
            lent->work.last.active = 1;
            lent->work.have_last = 1;
            lent->work.streams++;
            LOGI("call: %s/%s UR %s RPT1 %s RPT2 %s", lent->ds.call.my, lent->ds.call.sfx, lent->ds.call.ur, lent->ds.call.rpt1,
                 lent->ds.call.rpt2);
            air_begin(lent->ds.call.my, lent->ds.call.sfx, 0, 0, 0);    /* to the air too, if it may (hs_air.h) */
        }
    }
    if (lent->ds.changed) {
        lent->ds.changed = 0;
        if (posting) {
            pending = 0x7E;
            if (lent->ds.call.msg[0])
                LOGI("message: %s", lent->ds.call.msg);
        }
    }
    if (posting && lent->ds.active && now - alive_at >= ALIVE_MS) {
        post_mode(CI_ALIVE);
        alive_at = now;
    }
    if (posting)
        post_fields();
    if (posting && lent->ds.active)
        copy_call(&lent->work.last, now);
    if (lent->ds.ended) {
        static const char *const how[] = { "", "ended", "timed out", "too long: ignored" };

        finish(now, how[lent->ds.ended <= 3 ? lent->ds.ended : 0]);
        lent->ds.ended = 0;
        air_end();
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
        dvs_header(&lent->ds, now, v.id, v.hdr);
    else if (kind == DX_VOICE)
        dvs_voice(&lent->ds, now, v.id, v.seq, v.last, v.ambe, v.slow);
}

/* the frames due: to the vocoder */
static void play(uint32_t now)
{
    uint8_t f[9];
    enum dvs_out r;

    while ((r = dvs_tick(&lent->ds, now, f)) != DVS_NOTHING) {
        if (r == DVS_MUTE || !posting || nt_talking())
            continue;                   /* silence: no frame (or we talk: half duplex) */
        if (air_frame(f))
            continue;                   /* on the air (hs_air.h): not played as well */
        if (call_rx_frame)
            call_rx_frame(2, f, 9);     /* D-STAR's AMBE, as the radio's receiver gives it */
        lent->work.frames++;
    }
}

static enum hs_link link_state(const struct udp_peer_info *u)
{
    if (!lent->work.wifi_on || !lent->work.my_ip || u->state == UDPP_NO_NET)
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
    nt_x.tg = settings_hsx_tg_id(s);
    format(nt_t.call, sizeof nt_t.call, "%s", call);
    memcpy(nt_t.ref, s->hs_ref, sizeof nt_t.ref - 1);
    nt_t.mod = s->hs_mod >= 'A' && s->hs_mod <= 'Z' ? (char)s->hs_mod : 'A';
    nt_t.src = s->dmr_id;
    nt_t.dst = settings_hsx_tg_id(s);
    nt_t.priv = settings_hsx_tg_private(s);     /* a parrot that takes a private call */
    if (s->hsx_net == HSN_M17 && nt_t.dst == HS_PARROT_TG)
        format(nt_t.dst_call, sizeof nt_t.dst_call, "#PARROT");   /* an M17 reflector's own */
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
static void leave_net(int to, uint32_t now);

/* where the host came from (refl_list.h), for the page's copy */
static void host_from(int from, int n, int bad)
{
    lent->work.host_from = (uint8_t)from;
    lent->work.refl_read = hs_card_refl(0, 0) ? REFL_READ_OK : hs_card_refl_big() ? REFL_READ_BIG : REFL_READ_NONE;
    lent->work.refl_n = (uint16_t)n;
    lent->work.refl_bad = (uint16_t)bad;
}

/* one line as the socket opens: the host, its port and where it came from */
static void log_from(const char *host, uint16_t port)
{
    char t[80];

    refl_from_text(lent->work.host_from, lent->work.refl_read, lent->work.refl_n, lent->work.refl_bad, t,
                   sizeof t);
    LOGI("host %s port %u: %s", host, (unsigned)port, t);
}

static void configure(uint32_t now)
{
    struct settings s;
    char call[STATION_CALL_MAX + 1], call8[DEXTRA_CALL_LEN + 1], ref[DEXTRA_REF_LEN + 1];
    char host[DEXTRA_HOST_MAX + 1];
    uint32_t ip = 0;
    int ok_call, ok_ref, want, from, list_n, list_bad;
    uint16_t lport;
    const char *list;
    char mod;

    settings_get(&s);
    s.ft8_call[sizeof s.ft8_call - 1] = 0;
    s.hs_ref[sizeof s.hs_ref - 1] = 0;
    s.hs_host[sizeof s.hs_host - 1] = 0;
    ok_call = !station_call(s.ft8_call, call, sizeof call) && !dextra_call8(call, call8);
    ok_ref = !dextra_ref(s.hs_ref, ref);
    mod = s.hs_mod >= 'A' && s.hs_mod <= 'Z' ? (char)s.hs_mod : 'A';
    /* DExtra's host: HOST as typed; else the REFL in the card's list
       (REFLECT.CSV, refl_list.h); else its old xreflector.net name (none
       of those resolve now, seen 2026-12-23: kept as the last resort) */
    list = hs_card_refl(&list_n, &list_bad);
    from = refl_pick(list, HSN_DEXTRA, s.hs_host, ok_ref ? ref : "", host, sizeof host, &lport);
    if (from == REFL_NONE && ok_ref) {
        dextra_ref_host(ref, host, sizeof host);
        from = REFL_OLD;
    }
    if (!lport)
        lport = DEXTRA_PORT;
    if (!dextra_ipv4(host, &ip))
        ip = 0;
    if (hs_net_of(&s) != cur_net && sock_open)
        leave_net(hs_net_of(&s), now);
    cur_net = hs_net_of(&s);
    nt_settings(&s, ok_call ? call : "");
    /* the RF side's settings (hs_set.h: the SETUP page's RF bytes) */
    hs_set_cfg(&s, link_on, hotspot_tx_unlocked(), &cfg);
    format(air_me.call, sizeof air_me.call, "%s", ok_call ? call : "");
    air_me.cc = s.hsx_cc >= 1 && s.hsx_cc <= 15 ? s.hsx_cc : 1;
    air_me.rx_hz = s.hsx_rx_hz;
    air_me.tot_s = hs_set_tot_s(&s);
    fl.hang_ms = hs_set_hang_ms(&s);
    if (cur_net != HSN_DEXTRA) {
        /* DMR / YSF / M17 (hs_net.h): the host is SET's hotspot server */
        uint16_t port;
        const char *why;
        uint32_t at;

        s.hsx_host[sizeof s.hsx_host - 1] = 0;
        /* SERVER as typed; a bare name ("M17-M17") from the card's list */
        from = refl_pick(list, cur_net, s.hsx_host, "", host, sizeof host, &lport);
        if (!dextra_ipv4(host, &ip))
            ip = 0;
        port = s.hsx_port ? s.hsx_port : lport ? lport : hs_net_port(cur_net);
        want = link_on && ok_call && host[0] && !off_asked;
        /* a bare name before the list is read: no link to it yet */
        if (!hs_card_done() && s.hsx_host[0] && !strchr(s.hsx_host, '.'))
            want = 0;
        host_from(from, list_n, list_bad);
        if (sock_open && (strcmp(host, open_host) || port != open_port))
            leave_net(cur_net, now);
        dxl_want(&lk, 0, "", mod);
        hs_net_configure(cur_net, &s, ok_call ? call : "", want, &net_why);
        want = want && !net_why[0];
        lent->work.ref[0] = 0;
        hs_net_where(lent->work.ref, sizeof lent->work.ref);
        lent->work.mod = ' ';
        format(lent->work.host, sizeof lent->work.host, "%s", host);
        lent->work.link_on = link_on;
        if (want) {
            if (!sock_open)
                log_from(host, port);
            udp_peer_open(ip ? "" : host, ip, port, port, rx_in);
            format(open_host, sizeof open_host, "%s", host);
            open_port = port;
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
            lent->work.link = HS_OFF;
        else if (!ok_call)
            lent->work.link = HS_NO_CALL;
        else if (!host[0] || net_why[0])
            lent->work.link = HS_NO_REF;
        return;
    }
    want = link_on && ok_call && ok_ref && !off_asked;
    /* the REFL's host from the list: not before the list is read (else
       the old name would be tried first) */
    if (!hs_card_done() && !s.hs_host[0])
        want = 0;
    host_from(from, list_n, list_bad);
    hs_net_configure(HSN_DEXTRA, &s, "", 0, &net_why);     /* the others let go */
    format(lent->work.ref, sizeof lent->work.ref, "%s", s.hs_ref);
    lent->work.mod = mod;
    format(lent->work.host, sizeof lent->work.host, "%s", host);
    lent->work.link_on = link_on;
    if (sock_open && (strcmp(host, open_host) || open_port != lport))
        leave_net(HSN_DEXTRA, now);
    dxl_want(&lk, want, ok_call ? call8 : "", mod);
    if (want) {
        if (!sock_open)
            log_from(host, lport);
        udp_peer_open(ip ? "" : host, ip, lport, lport, rx_in);
        format(open_host, sizeof open_host, "%s", host);
        open_port = lport;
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
        lent->work.link = HS_OFF;
    else if (!ok_call)
        lent->work.link = HS_NO_CALL;
    else if (!ok_ref)
        lent->work.link = HS_NO_REF;
}

/* SETUP's NET, or the reflector's host or port, changes while the socket is
 * open (to == cur_net: the same network, another reflector): the old unlink
 * (twice: UDP may lose one) out to the old reflector, then the socket closed;
 * configure() opens it again for the new network. It used to close (or move
 * to the new host) first: "a packet not queued", the old reflector kept the
 * link until its own time-out (seen on the radio 2026-12-23). */
static void leave_net(int to, uint32_t now)
{
    uint8_t out[DEXTRA_LINK_LEN];
    const uint8_t *p = out;
    int n;

    if (cur_net == HSN_DEXTRA) {
        n = dxl_unlink_now(&lk, out);
    } else {
        n = hs_net_leave(to, 1, lent->out_pkt);
        p = lent->out_pkt;
    }
    if (n > 0) {
        udp_peer_send(p, n);
        udp_peer_send(p, n);
        for (uint32_t t0 = now_ms(); !udp_peer_idle() && now_ms() - t0 < UNLINK_MS;)
            vTaskDelay(pdMS_TO_TICKS(10));
        LOGI("unlinked from the old reflector (NET or host changed)");
    }
    udp_peer_close();
    sock_open = 0;
    unlink_at = 0;
    if (lent->ds.active) {
        finish(now, "cut off (NET or host changed)");
        dvs_drop(&lent->ds, now);
    }
}

/* switching off or restarting: the unlink, twice (UDP may lose one), out,
 * the socket closed, the call ended */
static void switch_off(uint32_t now)
{
    uint8_t out[DEXTRA_LINK_LEN];
    int n = dxl_unlink_now(&lk, out);

    if (cur_net != HSN_DEXTRA && (n = hs_net_close_now(lent->out_pkt)) > 0) {
        udp_peer_send(lent->out_pkt, n);
        udp_peer_send(lent->out_pkt, n);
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
    dvs_drop(&lent->ds, now);
}

/* the Wi-Fi task: /hotspot.json, from the copy the task made (shown) */
static int web_json(char *out, int size)
{
    hotspot_status(&lent->web_copy);
    return hs_json(out, size, &lent->web_copy);
}

static void hotspot_task(void *arg)
{
    enum hs_link was = HS_OFF;
    uint32_t cfg_at = 0;

    /* The P25 and NXDN reflector links are shims over shackbox-modes'
     * Rust sessions (app/p25net.c, app/nxdnnet.c -> sbx_p25_*, sbx_nxdn_*),
     * reached from configure()/rf_side() in this task; the library is built
     * hard-float, so this task needs its own FPU context, as every other
     * task that calls the library does (tools/test_task_fp.py). It does not
     * run the vocoders or the transcoder (those stay in the voc task;
     * hs_xcode.h). */
    portTASK_USES_FLOATING_POINT();

    (void)arg;
    for (;;) {
        struct rx_pkt k;
        struct udp_peer_info u;
        uint8_t out[DEXTRA_LINK_LEN];
        uint32_t now;
        int n, busy = lk.want || lent->ds.active || (cur_net != HSN_DEXTRA && (link_on || hs_net_active()));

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
                LOGI("unlink %s from %s", lk.call8, lent->work.ref);
            else if (n == DEXTRA_LINK_LEN)
                LOGI("link request: %s to %s %c (try %d)", lk.call8, lent->work.ref, lk.mod, lk.tries);
        }
        if (!lk.want && lent->ds.active) {    /* unlinked: the call stops */
            finish(now, "cut off (unlinked)");
            dvs_drop(&lent->ds, now);
        }
        play(now);
        stream_events(now);
        if (cur_net != HSN_DEXTRA) {    /* DMR / YSF / M17 (hs_net.h) */
            const char *why;
            uint32_t at;
            int st;

            while ((n = hs_net_step(now, u.state == UDPP_OPEN, lent->out_pkt)) > 0)
                if (!udp_peer_send(lent->out_pkt, n))
                    LOGW("a packet not queued");
            hs_net_play(now);
            st = hs_net_link(&why, &at);
            if (st && link_on)
                lent->work.link = link_state(&u);
            lent->work.why = why[0] ? why : net_why;
            lent->work.retry_s = st == 3 && (int32_t)(at - now) > 0 ? (at - now + 999) / 1000 : u.retry_ms / 1000;
        }
        /* the page's copy */
        if (lk.want)
            lent->work.link = link_state(&u);
        lent->work.ip = u.ip;
        lent->work.my_ip = wifi_address(&lent->work.wifi_on);
        lent->work.web = lent->work.my_ip && web_listening();
        if (cur_net == HSN_DEXTRA) {
            lent->work.why = lk.why ? lk.why : "";
            lent->work.retry_s = lk.state == DXL_WAITING && (int32_t)(lk.retry_at - now) > 0
                           ? (lk.retry_at - now + 999) / 1000 : u.retry_ms / 1000;
        }
        lent->work.lost = lent->ds.lost;
        lent->work.polls = cur_net == HSN_DEXTRA ? lk.polls : hs_net_polls();
        lent->work.stack_free = (uint32_t)(uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t));
        if (lent->work.link != was) {
            if (lent->work.link == HS_LINKED) {
                linked_at = now;
                LOGI("linked to %s %c (stack: %lu bytes never used)", lent->work.ref, lent->work.mod,
                     (unsigned long)lent->work.stack_free);
            } else if (lent->work.link == HS_WAITING) {
                LOGW("not linked: %s; again in %lu s", lent->work.why, (unsigned long)lent->work.retry_s);
            } else if (lent->work.link == HS_NO_CALL) {
                LOGW("LINK: no My Call (SET > My Station)");
            } else if (lent->work.link == HS_NO_WIFI) {
                LOGW("LINK: Wi-Fi not connected");
            }
            was = lent->work.link;
            published_at = 0;           /* at once */
        }
        lent->work.linked_s = lent->work.link == HS_LINKED ? (now - linked_at) / 1000 : 0;
        /* Network Terminal (nt.h): the link for its PTT; what it said, out */
        nt_x.net = (uint8_t)cur_net;
        nt_x.linked = lent->work.link == HS_LINKED;
        nt_t.net = (uint8_t)cur_net;
        nt_publish(&nt_x, &nt_t);
        nt_net_run(nt_send, 0);
        rf_side(now, lent->work.link == HS_LINKED);   /* RF -> network, network -> RF (HOTSPOT_FULL.md) */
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
    /* the task's memory, lent from the heap the first time it opens and
       never freed (the voc task reads the feed and the ring): HOTSPOT_FULL.md */
    if (!lent && heap_room(sizeof *lent + 256))
        lent = pvPortMalloc(sizeof *lent);
    if (!lent || hs_net_init()) {
        LOGW("no room for the hotspot");
        return;
    }
    dxl_init(&lk);
    hs_floor_init(&fl, 3000);
    /* lent made, then the hooks into it set: once. After a task start
       that failed (below) the hooks stay set (the voc task reads each
       hook twice, check then call, so one is never taken back) and the
       voc task may be in rf_tap or the feed now: lent is not zeroed under
       it again (#107), only the task's start tried again */
    if (dv_call_tap != rf_tap) {
        memset(lent, 0, sizeof *lent);
        dvs_init(&lent->ds);
        hs_rf_ring_init(&lent->ring);
        hs_relay_init(&lent->relay);
        lent->air.feed.take = feed_take;
        lent->air.xc = air_xc;
        lent->air.xc_take = xc_take;
        lent->air.xc_give = vPortFree;
        hs_air_init(&lent->air);
        hs_xtap_init(&lent->xtap);
        hs_xair_init(&lent->air_xl);
        voc_tick_hook = xc_tick;
        dv_feed_hotspot = &lent->air.feed;
        hs_net_hooks = &net_hooks;
        dv_call_tap = rf_tap;
        LOGI("%u bytes lent", (unsigned)sizeof *lent);
    }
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

int hotspot_air_busy(void)
{
    return lent && lent->air.state != HSA_IDLE;
}

void hotspot_status(struct hs_status *s)
{
    struct settings st;

    if (task) {
        taskENTER_CRITICAL();
        *s = lent->shown;                /* the task started: lent */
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
    st.hs_ref[sizeof st.hs_ref - 1] = 0;
    format(s->ref, sizeof s->ref, "%s", st.hs_ref);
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

    if (argc >= 1 && (same_text(argv[0], "unlock") || same_text(argv[0], "lock"))) {
        int on = same_text(argv[0], "unlock");

        /* the bench lock (hotspot_tx.h): unlocked from the USB console
           only, never saved; "lock" from anywhere, and a transmission on
           the air ends at the next tick (hs_air_poll) */
        if (hotspot_tx_unlock(on, on && tx_guard_console_ok("unlock", remote_local()))) {
            say("hotspot RF TX: unlock refused (the USB console only)\n");
            return CMD_OK;
        }
        if (on)
            LOGW("hotspot RF TX unlocked from the console (NOT bench-checked)");
        say("hotspot RF TX %s\n", hotspot_tx_unlocked() ? "UNLOCKED (until restart)" : "locked");
        return CMD_OK;
    }
    if (argc >= 1 && same_text(argv[0], "p25send")) {
        /* a handheld's call to a P25 reflector: not shown to be right on a
           real one yet (hs_core.h hs_net_voice), so only for a bench test,
           never saved. Keys nothing: packets to the network */
        int on = argc >= 2 && same_text(argv[1], "on");

        if (on && !remote_local()) {
            say("hotspot p25send: refused (the USB console only)\n");
            return CMD_OK;
        }
        if (argc >= 2)
            hs_net_proven(HSN_P25, HS_TO_NET, on);
        say("RF -> P25 reflector: %s\n", hs_net_voice(HSN_P25, HS_TO_NET) < 0 ? "off (not proven)" :
            "ON for a test, NOT PROVEN (until restart)");
        return CMD_OK;
    }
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
    {
        char t[80];

        refl_from_text(s.host_from, s.refl_read, s.refl_n, s.refl_bad, t, sizeof t);
        say("host: %s\n", t);
    }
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
    if (lent) {
        const struct hs_relay *r = &lent->relay;
        const struct hs_air *a = &lent->air;

        say("RF -> net: RELAY %s; calls heard %lu, relayed %lu, refused %lu (last: %s), frames %lu; tap lost %lu\n",
            cfg.relay == 1 ? "on" : "off", (unsigned long)r->calls, (unsigned long)r->sent,
            (unsigned long)r->refused, r->why ? hs_why_text(r->why) : "-", (unsigned long)r->frames,
            (unsigned long)lent->ring.lost);
        say("net -> RF: RF TX %s, %s, %s; calls %lu, keyed %lu, refused %lu, frames %lu, underruns %lu; last: %s%s%s\n",
            cfg.rf_tx == 1 ? "on" : "off", hotspot_tx_unlocked() ? "UNLOCKED" : "locked",
            a->state == HSA_IDLE ? "idle" : a->state == HSA_ASKED ? "asked" : a->state == HSA_ON ? "ON THE AIR" : "ending",
            (unsigned long)a->calls, (unsigned long)a->keyed, (unsigned long)a->refused, (unsigned long)a->frames,
            (unsigned long)a->underruns, hs_air_why_text(a->why), a->why == HSA_ROUTE ? ": " : "",
            a->why == HSA_ROUTE ? hs_why_text(a->route_why) : "");
        say("XCODE %s: RF -> net %lu calls (%lu refused, %lu too slow), net -> RF %lu calls (%lu refused, "
            "%lu too slow); lent now %lu bytes\n", cfg.xcode == 1 ? "on" : "off",
            (unsigned long)lent->xtap.slot.calls, (unsigned long)lent->xtap.slot.refused,
            (unsigned long)lent->xtap.slot.slow, (unsigned long)a->xcoded, (unsigned long)a->xc_refused,
            (unsigned long)lent->air_xl.slow,
            (unsigned long)(lent->xtap.slot.lent + (a->xc_mem ? hs_xc_size(a->net_codec, a->codec) : 0)));
    } else {
        say("RF side: not started (MENU > DV GW opens it)\n");
    }
    return CMD_OK;
}
