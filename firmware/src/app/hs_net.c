/* The hotspot's DMR / YSF / M17 networks: see hs_net.h. The hotspot
 * task's own (hotspot.c), but for hs_net_heard (any task). */
#define LOG_TAG "hotspot"
#include "FreeRTOS.h"
#include "task.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "call_rx.h"
#include "hbp.h"
#include "ysfnet.h"
#include "m17net.h"
#include "p25net.h"
#include "nxdnnet.h"
#include "hs_frame.h"
#include "hs_refl.h"
#include "ambe.h"
#include "nt_tx.h"
#include "hs_net.h"
#include "hs_set.h"
#include "gps.h"
#include "nt.h"
#include "hs_card.h"

#define ALIVE_MS   500                  /* as hotspot.c: call_rx.c ends a call after 1.5 s without */
#define CI_ALIVE   1                    /* call_rx.c's message types */
#define CI_END     2
#define CI_IDS     3
#define CI_TEXT    4

static int net;                         /* HSN_* running, HSN_OFF none */
/* the networks' state, lent from the heap at the first hs_net_init
   (hotspot_open: never freed; the hotspot task's alone) */
static struct hs_net_mem {
    struct hbl hb;
    struct ysfl ys;
    struct m17l mk;
    struct hs_jb jb;
    struct hs_rgate rg;                 /* P25 / NXDN: the call being gathered (hs_refl.h) */
    struct hs_heard_list heard;
} *nm;
static struct hs_heard_list heard_shown;  /* any task's (hs_net_heard) */

/* the call being played */
static struct {
    int on;                             /* a call: frames go to the jitter buffer */
    int posting;                        /* on the call display */
    int dropped;                        /* the radio's own receiver had the display: not played */
    uint32_t stream;                    /* DMR / M17 stream ID */
    uint32_t src, dst;
    int group;
    char call[HS_CALL_LEN], room[HS_ROOM_LEN];
    uint32_t alive_at;
    int sound;                          /* its voice comes with it; 0: P25/NXDN, only who is talking */
    int crypt;                          /* P25: encrypted: shown, not played */
    uint32_t data_at;                   /* P25/NXDN: last relayed frame */
    uint8_t pending;                    /* CALL_T_SRC, CALL_T_DST still to post */
} c;

#define MON_SILENT_MS 2000              /* P25/NXDN: a stream with no end, ended after this */
static uint8_t dmr_slot = 2;
const struct hs_net_hooks *volatile hs_net_hooks;

int hs_net_of(const struct settings *s)
{
    switch (s->hsx_net) {
    case HSN_DMR: return HSN_DMR;
    case HSN_YSF: return HSN_YSF;
    case HSN_M17: return HSN_M17;
    case HSN_P25: return HSN_P25;
    case HSN_NXDN: return HSN_NXDN;
    default: return HSN_DEXTRA;         /* 0, and anything else: DV GW as it was */
    }
}

uint16_t hs_net_port(int n)
{
    /* [H] DMR masters 62031; [V] YSF reflectors 42000, M17 17000; P25 41000,
     * NXDN 41400 ([V], docs/PROVENANCE.md) */
    return n == HSN_DMR ? 62031 : n == HSN_YSF ? 42000 : n == HSN_M17 ? 17000 :
           n == HSN_P25 ? P25N_PORT : n == HSN_NXDN ? NXDNN_PORT : 0;
}

int hs_net_init(void)
{
    if (!nm && heap_room(sizeof *nm + 256))
        nm = pvPortMalloc(sizeof *nm);
    if (!nm)
        return -1;
    hbl_init(&nm->hb);
    ysfl_init(&nm->ys);
    m17l_init(&nm->mk);
    hsj_init(&nm->jb, 9);
    hs_rg_reset(&nm->rg);
    nt_tx_p25_build = sbx_p25_build;
    hs_net_proven(HSN_P25, HS_TO_NET, sbx_p25_send_proven());
    hs_net_proven(HSN_NXDN, HS_FROM_NET, sbx_nxdn_voice_known());
    hs_heard_clear(&nm->heard);
    hs_heard_clear(&heard_shown);
    memset(&c, 0, sizeof c);
    net = HSN_OFF;
    return 0;
}

