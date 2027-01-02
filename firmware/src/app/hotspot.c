/* MENU > DV > DV GW: see hotspot.h.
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
 * Several networks at once (SETUP's NETWORKS, hs_nets.h): up to HS_LINK_N
 * links, a struct hs_run each; link 0 is SETUP's NET, and all there is
 * unless the operator asked for more. One call at a time over all of them
 * (hs_multi.h's floor): another network's call, or the handheld's, is
 * turned away while one is on, never kept, and nothing goes from one
 * network to another. RF MODE AUTO (hs_tune.h) moves the receiver through
 * the enabled modes between calls. docs/HOTSPOT_AUTO.md.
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
#include "net_audio.h"
#include "remote.h"
#include "settings.h"
#include "call_rx.h"
#include "chan_clear.h"
#include "gps.h"
#include "timeset.h"
#include "tz_clock.h"
#include "utc_clock.h"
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
#include "hs_multi.h"
#include "hs_nets.h"
#include "hs_pass.h"
#include "hs_tune.h"
#include "scanner_found.h"
#include "hs_relay.h"
#include "hs_air.h"
#include "hotspot_tx.h"
#include "radio.h"
#include "tx_guard.h"
#include "dv_call.h"
#include "dv_feed.h"
#include "hs_xcode.h"
#include "hs_fm.h"
#include "hs_fm_out.h"
#include "gen_tx.h"
#include "play_tx.h"
#include "duplex.h"
#include "txfreq.h"
#include "as_run.h"
#include "el_run.h"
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
    uint8_t link;                       /* which link's socket it came on */
    uint8_t n;
    uint8_t b[HS_NET_PKT_MAX];          /* the longest datagram of any network (YSFD) */
};

static TaskHandle_t task;
static QueueHandle_t rxq;
static volatile int link_on;            /* LINK */
static volatile int live;               /* LIVE's START: RELAY and RF TX on while LINK is, a bit each (HS_LIVE_*). Never saved */
static volatile int off_asked, off_done;
static int off_told;                    /* the task's: the networks told */
static volatile uint32_t rx_dropped;    /* datagrams the queue had no room for */

/* one link: its network, its socket (udp_peer.h's peer of its number),
 * its session (DExtra's here, the others' in hs_net.c) */
struct hs_run {
    uint8_t i;                          /* its number: 0 SETUP's NET */
    uint8_t net;                        /* hs_net.h: the network it is set to */
    uint8_t want;                       /* LINK on and everything it needs is set */
    uint8_t sock_open;
    uint8_t bad;                        /* hs_nets.h HSX_*: why a second or third is not run */
    struct dxl dx;
    /* the host and port the socket was opened for (a change: leave_net first) */
    char open_host[DEXTRA_HOST_MAX + 1];
    uint16_t open_port, local_port;
    uint32_t unlink_at, linked_at;
    const char *net_why;                /* hs_net_configure's: why LINK cannot go */
    struct nt_tx_ctx t;                 /* who we are there: a call going out */
    /* as shown (hs_status for link 0, hotspot_nets for all) */
    enum hs_link link, was;
    char ref[12], mod;
    char host[40];
    const char *why;
    uint32_t retry_s, ip, polls;
};

/* the task's own (static: not on its stack) */
static int posting;                     /* our call is on the call display */
static uint32_t alive_at, ended_at;
static uint8_t pending;                 /* call fields still to post (bits CALL_T_*) */
static uint32_t published_at;

/* what the page sees */

/* Network Terminal (nt.h): who we are, for its PTT and its packets */
static struct nt_ctx nt_x;              /* link 0's: Terminal talks to SETUP's NET */

/* The RF side (docs/HOTSPOT_FULL.md): the tap's ring and the relay (RF ->
 * network, hs_relay.h), the network -> RF path (hs_air.h). Lent from the
 * heap when the task starts (it never ends), so they cost nothing until
 * MENU > DV > DV GW first opens; the pointers the voc task reads are set once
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
    struct hs_fmo fmo;                  /* FM OUT: the voc task's */
    struct hs_run k[HS_LINK_N];
    /* several networks (hs_multi.h) */
    struct hs_links ls;
    struct hs_mfloor mf;
    struct hs_mrefused turned;          /* a network's call turned away, to its end */
    struct hotspot_nets nets, nets_shown;
    /* RF MODE AUTO */
    struct hs_tune tune;
    uint32_t act_ms;                    /* the last thing that kept the mode; the hang time runs from it */
    struct chan_listen ear;             /* is the channel clear (chan_clear.h) */
    struct {                            /* a network call for the handheld while its mode is tuned to, then (@chan)
                                           while the channel is not clear */
        int on, chan, link;
        uint32_t until;
        struct hs_air_call c;
    } wait;
};
static struct hs_lent *lent;
static struct hs_fm *volatile fm;       /* FM IN's: lent the first time it is on, never freed */
_Static_assert(HS_FM_N == HS_XC_N, "the FM frame is the transcoder's");
static volatile uint8_t fm_why = HFM_OFF;         /* HFM_*: the hotspot task's look (fm_look) */
static int several;                     /* more than one link runs: the floor is hs_multi.h's */
static int rf_link;                     /* the link the handheld's call goes to */
static struct hs_cfg cfg;               /* the settings as hs_core takes them (configure) */
static struct hs_air_me air_me;
static struct hs_floor fl;
static uint32_t rf_last_ms;             /* the last RF event */
static uint32_t rf_stream;              /* a stream ID a relayed call */
static uint32_t air_tick_ms;            /* the network -> RF path's clock, as the hooks see it */
static volatile uint32_t xtap_want;     /* the hotspot task's word for the tap (hs_xtap_want) */

static uint32_t now_ms(void);
static int keyed_now(void);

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

/* the voc task: an FM call's events (hs_fm.h), as any RF call's */
static int fm_put(void *arg, int type, int a, uint32_t src, uint32_t dst, const uint8_t *d, int n)
{
    (void)arg;
    rf_tap(type, a, src, dst, d, n);
    return 1;
}

/* the DSP's task: the receive audio, 16 kHz */
void hotspot_fm_sample(int16_t s)
{
    struct hs_fm *h = fm;

    if (h && fm_why == HFM_OK)
        hs_fm_sample(h, s);
}

/* the hotspot task, every pass: may an FM handheld be heard for the network?
 * The receive audio is asked for only then. @on 0: the hotspot goes off */
static void fm_look(int on)
{
    static uint8_t said = HFM_OFF, fed;
    struct duplex_tx d;
    struct hs_fm_in in;
    int why;

    memset(&in, 0, sizeof in);
    in.on = (cfg.rf_modes & HSM_BIT(HSM_FM)) != 0;
    in.link = on && cfg.on;
    if (in.on && in.link) {
        in.rf_auto = cfg.rf_auto;
        in.set_hz = air_me.rx_hz;
        in.fm = radio.mode == RADIO_FM;
        in.hz = radio.hz;
        if (radio_tx_freq(TXG_SRC_MIC, &in.tx_hz, &d) != TXF_OK)
            in.tx_hz = 0;
        in.tone_sql = radio_tone.mode == TONE_TSQL || radio_tone.mode == TONE_DTCS;
        in.voip = as_run_on() || el_run_on();
        in.keyed = keyed_now();
    }
    why = hs_fm_why(&in);
    if (why == HFM_OK && !fm) {
        struct hs_fm *h = heap_room(sizeof *h + 256) ? pvPortMalloc(sizeof *h) : 0;

        if (!h)
            return;                     /* tried again: nothing is heard till then */
        hs_fm_init(h);
        fm = h;
    }
    fm_why = (uint8_t)why;
    if (fed != (why == HFM_OK || why == HFM_KEYED)) {
        fed = !fed;
        radio_audio_use(RADIO_AUDIO_HSFM, fed);
    }
    if (said != why && why != HFM_KEYED) {
        LOGI("FM IN: %s", hs_fm_why_text(why));
        said = (uint8_t)why;
    }
    lent->nets.fm_why = (uint8_t)why;
    lent->nets.fm_state = fm ? fm->state : HFS_IDLE;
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
    if (fm)
        hs_fm_run(fm, fm_why == HFM_OK && !radio_tx.on && radio_want_tx <= 0, radio.squelch_open, now_ms(), fm_put, 0);
    if (lent)
        hs_xtap_tick(&lent->xtap, &xc_env, now_ms());
    if (lent && lent->air.mode == HSM_FM && lent->air.state == HSA_ON)
        hs_fmo_run(&lent->fmo, &lent->air, air_me.call, air_me.tot_s < HS_AIR_ASK_MAX_S ? air_me.tot_s : HS_AIR_ASK_MAX_S,
                   now_ms(), play_ahead_ms, radio_tx_audio_feed);
}