static int call_mode(void)
{
    return net == HSN_DMR ? CALL_DMR : net == HSN_YSF ? CALL_YSF : net == HSN_M17 ? CALL_M17 :
           net == HSN_P25 ? CALL_P25 : net == HSN_NXDN ? CALL_NXDN48 : CALL_DMR;
}

static int hs_mode(void)
{
    return net == HSN_DMR ? HSM_DMR : net == HSN_YSF ? HSM_YSF : net == HSN_M17 ? HSM_M17 :
           net == HSN_P25 ? HSM_P25 : net == HSN_NXDN ? HSM_NXDN : HSM_DMR;
}

static void publish_heard(void)
{
    taskENTER_CRITICAL();
    heard_shown = nm->heard;
    taskEXIT_CRITICAL();
}

void hs_net_heard(struct hs_heard_list *out)
{
    taskENTER_CRITICAL();
    *out = heard_shown;
    taskEXIT_CRITICAL();
}

/* the UI task's one copy, for every page (hotspot_ui.c, world_ui.c) */
static struct hs_heard_list heard_ui;

const struct hs_heard_list *hs_net_heard_ui(void)
{
    hs_net_heard(&heard_ui);
    return &heard_ui;
}

uint32_t hs_net_heard_seq(void)
{
    return heard_shown.seq;
}

/* ------------------------------------------------------- the call display */
static void post_mode(int type)
{
    uint8_t m = (uint8_t)call_mode();

    call_rx_post(type, &m, 1);
}

static void post_text(int f, const char *t)
{
    uint8_t p[2 + 24];
    int n = 0;

    p[0] = (uint8_t)call_mode();
    p[1] = (uint8_t)f;
    while (t[n] && n < 24) {
        p[2 + n] = (uint8_t)t[n];
        n++;
    }
    if (call_rx_post(CI_TEXT, p, 2 + n))
        c.pending &= (uint8_t)~(1 << f);
}

static void post_pending(void)
{
    if ((net == HSN_DMR || ((net == HSN_P25 || net == HSN_NXDN) && c.src)) && c.pending) {
        uint8_t p[10] = { (uint8_t)call_mode(),
                          (uint8_t)((c.group ? CALL_GROUP : 0) | (c.crypt ? CALL_CRYPT : 0)),
                          (uint8_t)(c.src >> 16), (uint8_t)(c.src >> 8), (uint8_t)c.src,
                          (uint8_t)(c.dst >> 16), (uint8_t)(c.dst >> 8), (uint8_t)c.dst, 0, 0 };

        if (call_rx_post(CI_IDS, p, sizeof p))
            c.pending = 0;              /* the IDs: the call display names them (IDS.BIN) */
        return;
    }
    if (c.pending & 1 << CALL_T_SRC)
        post_text(CALL_T_SRC, c.call);
    if (c.pending & 1 << CALL_T_DST)
        post_text(CALL_T_DST, c.room);
}

/* the hotspot's network -> RF (hs_air.h) and the jitter buffer: only for a
 * call with a voice to send */
static void sound_on(void)
{
    if (c.sound)
        return;
    c.sound = 1;
    if (hs_net_hooks)
        hs_net_hooks->begin(c.call, c.src, c.dst, !c.group);
}

/* a call from the network begins: the floor, the display, the heard list.
 * @sound 0: who is talking only (until sound_on) */
static void call_begin(uint32_t now, uint32_t stream, int sound)
{
    struct hs_heard w;

    if (c.on)
        return;
    memset(&w, 0, sizeof w);
    c.on = 1;
    c.stream = stream;
    c.sound = 0;
    c.data_at = now;
    if (net != HSN_P25)
        c.crypt = 0;
    hsj_init(&nm->jb, net == HSN_M17 ? 8 : net == HSN_P25 ? HS_IMBE_BITS : 9);
    /* the call display busy (the radio's own receiver): not played */
    c.dropped = call_rx_active() && !c.posting;
    if (!c.dropped) {
        c.posting = 1;
        post_mode(CI_ALIVE);
        c.alive_at = now;
        c.pending = 1 << CALL_T_SRC | 1 << CALL_T_DST;
    }
    format(w.call, sizeof w.call, "%s", c.call);
    format(w.room, sizeof w.room, "%s", c.room);
    w.id = c.src;
    w.dst = c.dst;
    w.group = (uint8_t)c.group;
    w.mode = (uint8_t)hs_mode();
    w.side = HS_SIDE_NET;
    hs_heard_start(&nm->heard, &w, now / 1000);
    publish_heard();
    if (sound)
        sound_on();
    if (net == HSN_DMR)
        LOGI("call: DMR %lu to %s %lu%s", (unsigned long)c.src, c.group ? "TG" : "ID", (unsigned long)c.dst,
             c.dropped ? " (not played: the radio has a call)" : "");
    else if (net == HSN_P25 || net == HSN_NXDN)
        LOGI("call: %s %lu to TG %lu%s", net == HSN_P25 ? "P25" : "NXDN", (unsigned long)c.src, (unsigned long)c.dst,
             c.crypt ? " (encrypted: not played)" : !c.sound ? " (no voice: who is talking only)" :
             c.dropped ? " (not played: the radio has a call)" : "");
    else
        LOGI("call: %s %s to %s%s", net == HSN_YSF ? "YSF" : "M17", c.call, c.room,
             c.dropped ? " (not played: the radio has a call)" : "");
}

static void call_end(uint32_t now)
{
    if (!c.on)
        return;
    hsj_end(&nm->jb);
    c.on = 0;
    if (hs_net_hooks && c.sound)
        hs_net_hooks->end();
    hs_heard_touch(&nm->heard, 0, now / 1000);
    publish_heard();
}

/* the jitter buffer has played the call out */
static void call_done(void)
{
    if (c.posting) {
        post_pending();
        post_mode(CI_END);
    }
    c.posting = 0;
    c.dropped = 0;
    c.stream = 0;
}

/* ---------------------------------------------------------- the networks */
static void dmr_in(const uint8_t *p, int n, uint32_t now)
{
    uint32_t value = 0;
    struct hbp_dmrd d;
    enum hbp_kind k = hbp_parse(p, n, nm->hb.id, &value, &d);
    uint8_t f[3][9];
    uint32_t src = 0, dst = 0;
    int group = 0;
    enum hs_dmr_kind r;

    hbl_heard(&nm->hb, now, k, value);
    if (k != HBP_DMRD || nm->hb.state != HBL_LINKED || d.slot != dmr_slot)
        return;
    if (c.on && d.stream != c.stream)
        return;                         /* another stream: the one playing keeps the floor */
    r = hs_dmr_rx(d.burst, d.frame_type, d.dtype, f, &src, &dst, &group);
    if (!c.on && (r == HSD_HEADER || r == HSD_VOICE)) {
        c.src = d.src;                  /* the packet's own IDs: a late entry has them too */
        c.dst = d.dst;
        c.group = !d.priv;
        format(c.call, sizeof c.call, "%s", "");
        format(c.room, sizeof c.room, "%s %lu", c.group ? "TG" : "ID", (unsigned long)d.dst);
        call_begin(now, d.stream ? d.stream : 1, 1);
    }
    if (r == HSD_VOICE && c.on)
        for (int i = 0; i < 3; i++)
            hsj_put(&nm->jb, f[i], now);
    else if (r == HSD_TERM && c.on)
        call_end(now);
}