/* FM OUT: the transmitter's sound line is the ARM's while a call of ours is
 * asked for or on the air in FM, and only then (the hotspot task) */
static volatile uint8_t fm_line;

static void fm_line_back(void)
{
    if (!fm_line || lent->air.state != HSA_IDLE || (radio_tx.on && tx_guard_keyed_src() == TXG_SRC_HOTSPOT))
        return;
    tx_guard_set_hotspot_fm(0);
    fm_line = 0;
    if (gen_tx_state() == GEN_TX_IDLE)      /* a mode's own: it sets it and gives it back itself */
        radio_tx_audio_source(RADIO_TX_AUDIO_AUTO);
}

/* the voc task, through modes/dv_feed.h: the network's next frame */
static int feed_take(int codec, uint8_t *f)
{
    return lent ? hs_air_take(&lent->air, codec, f) : 0;
}

static int ask(int seconds, int src, uint32_t hz, int mode)
{
    if (seconds > 0 && mode == RADIO_FM) {      /* FM OUT: our sound, never the microphone (radio.c holds it to that) */
        if (gen_tx_state() != GEN_TX_IDLE || radio_tx_audio_source(RADIO_TX_AUDIO_ARM))
            return 0;
        fm_line = 1;
        tx_guard_set_hotspot_fm(cfg.fm_unlocked == 1);
    }
    return radio_tx_ask_at(seconds, src, hz, mode);     /* hs_air.c asks only with TXG_SRC_HOTSPOT */
}

static int ask_refused(void)
{
    return radio_tx_hotspot_why;
}

static const struct hs_air_ops air_ops = { ask, tx_guard_keyed_src, tx_guard_enabled, ask_refused };

static void radio_now(struct hs_air_radio *r)
{
    struct duplex_tx d;
    uint32_t tx_hz = 0;

    r->radio_mode = radio.mode;
    r->mode = r->radio_mode == RADIO_FM ? HSM_FM : hs_tune_hsm(r->radio_mode);
    r->hz = radio.hz;
    r->duplex = radio_tx_freq(TXG_SRC_HOTSPOT, &tx_hz, &d) != TXF_OK || tx_hz != r->hz;
    r->voip = as_run_on() || el_run_on();
    r->rf_busy = dv_call_active() || (lent && lent->relay.state != HSRL_IDLE);  /* M17 has its own */
    r->nt_talking = nt_talking();
    r->other_tx = (radio_tx.on && tx_guard_keyed_src() != TXG_SRC_HOTSPOT) || radio_want_tx > 0 ||
                  voc_bench_on;         /* the voc task benched: it would feed nothing (voc_cmd.h) */
    r->chan = lent ? chan_listen_state(&lent->ear, air_tick_ms, HS_CHAN_CLEAR_MS) : CHAN_L_UNKNOWN;
}

/* link @i's settings for the network -> RF path: its network, and in AUTO
 * the mode the handheld was last heard in */
static struct hs_cfg cfg_of(int i)
{
    struct hs_cfg c = cfg;

    c.net = lent->k[i].net;
    return c;
}

static void air_ask(int link, const struct hs_air_call *c)
{
    struct hs_air_radio r;
    struct hs_cfg k = cfg_of(link);
    int why;

    radio_now(&r);
    why = hs_air_begin(&lent->air, &k, &r, &air_me, &fl, c, &air_ops, air_tick_ms);
    if (why == HSA_OK)
        LOGW("network call on the air (TXG_SRC_HOTSPOT asked, %d s at most)", air_me.tot_s);
    else if (cfg.rf_tx == 1)
        LOGI("network call not on the air: %s", why == HSA_BUSY ? hs_air_why_text(why)
             : hs_air_said(&lent->air, tx_guard_why_text(lent->air.sub)));
}

/* 1: nothing but the channel, not clear yet, is in the way of @link's call.
 * Its own function: the two copies are off the stack again before air_ask
 * makes its own */
static int __attribute__((noinline)) chan_only(int link)
{
    struct hs_air_radio r;
    struct hs_cfg k = cfg_of(link);
    struct hs_route to = hs_route_net(&k);

    radio_now(&r);
    return r.chan != CHAN_L_FREE && to.why == HSW_OK && tx_guard_enabled() && air_me.rx_hz && r.hz == air_me.rx_hz &&
           r.mode == to.to_mode && !r.rf_busy && !r.nt_talking && !r.other_tx && !hs_air_busy(&lent->air);
}

/* the radio is where the call goes: asked for now, or once the channel is
 * clear, HS_CHAN_WAIT_MS at most, the words until then not sent. Only the
 * channel is waited for: whatever else is in the way refuses at once */
static void air_try(int link, const struct hs_air_call *c)
{
    if (chan_only(link)) {
        lent->wait.on = lent->wait.chan = 1;
        lent->wait.link = link;
        lent->wait.until = air_tick_ms + HS_CHAN_WAIT_MS;
        lent->wait.c = *c;
        return;
    }
    air_ask(link, c);
}

/* a network call (DExtra's stream or hs_net's) on @link: to the air too, if
 * it may. In AUTO the receiver may be in another mode: when nothing else is
 * in the way it goes to the handheld's first (receiving; hs_tune.h asks for
 * nothing while anything keys), and only once it is there hs_air asks */
static void air_begin(int link, const char *call, const char *sfx, uint32_t src, uint32_t dst, int priv)
{
    struct hs_air_radio r;
    struct hs_air_call c;
    struct hs_cfg k;

    if (!lent)
        return;
    memset(&c, 0, sizeof c);
    format(c.call, sizeof c.call, "%s", call ? call : "");
    format(c.sfx, sizeof c.sfx, "%s", sfx ? sfx : "");
    c.src = src;
    c.dst = dst;
    c.priv = (uint8_t)(priv == 1);
    lent->wait.on = 0;
    k = cfg_of(link);
    radio_now(&r);
    if (hs_tune_owned(&lent->tune) && hs_route_net(&k).why == HSW_OK && tx_guard_enabled() && air_me.rx_hz &&
        r.hz == air_me.rx_hz && !(air_me.lacks & HSM_BIT(k.rf_tx_mode)) && !r.rf_busy && !r.nt_talking && !r.other_tx && !hs_air_busy(&lent->air) &&
        !hs_tune_go(&lent->tune, k.rf_tx_mode, air_tick_ms)) {
        lent->wait.on = 1;
        lent->wait.chan = 0;
        lent->wait.link = link;
        lent->wait.until = air_tick_ms + HS_TUNE_WAIT_MS;
        lent->wait.c = c;
        return;
    }
    air_try(link, &c);
}

/* every tick: the call waiting for its mode, or for a clear channel */
static void air_wait(uint32_t now)
{
    struct hs_air_call c = lent->wait.c;
    int go;

    if (!lent->wait.on)
        return;
    if (lent->wait.chan) {
        struct hs_air_radio r;

        radio_now(&r);
        if (r.chan != CHAN_L_FREE && !r.rf_busy && (int32_t)(now - lent->wait.until) < 0)
            return;
        lent->wait.on = 0;
        air_ask(lent->wait.link, &c);   /* clear; or the handheld talks, or never clear: refused, and why */
        return;
    }
    go = hs_tune_go(&lent->tune, cfg.rf_tx_mode, now);
    if (!go && (int32_t)(now - lent->wait.until) < 0)
        return;
    lent->wait.on = 0;
    if (go > 0)
        air_try(lent->wait.link, &c);
    else
        LOGI("network call not on the air: the radio did not get to %s", hs_mode_name(cfg.rf_tx_mode));
}

/* the network's call is over: a key-up still waiting never comes */
static void wait_off(void)
{
    if (lent->wait.on && lent->wait.chan) {
        hs_air_not_clear(&lent->air);
        LOGI("network call not on the air: %s", hs_air_why_text(HSA_CHANNEL));
    }
    lent->wait.on = 0;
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
    if (!lent)
        return;
    wait_off();                         /* over before its mode was reached or the channel clear: never sent later */
    hs_air_end(&lent->air);
}

/* the call was found to be encrypted (hs_net.h) */
static void air_cut(void)
{
    if (!lent)
        return;
    lent->wait.on = 0;
    hs_air_cut(&lent->air);
}

static void air_over(void)
{
    if (lent)
        wait_off();
}

static void net_begin(const char *call, uint32_t src, uint32_t dst, int priv)
{
    air_begin(hs_net_call_link(), call, "", src, dst, priv);
}

/* a call wants to begin on @link (hs_net.h): one network, always; several,
 * the floor's word (hs_multi.h) */
static int net_may(int link, uint32_t stream, uint32_t now)
{
    uint32_t was;

    if (!several)
        return 1;
    was = lent->mf.refused;
    if (hs_mfloor_net(&lent->mf, &lent->turned, link, stream, now))
        return 1;
    if (lent->mf.refused != was)
        LOGI("NET%d's call turned away: another call has the channel", link + 1);
    return 0;
}

static void net_refused_end(int link)
{
    hs_mrefused_end(&lent->turned, link);
}

static const struct hs_net_hooks net_hooks = { net_begin, air_frame, air_end, net_may, net_refused_end, air_over, air_cut };

static void nt_send(void *arg, const uint8_t *p, int n);

/* the network's call on @link is still on, with a voice (one found to be
 * encrypted lets the channel go) */
static int net_on(int link)
{
    if (link >= 0 && lent->k[link].net == HSN_DEXTRA)
        return lent->ds.active;
    return hs_net_call_voice(link);
}

/* several networks: who has the channel, from what is really going on */
static void floor_tick(uint32_t now)
{
    int link, who = hs_mfloor_owner(&lent->mf, now, &link);

    if (who == HS_MF_NET) {
        if (net_on(link))
            hs_mfloor_frame(&lent->mf, who, link, now);
        else
            hs_mfloor_end(&lent->mf, who, link, now);
    } else if (who == HS_MF_RF) {
        if (lent->relay.state == HSRL_SENDING)
            hs_mfloor_frame(&lent->mf, who, -1, now);
        else
            hs_mfloor_end(&lent->mf, who, -1, now);
    }
}

/* the handheld's DMR talk group as the router takes it; a private call
 * only to the network whose own talk group that ID is (its parrot) */
static uint32_t rf_tg(const struct hs_rf_call *c)
{
    if (c->mode != HSM_DMR)
        return 0;
    if (c->group)
        return c->dst;
    for (int i = 0; i < HS_LINK_N; i++)
        if (lent->ls.l[i].net == HSN_DMR && lent->ls.l[i].tg && lent->ls.l[i].tg == c->dst)
            return c->dst;
    return 0;
}

/* the first voice frame of the handheld's call: which network it goes to
 * (*@k that link's settings; 0 none takes it), and the channel free for it */
static int rf_route(uint32_t now, struct hs_cfg *k)
{
    struct hs_mroute m;
    const struct hs_rf_call *c = &lent->relay.c;

    hs_multi_route(&lent->ls, c->mode, rf_tg(c), cfg.xcode, &m);
    *k = cfg;
    lent->nets.heard_mode = c->mode;
    lent->nets.how = m.how;
    lent->nets.to_link = m.link;
    lent->nets.claimed = m.claimed;
    if (m.link < 0) {
        k->net = HSN_OFF;
        if (m.claimed >= 0)
            LOGI("RF call to a talk group of NET%d, which is not linked: sent nowhere", m.claimed + 1);
        return 0;
    }
    rf_link = m.link;
    k->net = m.to_net;
    if (!hs_mfloor_can(&lent->mf, HS_MF_RF, -1, now)) {
        lent->mf.refused++;
        hs_relay_refuse(&lent->relay, HSW_FLOOR);
    }
    return 1;
}

/* the tap's word for the transcoder (hs_xcode.h), none for a call the relay
 * would refuse. Which codec: the network a call in the mode the radio is in
 * goes to (the talk group only chooses between DMR networks) */
static uint32_t tap_want(uint32_t now)
{
    struct hs_mroute m;
    struct hs_cfg k = cfg;
    uint32_t w;
    int i = 0, linked = lent->k[0].link == HS_LINKED;

    if (several) {
        hs_multi_route(&lent->ls, radio.mode == RADIO_FM ? HSM_FM : hs_tune_hsm(radio.mode), 0, 1, &m);
        linked = m.link >= 0;
        i = linked ? m.link : 0;
        k.net = m.to_net;
    }
    w = hs_relay_xc_want(hs_xtap_want(&k, linked && !nt_talking()), &lent->k[i].t, &fl, now);
    if (several && !hs_mfloor_can(&lent->mf, HS_MF_RF, -1, now))
        w &= ~0xFFFFu;
    return w;
}

/* an event of the handheld's call */
static void rf_event(const struct hs_rf_ev *e, uint32_t now)
{
    struct hs_relay *y = &lent->relay;
    struct hs_cfg k = cfg;
    int was = y->state, linked;

    if (e->type == HSE_BEGIN) {
        rf_stream = rf_stream * 1103515245u + 12345u + now;
        if (e->a != HS_CALL_FM)
            hs_tune_heard(&lent->tune, hs_mode_of_call(e->a), now);
    } else if (e->type == HSE_END) {
        hs_tune_over(&lent->tune, now);
    }
    linked = lent->k[rf_link].link == HS_LINKED;
    if (!several) {
        rf_link = 0;
        linked = lent->k[0].link == HS_LINKED;
    } else if (e->type == HSE_FRAME && was == HSRL_HEARD) {
        linked = rf_route(now, &k);
    }
    if (hs_relay_event(y, e, &k, linked && !nt_talking(), &fl, now, &lent->k[rf_link].t, rf_stream | 1, nt_send,
                       (void *)(intptr_t)rf_link))
        tx_guard_auto_reply(TXG_SRC_HOTSPOT);   /* a call heard on RF: the hotspot's tries start again */
    if (was == HSRL_HEARD && e->type == HSE_FRAME) {
        lent->nets.heard_mode = y->c.mode;
        lent->nets.why = y->why;
        if (!several) {
            lent->nets.to_link = 0;
            lent->nets.claimed = -1;
            lent->nets.how = (uint8_t)(y->state == HSRL_SENDING ? hs_how_between(y->c.mode, y->to_mode) : HSR_NONE);
        }
        if (y->state != HSRL_SENDING)
            lent->nets.how = HSR_NONE;
    }
    if (e->type == HSE_IDS && was != HSRL_REFUSED && y->state == HSRL_REFUSED && y->why == HSW_PRIV) {
        lent->nets.heard_mode = y->c.mode;      /* encrypted: no frame of it comes, said now */
        lent->nets.why = HSW_PRIV;
        lent->nets.to_link = lent->nets.claimed = -1;
        lent->nets.how = HSR_NONE;
    }
    if (was == HSRL_HEARD && y->state == HSRL_SENDING) {
        if (several)
            hs_mfloor_take(&lent->mf, HS_MF_RF, -1, now);
        LOGI("RF %s call relayed to %s%s", hs_mode_name(y->c.mode), hs_net_name(lent->k[rf_link].net),
             y->xcoded ? ", converted" : "");
    } else if (was == HSRL_HEARD && y->state == HSRL_REFUSED && cfg.relay == 1) {
        LOGI("RF %s call not relayed: %s", hs_mode_name(y->c.mode), hs_why_text(y->why));
    }
    if (y->state == HSRL_REFUSED)
        lent->xtap.stop_id = hs_relay_tap_stop(y);      /* its transcoder stops */
}

/* ------------------------------------------------------------ RF MODE AUTO */

/* keyed, or about to be: whatever keys (the operator's PTT, FT8, us) */
static int keyed_now(void)
{
    return radio_tx.on || radio_want_tx > 0 || tx_guard_keyed_src() >= 0 || radio_ptt_held();
}

/* hs_tune.h's request: refused if anybody asked since @seq, or while
 * anything keys. Only a frequency and a mode: radio_request */
static int tune_ask(uint32_t hz, int mode, unsigned seq, unsigned *now_seq)
{
    int ok = 0;

    taskENTER_CRITICAL();
    if (radio_want_seq == seq && !keyed_now()) {
        radio_request(hz, mode);
        *now_seq = radio_want_seq;
        ok = 1;
    }
    taskEXIT_CRITICAL();
    return ok;
}

static const struct hs_tune_ops tune_ops = { radio_mode_ok, tune_ask };