static void ysf_in(const uint8_t *p, int n, uint32_t now)
{
    char room[YSFN_CALL + 1], src[11];
    struct ysfn_data d;
    enum ysfn_kind k = ysfn_parse(p, n, room, &d);
    uint8_t v[5][9];
    int hdr = 0, term = 0, got;

    ysfl_heard(&nm->ys, now, k, room);
    if (nm->ys.state != YSFL_LINKED)
        return;
    if (k == YSFN_END) {
        call_end(now);
        return;
    }
    if (k != YSFN_DATA)
        return;
    if (!c.on) {
        hs_ysf_rx_reset(hs_ysf_rx_get());
        format(c.call, sizeof c.call, "%s", d.src);
        format(c.room, sizeof c.room, "%s", nm->ys.room[0] ? nm->ys.room : d.dst);
        c.src = c.dst = 0;
        c.group = 1;
        call_begin(now, 1, 1);
    }
    got = hs_ysf_rx(hs_ysf_rx_get(), d.frame, v, src, &hdr, &term);
    for (int i = 0; i < got; i++)
        hsj_put(&nm->jb, v[i], now);
    if (term || d.end)
        call_end(now);
}

static void m17_in(const uint8_t *p, int n, uint32_t now)
{
    struct m17n_stream s;
    enum m17n_kind k = m17n_parse(p, n, &s);

    m17l_heard(&nm->mk, now, k);
    if (k != M17N_STREAM || nm->mk.state != M17L_LINKED)
        return;
    if (c.on && s.id != c.stream)
        return;
    if (!c.on) {
        char src[10];

        hs_m17_src(s.lich, src);
        format(c.call, sizeof c.call, "%s", src);
        format(c.room, sizeof c.room, "%c", nm->mk.mod);
        c.src = c.dst = 0;
        c.group = 1;
        call_begin(now, s.id ? s.id : 1, 1);
    }
    hsj_put(&nm->jb, s.payload, now);
    hsj_put(&nm->jb, s.payload + 8, now);
    if (s.last)
        call_end(now);
}

/* ---- P25 / NXDN reflectors: a call gathered in nm->rg (hs_refl.h) until
 * its talker is known, then as any network's. A frame whose voice is not
 * known (NXDN, or a P25 record not as described) only shows who talks. */
static void refl_room(void)
{
    if (c.dst || net == HSN_NXDN)
        format(c.room, sizeof c.room, "TG %lu", (unsigned long)c.dst);
    else
        format(c.room, sizeof c.room, "%s", "P25");
}

/* a voice frame of @bits as the library gives it, into the jitter buffer
 * as its codec's frames go there */
static void refl_frame(const uint8_t *v, int bits, uint32_t now)
{
    if (net == HSN_P25 ? bits != 88 : bits != 49 && bits != 72)
        return;
    sound_on();
    if (bits == 49) {                   /* AMBE+2 without its error correction: put back */
        uint8_t d[49], f[9];

        for (int i = 0; i < 49; i++)
            d[i] = v[i / 8] >> (7 - i % 8) & 1;
        ambe_encode_frame(d, f);
        hsj_put(&nm->jb, f, now);
    } else {
        hsj_put(&nm->jb, v, now);       /* (its length: hsj_init's in call_begin) */
    }
}

/* what is gathered is a call: it begins, its held frames in at once */
static void refl_begin(uint32_t now)
{
    struct hs_rgate *g = &nm->rg;

    c.src = g->src;
    c.dst = g->dst;
    c.group = net == HSN_P25 || g->group;
    c.crypt = g->crypt == 1;
    format(c.call, sizeof c.call, "%s", "");
    refl_room();
    call_begin(now, 1, 0);
    if (!c.crypt)
        for (int i = 0; i < g->n; i++)
            refl_frame(g->f[i], g->bits, now);
    g->n = 0;
}

/* the talker or the talk group came after the call began */
static void refl_names(void)
{
    struct hs_rgate *g = &nm->rg;

    if ((!g->src || c.src) && (!g->dst || g->dst == c.dst))
        return;
    if (!c.src)
        c.src = g->src;
    c.dst = g->dst;
    refl_room();
    if (nm->heard.n && nm->heard.h[0].active && nm->heard.h[0].side == HS_SIDE_NET) {
        nm->heard.h[0].id = c.src;
        nm->heard.h[0].dst = c.dst;
        format(nm->heard.h[0].room, sizeof nm->heard.h[0].room, "%s", c.room);
        nm->heard.seq++;
        publish_heard();
    }
    if (c.posting)
        c.pending = 1 << CALL_T_SRC | 1 << CALL_T_DST;
}