/* every tick; @on: AUTO is asked for and the hotspot runs */
static void tune_tick(uint32_t now, int on)
{
    struct hs_tune *t = &lent->tune;
    struct tx_guard_cp_ch ch;
    struct hs_tune_in in;
    int was = t->state;

    if (!on && was == HST_OFF)
        return;                         /* FIXED: nothing here touches the radio */
    memset(&in, 0, sizeof in);
    in.on = on;
    in.modes = cfg.rf_modes;
    in.freq = air_me.rx_hz;
    in.seq = radio_want_seq;            /* before the state it leads to */
    __asm__ volatile("" ::: "memory");
    in.hz = radio.hz;
    in.mode = radio.mode;
    in.rx = radio.rx && radio.hz;
    in.channel = tx_guard_cp_on(&ch) || !tx_guard_cp_vfo();
    in.keyed = keyed_now();
    in.syncs = scanner_found_count(in.mode);
    if (hs_auto_held(&t->a) && lent->relay.state == HSRL_IDLE && !dv_call_active())
        hs_tune_over(t, now);           /* a call lost with no end */
    in.busy = in.keyed || dv_call_active() || lent->relay.state != HSRL_IDLE || lent->ds.active || hs_net_active() ||
              hs_air_busy(&lent->air) || lent->wait.on || nt_talking() || voc_bench_on;
    if (in.busy)
        lent->act_ms = now;
    else if (now - lent->act_ms < fl.hang_ms || hs_floor_owner(&fl, now) != HS_SIDE_NONE ||
             (several && hs_mfloor_owner(&lent->mf, now, 0) != HS_MF_NONE))
        in.busy = 1;                    /* the hang time: a reply comes in the same mode */
    hs_tune_poll(t, &in, &tune_ops, now);
    if (t->state != was)
        LOGI("RF MODE AUTO: %s", hs_tune_text(t->state));
}

/* every tick: the RF events to the relay, the transmitter's state */
static void rf_side(uint32_t now)
{
    struct hs_rf_ev e;
    struct hs_air_radio r;
    struct hs_relay *y = &lent->relay;

    air_tick_ms = now;
    chan_clear_step(&lent->ear, now, dv_call_active());
    if (several)
        floor_tick(now);
    /* as FM IN (hs_fm.h): a call heard on another frequency stays there */
    cfg.off_freq = air_me.rx_hz && radio.hz != air_me.rx_hz;
    xtap_want = tap_want(now);
    while (hs_rf_get(&lent->ring, &e)) {
        rf_last_ms = now;
        rf_event(&e, now);
    }
    if (hs_relay_tick(y, &fl, now, dv_call_active(), nt_send, (void *)(intptr_t)rf_link)) {
        rf_stream = rf_stream * 1103515245u + 12345u + now;     /* what may still come of it: another stream */
        LOGI("RF call: no voice for %d s, ended on the network", HS_FLOOR_LOST_MS / 1000);
    }
    if (y->state == HSRL_SENDING && lent->k[rf_link].link != HS_LINKED) {
        LOGI("RF call: the link was lost, no more of it is sent");
        hs_relay_lost(y, &fl, now, nt_send, (void *)(intptr_t)rf_link);
    }
    if ((y->state == HSRL_HEARD || y->state == HSRL_REFUSED) && now - rf_last_ms >= HS_FLOOR_LOST_MS &&
        !dv_call_active())
        y->state = HSRL_IDLE;           /* lost with no end: the channel is not busy with it */
    if (several)
        floor_tick(now);
    air_wait(now);
    radio_now(&r);
    hs_air_poll(&lent->air, &cfg, &r, &air_me, &fl, &air_ops, now);
    fm_line_back();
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
    lent->nets_shown = lent->nets;
    taskEXIT_CRITICAL();
}

/* the Wi-Fi task: a datagram from link @link's reflector */
static void rx_link(int link, const uint8_t *p, int n)
{
    struct rx_pkt *k = &lent->rx;       /* the socket is the task's: lent is there */

    if (n <= 0 || n > (int)sizeof k->b) {
        rx_dropped++;
        return;
    }
    k->link = (uint8_t)link;
    k->n = (uint8_t)n;
    memcpy(k->b, p, (unsigned)n);
    if (xQueueSend(rxq, k, 0) != pdTRUE)
        rx_dropped++;
}

static void rx_in(const uint8_t *p, int n) { rx_link(0, p, n); }
static void rx_in1(const uint8_t *p, int n) { rx_link(1, p, n); }
static void rx_in2(const uint8_t *p, int n) { rx_link(2, p, n); }
static const udp_peer_rx_fn rx_of[HS_LINK_N] = { rx_in, rx_in1, rx_in2 };

/* ------------------------------------------------------------ the call display */