static void refl_in(int is_p25, const uint8_t *p, int n, uint32_t now)
{
    struct hs_rgate *g = &nm->rg;
    struct sbx_hsn_event ev;
    int k = is_p25 ? p25net_in(now, p, n, &ev) : nxdnnet_in(now, p, n, &ev);

    if (is_p25 ? p25net_state() != P25N_LINKED : nxdnnet_state() != NXDNN_LINKED)
        return;
    if (k != SBX_HSN_DATA)
        return;
    if (c.on && ev.source && c.src && ev.source != c.src) {
        call_end(now);                  /* another talker, the last one's end lost */
        hs_rg_reset(g);
    }
    if (!c.on) {
        if (hs_rg_hold(g, &ev, now) != HSRG_BEGIN)
            return;
        refl_begin(now);
    } else {
        int v = hs_rg_voice(g, &ev);

        refl_names();
        if (g->crypt == 1 && !c.crypt) {        /* found out after it began: nothing more is played */
            c.crypt = 1;
            hsj_init(&nm->jb, nm->jb.len);
            if (hs_net_hooks && c.sound)
                hs_net_hooks->end();
            c.sound = 0;
            if (c.posting)
                c.pending = 1 << CALL_T_SRC | 1 << CALL_T_DST;
        }
        if (!c.crypt)
            for (int i = 0; i < v; i++)
                refl_frame(ev.voice[i], ev.voice_bits, now);
    }
    c.data_at = now;
    hs_heard_touch(&nm->heard, 1, now / 1000);
    if (ev.end) {
        call_end(now);
        hs_rg_reset(g);
    }
}

void hs_net_datagram(const uint8_t *p, int n, uint32_t now)
{
    if (net == HSN_DMR)
        dmr_in(p, n, now);
    else if (net == HSN_YSF)
        ysf_in(p, n, now);
    else if (net == HSN_M17)
        m17_in(p, n, now);
    else if (net == HSN_P25)
        refl_in(1, p, n, now);
    else if (net == HSN_NXDN)
        refl_in(0, p, n, now);
}

void hs_net_play(uint32_t now)
{
    uint8_t f[HS_FRAME_MAX + 1];
    enum hsj_out r;

    if ((net == HSN_P25 || net == HSN_NXDN) && !c.on && hs_rg_due(&nm->rg, now))
        refl_begin(now);                /* no name came: it begins without */
    /* a call with no frames (who is talking only): ended on the
     * reflector's stream-end or after it goes quiet, and its display closed */
    if ((net == HSN_P25 || net == HSN_NXDN) && !c.sound) {
        if (c.on && now - c.data_at >= MON_SILENT_MS) {
            call_end(now);
            hs_rg_reset(&nm->rg);
        }
        if (c.posting && !c.on)
            call_done();
        if (c.posting && now - c.alive_at >= ALIVE_MS) {
            post_mode(CI_ALIVE);
            c.alive_at = now;
        }
        if (c.posting && c.pending)
            post_pending();
        return;
    }
    while ((r = hsj_tick(&nm->jb, now, f)) != HSJ_NOTHING) {
        if (r == HSJ_ENDED) {
            if (c.on) {                 /* the network stopped with no end: over */
                call_end(now);
                hs_rg_reset(&nm->rg);
            }
            call_done();
            continue;
        }
        if (r == HSJ_PLAY && hs_net_hooks && hs_net_hooks->frame(f))
            continue;                   /* on the air (hs_air.h): not played as well */
        if (r == HSJ_MUTE || !c.posting || !call_rx_frame || nt_talking())
            continue;                   /* (we talk, Network Terminal: half duplex) */
        if (net == HSN_M17) {
            f[8] = 1;                   /* call_rx.h: Codec 2's 8 bytes and 1 to play them */
            call_rx_frame(4, f, 9);
        } else if (net == HSN_P25) {
            uint8_t f18[HS_IMBE_AIR];

            hs_imbe_unpack(f, f18);     /* IMBE as the radio's P25 receiver gives it */
            call_rx_frame(3, f18, sizeof f18);
        } else {
            call_rx_frame(1, f, 9);     /* AMBE+2, the 72-bit form, as the radio's DMR/YSF/NXDN receivers give */
        }
        hs_heard_touch(&nm->heard, 1, now / 1000);
    }
    if (c.posting && now - c.alive_at >= ALIVE_MS) {
        post_mode(CI_ALIVE);
        c.alive_at = now;
    }
    if (c.posting && c.pending)
        post_pending();
}