static void post_mode(int type)
{
    uint8_t m = CALL_DSTAR;

    call_rx_post(type | CALL_POST_NET, &m, 1);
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
        if (!call_rx_post(CI_TEXT | CALL_POST_NET, p, 2 + n))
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
        utc_clock_local(c->clock, sizeof c->clock);
        utc_clock_utc(c->utc, sizeof c->utc);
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

/* the link that is DExtra's (hs_nets.h: at most one), else 0 */
static int ds_link(void)
{
    for (int i = 0; i < HS_LINK_N; i++)
        if (lent->k[i].net == HSN_DEXTRA)
            return i;
    return 0;
}

/* the D-STAR call on goes away with its link: also what is on the air of
 * it, and a key-up that waits for the radio's mode */
static void ds_cut(uint32_t now, const char *how)
{
    finish(now, how);
    if (!lent->ds.active)
        return;
    dvs_drop(&lent->ds, now);
    air_end();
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
            air_begin(ds_link(), lent->ds.call.my, lent->ds.call.sfx, 0, 0, 0);    /* to the air too, if it may (hs_air.h) */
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

static void datagram(const struct rx_pkt *p, uint32_t now)
{
    struct hs_run *k = &lent->k[p->link < HS_LINK_N ? p->link : 0];
    struct dsvt v;
    enum dextra_kind kind;

    if (k->net != HSN_DEXTRA) {
        hs_net_select(k->i);
        hs_net_datagram(p->b, p->n, now);
        return;
    }
    kind = dextra_parse(p->b, p->n, k->dx.call8, k->dx.mod, &v);
    if (k->dx.state != DXL_LINKED && k->dx.state != DXL_LINKING && kind != DX_UNLINKED)
        return;                         /* not linked: nothing of the reflector's is played */
    dxl_heard(&k->dx, now, kind);
    if (kind != DX_HEADER && kind != DX_VOICE)
        return;
    /* several networks: a new call of this one's only when the channel is
       free (dvstream.h itself takes one stream at a time) */
    if (!lent->ds.active && !(lent->ds.was && lent->ds.was_id == v.id) && !net_may(k->i, v.id, now))
        return;
    if (kind == DX_HEADER)
        dvs_header(&lent->ds, now, v.id, v.hdr);
    else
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

static enum hs_link link_state(const struct hs_run *k, const struct udp_peer_info *u)
{
    if (!lent->work.wifi_on || !lent->work.my_ip || u->state == UDPP_NO_NET)
        return HS_NO_WIFI;
    if (u->state == UDPP_RESOLVING || (u->state == UDPP_CLOSED && k->dx.want))
        return HS_RESOLVING;
    if (u->state == UDPP_NO_ADDRESS)
        return u->no_socket ? HS_WAITING : HS_NO_ADDRESS;
    if (k->net != HSN_DEXTRA) {
        const char *why;
        uint32_t at;

        switch (hs_net_link(&why, &at)) {
        case 2: return HS_LINKED;
        case 3: return HS_WAITING;
        default: return HS_LINKING;
        }
    }
    switch (k->dx.state) {
    case DXL_LINKING: return HS_LINKING;
    case DXL_LINKED: return HS_LINKED;
    case DXL_WAITING: return HS_WAITING;
    default: return HS_RESOLVING;
    }
}

/* who we are on link @k's network (nt_tx.h): our call and IDs, where a
 * talk goes; and for link 0 Network Terminal's view of it (nt.h). @call ""
 * when not valid. */
static void nt_settings(struct hs_run *k, const struct settings *s, const char *call)
{
    struct nt_tx_ctx *t = &k->t;

    memset(t, 0, sizeof *t);
    format(t->call, sizeof t->call, "%s", call);
    memcpy(t->ref, s->hs_ref, sizeof t->ref - 1);
    t->mod = s->hs_mod >= 'A' && s->hs_mod <= 'Z' ? (char)s->hs_mod : 'A';
    t->src = s->dmr_id;
    t->dst = settings_hsx_tg_id(s);
    t->priv = settings_hsx_tg_private(s);       /* a parrot that takes a private call */
    if (s->hsx_net == HSN_M17 && t->dst == HS_PARROT_TG)
        format(t->dst_call, sizeof t->dst_call, "#PARROT");     /* an M17 reflector's own */
    t->rptr = hs_dmr_hotspot_id(s->dmr_id, s->hsx_essid <= 99 ? s->hsx_essid : 0);     /* as hs_net's login */
    t->slot = s->hsx_slot == 1 ? 1 : 2;
    t->cc = s->hsx_cc >= 1 && s->hsx_cc <= 15 ? s->hsx_cc : 1;
    t->net = k->net;
    if (k->i)
        return;
    memset(&nt_x, 0, sizeof nt_x);
    format(nt_x.call, sizeof nt_x.call, "%s", call);
    nt_x.dmr_id = s->dmr_id;
    nt_x.tg = settings_hsx_tg_id(s);
}

/* a packet to link @arg's network */
static void nt_send(void *arg, const uint8_t *p, int n)
{
    if (!udp_peer_send_n((int)(intptr_t)arg, p, n))
        LOGW("a Terminal packet not queued");
}

/* the settings and LINK into the link and the socket */
static void leave_net(struct hs_run *k, int to, uint32_t now);

/* where the host came from (refl_list.h), for the page's copy: link 0's */
static void host_from(const struct hs_run *k, int from, int n, int bad)
{
    if (k->i)
        return;
    lent->work.host_from = (uint8_t)from;
    lent->work.refl_read = hs_card_refl(0, 0) ? REFL_READ_OK : hs_card_refl_big() ? REFL_READ_BIG : REFL_READ_NONE;
    lent->work.refl_n = (uint16_t)n;
    lent->work.refl_bad = (uint16_t)bad;
}

/* one line as the socket opens: the host, its port and where it came from */
static void log_from(const struct hs_run *k, const char *host, uint16_t port)
{
    char t[80];

    if (k->i) {
        LOGI("NET%d: host %s port %u", k->i + 1, host, (unsigned)port);
        return;
    }
    refl_from_text(lent->work.host_from, lent->work.refl_read, lent->work.refl_n, lent->work.refl_bad, t,
                   sizeof t);
    LOGI("host %s port %u: %s", host, (unsigned)port, t);
}

/* link @k's socket to @host (@ip when it is an address) */
static void open_socket(struct hs_run *k, const char *host, uint32_t ip, uint16_t port)
{
    if (!k->sock_open) {
        log_from(k, host, port);
        k->local_port = port;           /* as the peer's; another link's own already: any */
        for (int j = 0; j < HS_LINK_N; j++)
            if (j != k->i && lent->k[j].sock_open && lent->k[j].local_port == port)
                k->local_port = 0;
    }
    if (!udp_peer_open_n(k->i, ip ? "" : host, ip, port, k->local_port, rx_of[k->i])) {
        k->link = HS_WAITING;
        k->why = "no memory for another network";
        k->want = 0;
        return;
    }
    format(k->open_host, sizeof k->open_host, "%s", host);
    k->open_port = port;
    k->sock_open = 1;
    k->unlink_at = 0;
}

/* the unlink (the session's step sent it) out first, then the socket closed */
static void close_after_unlink(struct hs_run *k, uint32_t now)
{
    if (!k->unlink_at)
        k->unlink_at = now | 1;
    if (udp_peer_idle_n(k->i) || now - k->unlink_at > UNLINK_MS) {
        udp_peer_close_n(k->i);
        k->sock_open = 0;
        k->unlink_at = 0;
        LOGI("unlinked; socket closed");
    }
}

/* link @k as @s has it (link 0 the radio's settings, the others those with
 * their line's in place: hs_nets_settings); @call our call, "" not valid */
static void configure_link(struct hs_run *k, struct settings *s, const char *call, const char *call8, uint32_t now)
{
    char ref[DEXTRA_REF_LEN + 1], host[DEXTRA_HOST_MAX + 1];
    uint32_t ip = 0;
    int ok_call = call[0] != 0, ok_ref, want, from, list_n, list_bad, net = hs_net_of(s), is_xlx = 0;
    uint16_t lport;
    const char *list;
    char mod;

    s->hs_ref[sizeof s->hs_ref - 1] = 0;
    s->hs_host[sizeof s->hs_host - 1] = 0;
    ok_ref = !dextra_dstar_ref(s->hs_ref, ref, &is_xlx);
    mod = s->hs_mod >= 'A' && s->hs_mod <= 'Z' ? (char)s->hs_mod : 'A';
    /* DExtra's host: HOST as typed; else the REFL in the card's list
       (REFLECT.CSV, refl_list.h); else its old xreflector.net name (none
       of those resolve now, seen 2026-12-23: kept as the last resort).
       An XLX reflector has no xreflector.net name: its host must come from
       HOST or REFLECT.CSV (XLX runs the DExtra protocol, so the link is the
       same DExtra link from here on). */
    list = hs_card_refl(&list_n, &list_bad);
    from = refl_pick(list, HSN_DEXTRA, s->hs_host, ok_ref ? ref : "", host, sizeof host, &lport);
    if (from == REFL_NONE && ok_ref && !is_xlx) {
        dextra_ref_host(ref, host, sizeof host);
        from = REFL_OLD;
    }
    if (!lport)
        lport = DEXTRA_PORT;
    if (!dextra_ipv4(host, &ip))
        ip = 0;
    if (net != k->net && k->sock_open)
        leave_net(k, net, now);
    k->net = (uint8_t)net;
    k->bad = 0;
    nt_settings(k, s, call);
    if (net != HSN_DEXTRA) {
        /* DMR / YSF / M17 (hs_net.h): the host is SET's hotspot server */
        uint16_t port;
        const char *why;
        uint32_t at;

        s->hsx_host[sizeof s->hsx_host - 1] = 0;
        /* SERVER as typed; a bare name ("M17-M17") from the card's list */
        from = refl_pick(list, net, s->hsx_host, "", host, sizeof host, &lport);
        if (!dextra_ipv4(host, &ip))
            ip = 0;
        port = s->hsx_port ? s->hsx_port : lport ? lport : hs_net_port(net);
        want = link_on && ok_call && host[0] && !off_asked;
        /* a bare name before the list is read: no link to it yet */
        if (!hs_card_done() && s->hsx_host[0] && !strchr(s->hsx_host, '.'))
            want = 0;
        host_from(k, from, list_n, list_bad);
        if (k->sock_open && (strcmp(host, k->open_host) || port != k->open_port))
            leave_net(k, net, now);
        dxl_want(&k->dx, 0, "", mod);
        hs_net_configure(net, s, call, want, &k->net_why);
        want = want && !k->net_why[0];
        k->want = (uint8_t)want;
        k->ref[0] = 0;
        hs_net_where(k->ref, sizeof k->ref);
        k->mod = ' ';
        format(k->host, sizeof k->host, "%s", host);
        if (want)
            open_socket(k, host, ip, port);
        else if (k->sock_open && !hs_net_link(&why, &at))
            close_after_unlink(k, now);
        if (!link_on)
            k->link = HS_OFF;
        else if (!ok_call)
            k->link = HS_NO_CALL;
        else if (!host[0] || k->net_why[0])
            k->link = HS_NO_REF;
        return;
    }
    want = link_on && ok_call && ok_ref && !off_asked;
    /* the REFL's host from the list: not before the list is read (else
       the old name would be tried first) */
    if (!hs_card_done() && !s->hs_host[0])
        want = 0;
    k->want = (uint8_t)want;
    host_from(k, from, list_n, list_bad);
    hs_net_configure(HSN_DEXTRA, s, "", 0, &k->net_why);     /* the others let go */
    format(k->ref, sizeof k->ref, "%s", s->hs_ref);
    if (k->mod != mod && lent->ds.active)
        ds_cut(now, "cut off (another module)");        /* (its socket stays) */
    k->mod = mod;
    format(k->host, sizeof k->host, "%s", host);
    if (k->sock_open && (strcmp(host, k->open_host) || k->open_port != lport))
        leave_net(k, HSN_DEXTRA, now);
    dxl_want(&k->dx, want, ok_call ? call8 : "", mod);
    if (want)
        open_socket(k, host, ip, lport);
    else if (k->sock_open && k->dx.state == DXL_OFF)
        close_after_unlink(k, now);
    if (!link_on)
        k->link = HS_OFF;
    else if (!ok_call)
        k->link = HS_NO_CALL;
    else if (!ok_ref)
        k->link = HS_NO_REF;
}

/* a second or third link not asked for any more, or not possible (@bad) */
static void drop_link(struct hs_run *k, int bad, uint32_t now)
{
    const char *why;

    if (k->sock_open)
        leave_net(k, HSN_OFF, now);
    if (k->net != HSN_OFF)
        hs_net_configure(HSN_OFF, 0, "", 0, &why);
    dxl_want(&k->dx, 0, "", 'A');
    k->net = HSN_OFF;
    k->want = 0;
    k->link = HS_OFF;
    k->ref[0] = k->host[0] = 0;
    if (bad && bad != k->bad)
        LOGW("NET%d not linked: %s", k->i + 1, hs_xnet_why(bad));
    k->bad = (uint8_t)bad;
}

static void configure(uint32_t now)
{
    struct settings s;
    struct hs_links ls;
    char call[STATION_CALL_MAX + 1], call8[DEXTRA_CALL_LEN + 1];
    uint8_t bad[HS_LINK_N];
    int count, run, now_on;

    settings_get(&s);
    s.ft8_call[sizeof s.ft8_call - 1] = 0;
    if (station_call(s.ft8_call, call, sizeof call) || dextra_call8(call, call8))
        call[0] = call8[0] = 0;
    /* the RF side's settings (hs_set.h: the SETUP page's RF bytes) */
    hs_set_cfg(&s, link_on, hotspot_tx_unlocked(), &cfg);
    taskENTER_CRITICAL();               /* (START turns TERM off and then this on, in another task) */
    if (nt_is_on())
        live = 0;                       /* TERM: the PTT talks to the network, nothing of it on the air */
    taskEXIT_CRITICAL();
    now_on = hotspot_live_on();
    if (now_on & HS_LIVE_RELAY)
        cfg.relay = 1;
    if (now_on & HS_LIVE_RF_TX)
        cfg.rf_tx = 1;
    cfg.fm_unlocked = hotspot_fm_unlocked();
    if (cfg.rf_auto)                    /* the handheld is called in the mode it was heard in */
        cfg.rf_tx_mode = (uint8_t)hs_tune_tx_mode(&lent->tune, cfg.rf_tx_mode);
    format(air_me.call, sizeof air_me.call, "%s", call);
    air_me.cc = s.hsx_cc >= 1 && s.hsx_cc <= 15 ? s.hsx_cc : 1;
    air_me.rx_hz = s.hsx_rx_hz;
    air_me.tot_s = hs_set_tot_s(&s);
    air_me.lacks = (uint8_t)(hs_air_lacks(s.my_call, s.dmr_id, s.nxdn_id, s.p25_id) | (call[0] ? 0 : HSM_BIT(HSM_FM)));
    fl.hang_ms = lent->mf.hang_ms = hs_set_hang_ms(&s);
    /* the networks (hs_nets.h): one, unless SETUP's NETWORKS says more */
    count = hs_nets_count(&s);
    run = hs_nets_links(&s, hs_card_nets(), count, &ls, bad);
    several = run > 1;
    for (int i = 0; i < HS_LINK_N; i++) {
        struct hs_run *k = &lent->k[i];

        hs_net_select(i);
        if (i && ls.l[i].net == HSN_OFF) {
            drop_link(k, i < count && hs_card_done() ? bad[i] : 0, now);
            continue;
        }
        if (i) {
            settings_get(&s);
            hs_nets_settings(&s, &hs_card_nets()[i]);
        }
        configure_link(k, &s, call, call8, now);
        ls.l[i].linked = k->link == HS_LINKED;
    }
    memset(&s, 0, sizeof s);            /* no copy of the password left on the stack */
    lent->ls = ls;
    lent->work.link_on = link_on;
    lent->nets.count = (uint8_t)count;
    lent->nets.rf_auto = cfg.rf_auto;
}

/* SETUP's NET, or the reflector's host or port, changes while the socket is
 * open (to == the link's net: the same network, another reflector): the old
 * unlink (twice: UDP may lose one) out to the old reflector, then the socket
 * closed; configure_link() opens it again for the new network. It used to
 * close (or move to the new host) first: "a packet not queued", the old
 * reflector kept the link until its own time-out (seen on the radio
 * 2026-12-23). The link is the one selected (hs_net_select). */
static void leave_net(struct hs_run *k, int to, uint32_t now)
{
    uint8_t out[DEXTRA_LINK_LEN];
    const uint8_t *p = out;
    int n;

    if (k->net == HSN_DEXTRA) {
        n = dxl_unlink_now(&k->dx, out);
    } else {
        n = hs_net_leave(to, 1, lent->out_pkt);
        p = lent->out_pkt;
    }
    if (n > 0) {
        udp_peer_send_n(k->i, p, n);
        udp_peer_send_n(k->i, p, n);
        for (uint32_t t0 = now_ms(); !udp_peer_idle_n(k->i) && now_ms() - t0 < UNLINK_MS;)
            vTaskDelay(pdMS_TO_TICKS(10));
        LOGI("unlinked from the old reflector (NET or host changed)");
    }
    udp_peer_close_n(k->i);
    k->sock_open = 0;
    k->unlink_at = 0;
    if (k->net == HSN_DEXTRA && lent->ds.active) {
        ds_cut(now, "cut off (NET or host changed)");
    }
}

/* switching off or restarting: the unlink, twice (UDP may lose one), out,
 * the socket closed, the call ended */
static void switch_off(uint32_t now)
{
    uint8_t out[DEXTRA_LINK_LEN];
    int sent = 0;

    for (int i = 0; i < HS_LINK_N; i++) {
        struct hs_run *k = &lent->k[i];
        const uint8_t *p = out;
        int n;

        hs_net_select(i);
        if (k->net == HSN_DEXTRA) {
            n = dxl_unlink_now(&k->dx, out);
        } else {
            n = hs_net_close_now(lent->out_pkt);
            p = lent->out_pkt;
        }
        if (n > 0) {
            udp_peer_send_n(i, p, n);
            udp_peer_send_n(i, p, n);
            sent = 1;
        }
    }
    for (uint32_t t0 = now_ms(); sent && now_ms() - t0 < UNLINK_MS;) {
        int idle = 1;

        for (int i = 0; i < HS_LINK_N; i++)
            idle &= udp_peer_idle_n(i);
        if (idle)
            break;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (sent)
        LOGI("unlinked (switching off)");
    for (int i = 0; i < HS_LINK_N; i++) {
        udp_peer_close_n(i);
        lent->k[i].sock_open = 0;
    }
    ds_cut(now, "cut off (switching off)");
}

/* the Wi-Fi task: /hotspot.json, from the copy the task made (shown) */
static int web_json(char *out, int size)
{
    hotspot_status(&lent->web_copy);
    return hs_json(out, size, &lent->web_copy);
}

/* a login's digest is about to go out: the password is that server's from
 * now on, whatever it answers (hs_pass.h) */
struct pass_bound { uint32_t srv; int from, ok; };
static int bind_pass(struct settings *s, void *arg)
{
    struct pass_bound *b = arg;
    int changed;

    b->ok = hs_pass_sending(s, b->srv, b->from, &changed);
    return changed;
}

/* 1: @p may be sent; 0: a digest of a password that is another server's by
 * now, or that could not be kept as this one's: not sent, the login fails */
static int may_send(const struct hs_run *k, const uint8_t *p, int n)
{
    struct pass_bound b = { 0, 0, 0 };

    if (k->i || (b.from = hs_net_pass_going(p, n, &b.srv)) == PWF_NONE)
        return 1;
    settings_update(bind_pass, &b);
    if (!b.ok)
        LOGW("login not sent: the password is not this server's");
    return b.ok;
}

/* link @k: its session's packets, its state */
static void run_link(struct hs_run *k, uint32_t now)
{
    struct udp_peer_info u;
    uint8_t out[DEXTRA_LINK_LEN];
    const char *why = "";
    uint32_t at = 0;
    int n, st;

    if (k->i && k->net == HSN_OFF)
        return;
    hs_net_select(k->i);
    udp_peer_info_n(k->i, &u);
    while ((n = dxl_step(&k->dx, now, u.state == UDPP_OPEN, out)) > 0) {
        if (!udp_peer_send_n(k->i, out, n))
            LOGW("a packet not queued");
        if (n == DEXTRA_LINK_LEN && out[9] == ' ')
            LOGI("unlink %s from %s", k->dx.call8, k->ref);
        else if (n == DEXTRA_LINK_LEN)
            LOGI("link request: %s to %s %c (try %d)", k->dx.call8, k->ref, k->dx.mod, k->dx.tries);
    }
    if (k->net == HSN_DEXTRA) {
        if (!k->dx.want && lent->ds.active) {   /* unlinked: the call stops */
            ds_cut(now, "cut off (unlinked)");
        }
        if (k->dx.want && k->want)
            k->link = link_state(k, &u);
        k->why = k->dx.why && k->link != HS_NO_REF ? k->dx.why : "";
        k->retry_s = k->dx.state == DXL_WAITING && (int32_t)(k->dx.retry_at - now) > 0
                     ? (k->dx.retry_at - now + 999) / 1000 : u.retry_ms / 1000;
        k->polls = k->dx.polls;
    } else {                            /* DMR / YSF / M17 (hs_net.h) */
        while ((n = hs_net_step(now, u.state == UDPP_OPEN, lent->out_pkt)) > 0)
            if (may_send(k, lent->out_pkt, n) && !udp_peer_send_n(k->i, lent->out_pkt, n))
                LOGW("a packet not queued");
        st = hs_net_link(&why, &at);
        if (st && link_on && k->want)
            k->link = link_state(k, &u);
        k->why = st && why[0] ? why : k->net_why;
        k->retry_s = st == 3 && (int32_t)(at - now) > 0 ? (at - now + 999) / 1000 : u.retry_ms / 1000;
        k->polls = hs_net_polls();
    }
    if (u.no_socket)
        k->why = "the Wi-Fi chip has no socket free";
    k->ip = u.ip;
    lent->ls.l[k->i].linked = k->link == HS_LINKED;
    if (k->link == k->was)
        return;
    if (k->link == HS_LINKED) {
        k->linked_at = now;
        LOGI("NET%d linked to %s %c (stack: %lu bytes never used)", k->i + 1, k->ref, k->mod,
             (unsigned long)lent->work.stack_free);
    } else if (k->link == HS_WAITING) {
        LOGW("NET%d not linked: %s; again in %lu s", k->i + 1, k->why, (unsigned long)k->retry_s);
    } else if (k->link == HS_NO_REF && k->net_why[0]) {
        LOGW("NET%d not linked: %s", k->i + 1, k->net_why);
    } else if (k->link == HS_NO_CALL) {
        LOGW("LINK: no My Call (SET > My Station)");
    } else if (k->link == HS_NO_WIFI) {
        LOGW("LINK: Wi-Fi not connected");
    }
    k->was = k->link;
    published_at = 0;                   /* at once */
}

/* the page's copies: link 0 as the one there always was, and all of them */
static void show(uint32_t now)
{
    const struct hs_run *k = &lent->k[0];
    struct hotspot_nets *t = &lent->nets;
    uint8_t w;

    lent->work.link = k->link;
    memcpy(lent->work.ref, k->ref, sizeof lent->work.ref);
    lent->work.mod = k->mod;
    memcpy(lent->work.host, k->host, sizeof lent->work.host);
    lent->work.why = k->why ? k->why : "";
    lent->work.retry_s = k->retry_s;
    lent->work.ip = k->ip;
    lent->work.polls = k->polls;
    lent->work.linked_s = k->link == HS_LINKED ? (now - k->linked_at) / 1000 : 0;
    lent->work.lost = lent->ds.lost;
    /* why the last network call was not on the air, while RF TX is ON */
    w = lent->air.why;
    lent->work.rf_air = cfg.rf_tx == 1 && w != HSA_SENT && w != HSA_STOPPED ? w : HSA_OK;
    lent->work.rf_sub = lent->air.sub;
    lent->work.rf_why = lent->work.rf_air ? hs_air_said(&lent->air, tx_guard_why_text(lent->air.sub)) : "";
    for (int i = 0; i < HS_LINK_N; i++) {
        struct hotspot_net *o = &t->l[i];

        k = &lent->k[i];
        o->net = k->net;
        o->link = (uint8_t)k->link;
        o->bad = k->bad;
        o->is_default = lent->ls.l[i].is_default;
        o->tg = lent->ls.l[i].tg;
        o->prefix = lent->ls.l[i].tg_prefix;
        memcpy(o->ref, k->ref, sizeof o->ref);
        o->mod = k->mod;
        o->why = k->why ? k->why : "";
        o->retry_s = k->retry_s;
        o->talking = k->net != HSN_OFF && net_on(i);
    }
    t->gaps = (int8_t)hs_net_gaps();
    t->refused = lent->mf.refused;
    t->tune = lent->tune.state;
    t->held = (uint8_t)hs_auto_held(&lent->tune.a);
    t->mode = (int8_t)hs_auto_mode(&lent->tune.a);
}

/* one pass of the task: what came, what is due (tests/test_hs_e2e.c runs it too) */
static void pass(uint32_t wait_ms)
{
    static uint32_t cfg_at;
    struct rx_pkt k;
    uint32_t now;
    int any = 0;

    if (xQueueReceive(rxq, &k, pdMS_TO_TICKS(wait_ms)) == pdTRUE) {
        now = now_ms();
        air_tick_ms = now;
        datagram(&k, now);
        while (xQueueReceive(rxq, &k, 0) == pdTRUE)
            datagram(&k, now);
    }
    now = now_ms();
    if (off_asked) {
        if (cfg.on || !off_told) {
            switch_off(now);
            cfg.on = 0;
            lent->wait.on = 0;
            off_told = 1;
        }
        {   /* a network call of ours on the air ends (asks for nothing new) */
            struct hs_air_radio r;

            radio_now(&r);
            hs_air_poll(&lent->air, &cfg, &r, &air_me, &fl, &air_ops, now);
            fm_line_back();
        }
        fm_look(0);
        tune_tick(now, 0);              /* the operator's frequency and mode back, once nothing keys */
        off_done = lent->tune.state == HST_OFF;
        return;
    }
    if (!cfg_at || now - cfg_at >= 100) {
        cfg_at = now | 1;
        configure(now);
    }
    lent->work.my_ip = wifi_address(&lent->work.wifi_on);
    lent->work.web = lent->work.my_ip && web_listening();
    lent->work.stack_free = (uint32_t)(uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t));
    air_tick_ms = now;
    for (int i = 0; i < HS_LINK_N; i++) {
        run_link(&lent->k[i], now);
        any |= lent->k[i].want;
    }
    play(now);
    stream_events(now);
    hs_net_play(now);
    show(now);
    /* Network Terminal (nt.h): link 0 for its PTT; what it said, out */
    nt_x.net = lent->k[0].net;
    nt_x.linked = lent->k[0].link == HS_LINKED;
    nt_publish(&nt_x, &lent->k[0].t);
    nt_net_run(nt_send, 0);
    fm_look(1);
    rf_side(now);                       /* RF -> network, network -> RF (HOTSPOT_FULL.md) */
    tune_tick(now, cfg.on && cfg.rf_auto && any);
    if (!published_at || now - published_at >= PUBLISH_MS) {
        published_at = now | 1;
        publish();
    }
}

static int busy(void)
{
    if (link_on || lent->ds.active || hs_net_active() || lent->tune.state != HST_OFF)
        return 1;
    for (int i = 0; i < HS_LINK_N; i++)
        if (lent->k[i].dx.want)
            return 1;
    return 0;
}

static void hotspot_task(void *arg)
{
    /* The P25 and NXDN reflector links are shims over shackbox-modes'
     * Rust sessions (app/p25net.c, app/nxdnnet.c -> sbx_p25_*, sbx_nxdn_*),
     * reached from configure()/rf_side() in this task; the library is built
     * hard-float, so this task needs its own FPU context, as every other
     * task that calls the library does (tools/test_task_fp.py). It does not
     * run the vocoders or the transcoder (those stay in the voc task;
     * hs_xcode.h). */
    portTASK_USES_FLOATING_POINT();

    (void)arg;
    for (;;)
        pass(busy() ? HS_TICK_MS : HS_IDLE_MS);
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
        hs_fmo_init(&lent->fmo);
        hs_xtap_init(&lent->xtap);
        hs_xair_init(&lent->air_xl);
        hs_mfloor_init(&lent->mf, 3000);
        hs_tune_init(&lent->tune);
        lent->nets.fm_why = fm_why = HFM_OFF;
        lent->nets.heard_mode = lent->nets.to_link = lent->nets.mode = lent->nets.claimed = lent->nets.gaps = -1;
        voc_tick_hook = xc_tick;
        dv_feed_hotspot = &lent->air.feed;
        hs_net_hooks = &net_hooks;
        dv_call_tap = rf_tap;
        LOGI("%u bytes lent", (unsigned)sizeof *lent);
    }
    for (int i = 0; i < HS_LINK_N; i++) {       /* the task's own (not yet started): each open anew */
        memset(&lent->k[i], 0, sizeof lent->k[i]);
        lent->k[i].i = (uint8_t)i;
        lent->k[i].net = i ? HSN_OFF : HSN_DEXTRA;
        lent->k[i].net_why = lent->k[i].why = "";
        dxl_init(&lent->k[i].dx);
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

int hotspot_takes_rf(void)
{
    return cfg.on == 1 && (cfg.relay == 1 || cfg.rf_tx == 1);
}

static int link_set(int on)
{
    if (!task)
        return -1;
    if (on && scout_run_running()) {   /* one receiver: Scout has it (scout_run.h) */
        LOGW("LINK refused: Scout is running");
        return -1;
    }
    if (on && na_owner() == NA_ECHOLINK) {      /* never two voice networks at once (its access policy) */
        LOGW("LINK refused: EchoLink is connected");
        return -1;
    }
    if (!on)
        live = 0;
    link_on = !!on;
    LOGI("LINK %s", on ? "on" : "off");
    return 0;
}

void hotspot_link(int on)
{
    link_set(on);
}

int hotspot_live_start(void)
{
    if (link_set(1)) {
        live = 0;
        return -1;
    }
    live = HS_LIVE_BOTH;
    LOGI("LIVE: RELAY and RF TX on while LINK is");
    return 0;
}

void hotspot_live_stop(int which)
{
    taskENTER_CRITICAL();               /* (TERM ends both in the hotspot's task: never one back from there) */
    live &= ~which;
    taskEXIT_CRITICAL();
}

int hotspot_live_on(void)
{
    return link_on ? live : 0;
}

int hotspot_tuned(void)
{
    return lent && hs_tune_owned(&lent->tune);
}

void hotspot_nets_get(struct hotspot_nets *n)
{
    memset(n, 0, sizeof *n);
    if (!task) {
        n->heard_mode = n->to_link = n->mode = n->claimed = n->gaps = -1;
        return;
    }
    taskENTER_CRITICAL();
    *n = lent->nets_shown;
    taskEXIT_CRITICAL();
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
    live = 0;
    off_asked = 1;
    for (uint32_t t0 = now_ms(); !off_done && now_ms() - t0 < ms;)
        vTaskDelay(pdMS_TO_TICKS(10));
}

const char *hotspot_set_ref(const char *ref)
{
    struct settings s;
    char r[DEXTRA_REF_LEN + 1];

    if (dextra_dstar_ref(ref, r, 0))
        return "XRF and 3 digits, or XLX and 3 characters";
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

/* each network, RF MODE, and the handheld's last call: which network took it */
static void say_nets(void)
{
    struct hotspot_nets n;

    hotspot_nets_get(&n);
    for (int i = 0; i < n.count && i < HS_LINK_N; i++) {
        const struct hotspot_net *l = &n.l[i];

        if (n.count < 2)
            break;                      /* one: said above */
        if (l->bad) {
            say("NET%d: not used: %s\n", i + 1, hs_xnet_why(l->bad));
            continue;
        }
        say("NET%d: %s %s, %s", i + 1, hs_net_name(l->net), l->ref, hs_link_name((enum hs_link)l->link));
        if (l->link == HS_WAITING && l->why[0])
            say(" (%s; again in %lu s)", l->why, (unsigned long)l->retry_s);
        else if (l->link == HS_NO_REF && l->why[0])
            say(" (%s)", l->why);
        if (l->tg)
            say(", TG %lu", (unsigned long)l->tg);
        if (l->prefix)
            say(", TG %lu...", (unsigned long)l->prefix);
        say("%s%s\n", l->is_default ? ", default" : "", l->talking ? ", TALKING" : "");
    }
    if (n.count > 1)
        say("one call at a time: %lu turned away\n", (unsigned long)n.refused);
    if (n.rf_auto)
        say("RF MODE AUTO: %s; %s %s\n", hs_tune_text(n.tune), n.held ? "holds" : "in",
            n.mode >= 0 ? hs_mode_name(n.mode) : "-");
    else
        say("RF MODE FIXED\n");
    if (n.heard_mode >= 0)
        say("last RF call: %s -> %s%s%s\n", hs_mode_name(n.heard_mode),
            n.why ? hs_why_text(n.why) : n.to_link >= 0 ? hs_net_name(n.l[n.to_link].net) : "-",
            n.how == HSR_TRANSCODE ? ", converted" : n.how == HSR_REFRAME ? ", reframed" : "",
            !n.why && n.count > 1 && n.to_link >= 0 ? n.to_link == 0 ? " (NET1)" : n.to_link == 1 ? " (NET2)" : " (NET3)" : "");
    if (n.heard_mode >= 0 && n.why == HSW_NO_NET && n.claimed >= 0)
        say("  its talk group is NET%d's, which is not linked: sent nowhere else\n", n.claimed + 1);
}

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
    if (argc >= 1 && (same_text(argv[0], "fmunlock") || same_text(argv[0], "fmlock"))) {
        int on = same_text(argv[0], "fmunlock");

        if (hotspot_fm_unlock(on, on && tx_guard_console_ok("unlock", remote_local()))) {
            say("hotspot FM OUT: unlock refused (the USB console only)\n");
            return CMD_OK;
        }
        if (on)
            LOGW("hotspot FM OUT unlocked from the console (NOT bench-checked)");
        say("hotspot FM OUT %s\n", hotspot_fm_unlocked() ? "UNLOCKED (until restart)" : "locked");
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
        say("hotspot: not started (MENU > DV > DV GW opens it); heap free %lu bytes\n",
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
    say_nets();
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
        say("FM IN: %s%s; %lu talks, %lu too long, %lu frames, %lu samples lost\n", hs_fm_why_text(fm_why),
            !fm ? "" : fm->state == HFS_TALK ? ", TALKING" : fm->state == HFS_LONG ? ", stopped: talked too long" : "",
            fm ? (unsigned long)fm->calls : 0, fm ? (unsigned long)fm->too_long : 0,
            fm ? (unsigned long)fm->frames : 0, fm ? (unsigned long)fm->lost : 0);
        say("net -> RF: RF TX %s, %s, %s; calls %lu, keyed %lu, refused %lu, frames %lu, underruns %lu; last: %s\n",
            cfg.rf_tx == 1 ? "on" : "off", hotspot_tx_unlocked() ? "UNLOCKED" : "locked",
            a->state == HSA_IDLE ? "idle" : a->state == HSA_ASKED ? "asked" : a->state == HSA_ON ? "ON THE AIR" : "ending",
            (unsigned long)a->calls, (unsigned long)a->keyed, (unsigned long)a->refused, (unsigned long)a->frames,
            (unsigned long)a->underruns, hs_air_said(a, tx_guard_why_text(a->sub)));
        say("FM OUT: %s; calls %lu, frames %lu, gaps %lu, call signs %lu, cut short %lu, line late %lu\n",
            hotspot_fm_unlocked() ? "unlocked" : "locked", (unsigned long)lent->fmo.calls,
            (unsigned long)lent->fmo.frames, (unsigned long)lent->fmo.gaps, (unsigned long)lent->fmo.ids,
            (unsigned long)lent->fmo.cut_long, (unsigned long)lent->fmo.holds);
        say("XCODE %s: RF -> net %lu calls (%lu refused, %lu too slow), net -> RF %lu calls (%lu refused, "
            "%lu too slow); lent now %lu bytes\n", cfg.xcode == 1 ? "on" : "off",
            (unsigned long)lent->xtap.slot.calls, (unsigned long)lent->xtap.slot.refused,
            (unsigned long)lent->xtap.slot.slow, (unsigned long)a->xcoded, (unsigned long)a->xc_refused,
            (unsigned long)lent->air_xl.slow,
            (unsigned long)(lent->xtap.slot.lent + (a->xc_mem ? hs_xc_size(a->net_codec, a->codec) : 0)));
    } else {
        say("RF side: not started (MENU > DV > DV GW opens it)\n");
    }
    return CMD_OK;
}