/* ------------------------------------------------------------ the links */
void hs_net_configure(int n, const struct settings *s, const char *call, int want, const char **why)
{
    static char pass_was[sizeof s->hsx_pass + 1];
    char pass[sizeof s->hsx_pass + 1], opts[sizeof s->hsx_opts + 1];
    struct hbp_config cfg;
    uint32_t id;

    *why = "";
    if (n != net) {                     /* another network: the old one let go */
        const char *w;

        hbl_want(&nm->hb, 0, 0, "", "", 0);
        ysfl_want(&nm->ys, 0, "");
        m17l_want(&nm->mk, 0, "", 'A');
        p25net_configure("", 0, &w);
        nxdnnet_configure("", 0, 0, &w);
        if (c.on)
            call_end(0);
        hs_rg_reset(&nm->rg);
        net = n;
    }
    if (!call[0] && want) {
        *why = "no My Call (SET > My Station)";
        want = 0;
    }
    if (n == HSN_DMR) {
        id = hs_dmr_hotspot_id(s->dmr_id, s->hsx_essid <= 99 ? s->hsx_essid : 0);
        memcpy(pass, s->hsx_pass, sizeof s->hsx_pass);
        pass[sizeof s->hsx_pass] = 0;
        {                               /* the card's HOTSPOT.TXT, as WIFI.TXT: in place of SETUP's */
            char host[sizeof s->hsx_host + 1];
            const char *w;

            memcpy(host, s->hsx_host, sizeof s->hsx_host);
            host[sizeof s->hsx_host] = 0;
            if ((w = hs_card_dmr_pass(host)) != 0)
                format(pass, sizeof pass, "%s", w);
        }
        memcpy(opts, s->hsx_opts, sizeof s->hsx_opts);
        opts[sizeof s->hsx_opts] = 0;
        if (strcmp(pass, pass_was)) {
            log_secret(LOG_SECRET_HOTSPOT, pass[0] ? pass : 0);    /* never in the log (log.h) */
            memcpy(pass_was, pass, sizeof pass);
        }
        if (want && !id) {
            *why = "no DMR ID (SET > My Station)";
            want = 0;
        } else if (want && !pass[0]) {
            *why = "no DMR network password";
            want = 0;
        }
        memset(&cfg, 0, sizeof cfg);
        format(cfg.call, sizeof cfg.call, "%s", call);
        cfg.rx_hz = cfg.tx_hz = s->hsx_rx_hz;
        cfg.cc = s->hsx_cc >= 1 && s->hsx_cc <= 15 ? s->hsx_cc : 1;
        /* the position: none unless the operator chose GPS (SETUP POSITION);
           never logged */
        hs_set_position(s, gps.fix, gps.lat_e6, gps.lon_e6, &cfg.lat_e6, &cfg.lon_e6);
        cfg.description = "ShackBox hotspot";
        dmr_slot = s->hsx_slot == 1 ? 1 : 2;
        hbl_want(&nm->hb, want, id, pass, opts, &cfg);
        memset(pass, 0, sizeof pass);
    } else if (n == HSN_YSF) {
        ysfl_want(&nm->ys, want, call);
    } else if (n == HSN_M17) {
        m17l_want(&nm->mk, want, call, s->hsx_mod >= 'A' && s->hsx_mod <= 'Z' ? (char)s->hsx_mod : 'A');
    } else if (n == HSN_P25) {
        p25net_configure(call, want, why);
    } else if (n == HSN_NXDN) {
        nxdnnet_configure(call, settings_hsx_tg_id(s), want, why);
    }
}

int hs_net_step(uint32_t now, int net_ok, uint8_t *out)
{
    if (net == HSN_DMR)
        return hbl_step(&nm->hb, now, net_ok, out);
    if (net == HSN_YSF)
        return ysfl_step(&nm->ys, now, net_ok, out);
    if (net == HSN_M17)
        return m17l_step(&nm->mk, now, net_ok, out);
    if (net == HSN_P25)
        return p25net_step(now, net_ok, out, HS_NET_OUT_MAX);
    if (net == HSN_NXDN)
        return nxdnnet_step(now, net_ok, out, HS_NET_OUT_MAX);
    return 0;
}

int hs_net_close_now(uint8_t *out)
{
    int n = 0;

    if (net == HSN_DMR)
        n = hbl_close_now(&nm->hb, out);
    else if (net == HSN_YSF)
        n = ysfl_unlink_now(&nm->ys, out);
    else if (net == HSN_M17)
        n = m17l_disc_now(&nm->mk, out);
    else if (net == HSN_P25)
        n = p25net_close(out, HS_NET_OUT_MAX);
    else if (net == HSN_NXDN)
        n = nxdnnet_close(out, HS_NET_OUT_MAX);
    if (c.on)
        call_end(0);
    hs_rg_reset(&nm->rg);
    call_done();
    return n;
}

int hs_net_leave(int to, int moved, uint8_t *out)
{
    if (net == HSN_OFF || (to == net && !moved))
        return 0;
    return hs_net_close_now(out);
}

int hs_net_link(const char **why, uint32_t *retry_at)
{
    int st = 0;

    *why = "";
    *retry_at = 0;
    if (net == HSN_DMR) {
        st = nm->hb.state == HBL_OFF ? 0 : nm->hb.state == HBL_LINKED ? 2 : nm->hb.state == HBL_WAITING ? 3 : 1;
        *why = nm->hb.why ? nm->hb.why : "";
        *retry_at = nm->hb.retry_at;
    } else if (net == HSN_YSF) {
        st = nm->ys.state == YSFL_OFF ? 0 : nm->ys.state == YSFL_LINKED ? 2 : nm->ys.state == YSFL_WAITING ? 3 : 1;
        *why = nm->ys.why ? nm->ys.why : "";
        *retry_at = nm->ys.retry_at;
    } else if (net == HSN_M17) {
        st = nm->mk.state == M17L_OFF ? 0 : nm->mk.state == M17L_LINKED ? 2 : nm->mk.state == M17L_WAITING ? 3 : 1;
        *why = nm->mk.why ? nm->mk.why : "";
        *retry_at = nm->mk.retry_at;
    } else if (net == HSN_P25) {
        st = p25net_state();
        *why = p25net_why_text();
    } else if (net == HSN_NXDN) {
        st = nxdnnet_state();
        *why = nxdnnet_why_text();
    }
    return st;
}

uint32_t hs_net_polls(void)
{
    if (!nm)
        return 0;
    if (net == HSN_DMR)
        return nm->hb.pings;
    if (net == HSN_YSF)
        return nm->ys.polls;
    if (net == HSN_M17)
        return nm->mk.pongs;
    if (net == HSN_P25)
        return p25net_polls();
    if (net == HSN_NXDN)
        return nxdnnet_polls();
    return 0;
}

int hs_net_active(void)
{
    return c.on || c.posting;
}

void hs_net_where(char *out, int size)
{
    if (net == HSN_YSF)
        format(out, size, "%s", nm->ys.room[0] ? nm->ys.room : "YSF");
    else if (net == HSN_M17)
        format(out, size, "M17 %c", nm->mk.mod ? nm->mk.mod : 'A');
    else if (net == HSN_DMR)
        format(out, size, "TS%d", dmr_slot);
    else if (net == HSN_P25)
        format(out, size, "%s", "P25");
    else if (net == HSN_NXDN)
        format(out, size, "TG %lu", (unsigned long)sbx_nxdn_talkgroup());
    else
        format(out, size, "%s", "");
}
