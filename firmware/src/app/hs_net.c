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
#include "hs_pass.h"

#define ALIVE_MS   500                  /* as hotspot.c: call_rx.c ends a call after 1.5 s without */
#define CI_ALIVE   1                    /* call_rx.c's message types */
#define CI_END     2
#define CI_IDS     3
#define CI_TEXT    4

/* one link: its network and that network's session. HS_LINK_N of them
 * (hs_multi.h); every function below works on the one hs_net_select()
 * chose (0 at the start: a single network never selects) */
struct hsn_link {
    int net;                            /* HSN_* running, HSN_OFF none */
    uint8_t slot;                       /* DMR: the network's slot */
    char pass_was[sizeof ((struct settings *)0)->hsx_pass + 1];
    uint8_t pass_from, pass_bind;       /* hs_pass.h: whose it is, and not bound to a server yet */
    uint32_t pass_srv;
    struct hbl hb;
    struct ysfl ys;
    struct m17l mk;
    struct hs_rgate rg;                 /* P25 / NXDN: the call being gathered (hs_refl.h) */
    struct hs_dgate dg;                 /* DMR: the stream received, held until it says it is clear (hs_frame.h) */
    uint8_t long_on;                    /* a call cut at HS_NET_CALL_MAX_MS still goes on: not heard */
    uint32_t long_key, long_at;         /* which (call_key), its last packet */
};
/* the networks' state, lent from the heap at the first hs_net_init
   (hotspot_open: never freed; the hotspot task's alone) */
static struct hs_net_mem {
    struct hsn_link k[HS_LINK_N];
    struct hs_jb jb;                    /* one call at a time, whichever link's */
    struct hs_heard_list heard;
} *nm;
static struct hsn_link *L;              /* the selected link */
static int cur;                         /* its number */
static struct hs_heard_list heard_shown;  /* any task's (hs_net_heard) */

/* the call being played */
static struct {
    int link;                           /* whose: the link's number */
    int on;                             /* a call: frames go to the jitter buffer */
    int posting;                        /* on the call display */
    int dropped;                        /* the radio's own receiver had the display: not played */
    uint32_t stream;                    /* DMR / M17 stream ID */
    uint32_t src, dst;
    int group;
    char call[HS_CALL_LEN], room[HS_ROOM_LEN];
    uint32_t alive_at, start_ms;
    int sound;                          /* its voice comes with it; 0: only who is talking */
    int tail;                           /* it ended, its last frames still due: then end() */
    int crypt;                          /* P25, DMR: encrypted: shown, not played */
    int quiet;                          /* it began with no voice to come: it holds up nobody (may_begin) */
    uint32_t data_at;                   /* P25/NXDN/DMR: last relayed frame */
    uint8_t pending;                    /* CALL_T_SRC, CALL_T_DST still to post */
} c;

#define MON_SILENT_MS 2000              /* P25/NXDN: a stream with no end, ended after this */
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
    return n == HSN_DMR ? HS_DMR_PORT : n == HSN_YSF ? HS_YSF_PORT : n == HSN_M17 ? HS_M17_PORT :
           n == HSN_P25 ? P25N_PORT : n == HSN_NXDN ? NXDNN_PORT : 0;
}

int hs_net_init(void)
{
    if (!nm && heap_room(sizeof *nm + 256))
        nm = pvPortMalloc(sizeof *nm);
    if (!nm)
        return -1;
    for (int i = 0; i < HS_LINK_N; i++) {
        struct hsn_link *k = &nm->k[i];

        memset(k, 0, sizeof *k);
        k->net = HSN_OFF;
        k->slot = 2;
        hbl_init(&k->hb);
        ysfl_init(&k->ys);
        m17l_init(&k->mk);
        hs_rg_reset(&k->rg);
        hs_dg_reset(&k->dg);
    }
    hs_net_select(0);
    hsj_init(&nm->jb, 9);
    nt_tx_p25_build = sbx_p25_build;
    hs_net_proven(HSN_P25, HS_TO_NET, sbx_p25_send_proven());
    hs_net_proven(HSN_NXDN, HS_FROM_NET, sbx_nxdn_voice_known());
    hs_heard_clear(&nm->heard);
    hs_heard_clear(&heard_shown);
    memset(&c, 0, sizeof c);
    return 0;
}

void hs_net_select(int link)
{
    cur = link >= 0 && link < HS_LINK_N ? link : 0;
    L = nm ? &nm->k[cur] : 0;
}

/* the network of the call on (or the last one) */
static int call_net(void)
{
    return nm->k[c.link].net;
}

static int call_mode(void)
{
    int net = call_net();

    return net == HSN_DMR ? CALL_DMR : net == HSN_YSF ? CALL_YSF : net == HSN_M17 ? CALL_M17 :
           net == HSN_P25 ? CALL_P25 : net == HSN_NXDN ? CALL_NXDN48 : CALL_DMR;
}

static int hs_mode(void)
{
    int net = call_net();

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

int hs_net_gaps(void)
{
    return nm ? hsj_gaps(&nm->jb) : -1;
}

uint32_t hs_net_heard_seq(void)
{
    return heard_shown.seq;
}

/* ------------------------------------------------------- the call display */
static void post_mode(int type)
{
    uint8_t m = (uint8_t)call_mode();

    call_rx_post(type | CALL_POST_NET, &m, 1);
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
    if (call_rx_post(CI_TEXT | CALL_POST_NET, p, 2 + n))
        c.pending &= (uint8_t)~(1 << f);
}

static void post_pending(void)
{
    int net = call_net();

    if ((net == HSN_DMR || ((net == HSN_P25 || net == HSN_NXDN) && c.src)) && c.pending) {
        uint8_t p[10] = { (uint8_t)call_mode(),
                          (uint8_t)((c.group ? CALL_GROUP : 0) | (c.crypt ? CALL_CRYPT : 0)),
                          (uint8_t)(c.src >> 16), (uint8_t)(c.src >> 8), (uint8_t)c.src,
                          (uint8_t)(c.dst >> 16), (uint8_t)(c.dst >> 8), (uint8_t)c.dst, 0, 0 };

        if (call_rx_post(CI_IDS | CALL_POST_NET, p, sizeof p))
            c.pending = 0;              /* the IDs: the call display names them (IDS.BIN) */
        return;
    }
    if (c.pending & 1 << CALL_T_SRC)
        post_text(CALL_T_SRC, c.call);
    if (c.pending & 1 << CALL_T_DST)
        post_text(CALL_T_DST, c.room);
}

static void call_end(uint32_t now);
static void call_done(void);
static void tail_end(void);

/* a packet of the selected link's that is not of the call on: 1 when it is
 * of the one cut for its length (call_long), still going on. @key its
 * stream or its talker, 0 not known */
static int gone_on(uint32_t key, uint32_t now)
{
    if (!L->long_on)
        return 0;
    if (now - L->long_at >= HS_MF_LOST_MS || (key && L->long_key && key != L->long_key)) {
        L->long_on = 0;                 /* it stopped, or this is another */
        return 0;
    }
    L->long_at = now;
    return 1;
}

/* a packet of voice (stream @stream) on the selected link, whose call is
 * not on: 1 its call may begin now, 0 it is not heard. With several
 * networks another's call, or the handheld's, turns it away to its end
 * (hotspot.c, hs_multi.h hs_mfloor_net); never kept for later. A call
 * without a voice for us begins only on a free channel, takes it from
 * nobody, and gives way to a call with one. */
static int no_voice(void)               /* the selected link's call: its network's is not known, or not said to be clear */
{
    return hs_net_voice(L->net, HS_FROM_NET) < 0 || (L->net == HSN_P25 && L->rg.crypt != 0) ||
           (L->net == HSN_DMR && L->dg.crypt != 0);
}

static int may_begin(uint32_t stream, uint32_t now)
{
    int other = c.link != cur;

    if (no_voice())
        return !c.on && !(c.posting && other);
    if ((c.on || c.posting) && other && c.quiet) {
        call_end(now);
        call_done();
    }
    if (hs_net_hooks && hs_net_hooks->may && !hs_net_hooks->may(cur, stream, now))
        return 0;
    return !((c.on || c.posting) && other);
}

/* its end, if it was turned away */
static void refused_end(void)
{
    L->long_on = 0;
    if (hs_net_hooks && hs_net_hooks->refused_end)
        hs_net_hooks->refused_end(cur);
}

/* the call on is the selected link's */
static int mine(void)
{
    return c.on && c.link == cur;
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

/* a call from the network begins (may_begin said so): the display, the heard list.
 * @sound 0: who is talking only (until sound_on) */
static void call_begin(uint32_t now, uint32_t stream, int sound)
{
    struct hs_heard w;
    int net = L->net;

    if (c.on)
        return;
    tail_end();                         /* the one before: what is left of it is dropped below */
    c.link = cur;
    memset(&w, 0, sizeof w);
    c.on = 1;
    c.stream = stream;
    c.sound = 0;
    c.quiet = no_voice();
    c.data_at = c.start_ms = now;
    if (net != HSN_P25 && net != HSN_DMR)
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
             c.crypt ? " (encrypted: not played)" : c.quiet ? " (not known to be clear: not played)" :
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
    if (hs_net_hooks && c.sound) {
        c.tail = 1;                     /* the end() after the frames still in the jitter buffer */
        if (hs_net_hooks->over)
            hs_net_hooks->over();
    }
    hs_heard_touch(&nm->heard, 0, now / 1000);
    publish_heard();
}

/* the call on has had its time (HS_NET_CALL_MAX_MS) */
static void call_long(uint32_t now)
{
    int was = cur;

    hs_net_select(c.link);
    L->long_on = 1;
    L->long_key = L->net == HSN_P25 || L->net == HSN_NXDN ? c.src : c.stream;
    L->long_at = now;
    LOGW("call: ended here after %d s, the rest of it is not heard", HS_NET_CALL_MAX_MS / 1000);
    call_end(now);
    hs_rg_reset(&L->rg);
    hs_dg_reset(&L->dg);
    hs_net_select(was);
}

/* the frames of the call that ended are out, or never will be */
static void tail_end(void)
{
    if (c.tail && hs_net_hooks)
        hs_net_hooks->end();
    c.tail = 0;
}

/* the jitter buffer has played the call out */
static void call_done(void)
{
    tail_end();
    if (c.posting) {
        post_pending();
        post_mode(CI_END);
    }
    c.posting = 0;
    c.dropped = 0;
    c.stream = 0;
}

/* the call on turned out to be encrypted: nothing of it that has not gone
 * out yet may: not in the jitter buffer, not on its way to RF (hs_air.h) */
static void call_crypt(void)
{
    c.crypt = c.quiet = 1;
    hsj_init(&nm->jb, nm->jb.len);
    if (hs_net_hooks && c.sound) {
        if (hs_net_hooks->cut)
            hs_net_hooks->cut();
        hs_net_hooks->end();
    }
    c.sound = 0;
    if (c.posting)
        c.pending = 1 << CALL_T_SRC | 1 << CALL_T_DST;
}

/* the call on is P25's or DMR's, begun before it said it is clear, and says
 * so now: a voice, if the channel is free for one (as in may_begin) */
static int call_clear(uint32_t now)
{
    if (!c.quiet)
        return 1;
    if (hs_net_hooks && hs_net_hooks->may && !hs_net_hooks->may(cur, c.stream, now))
        return 0;                       /* turned away, to its end */
    c.quiet = 0;
    return 1;
}

/* ---------------------------------------------------------- the networks */

/* the DMR call on goes on with this packet; 0: it ended without an end, the
 * packet is another call's (its stream, or in the same stream another
 * talker, or a header after a pause), which may begin */
static int dmr_goes_on(const struct hbp_dmrd *d, enum hs_dmr_kind r, uint32_t key, uint32_t now)
{
    if (key != c.stream)
        return 0;
    if ((r == HSD_HEADER || r == HSD_PI || r == HSD_VOICE) && (d->src != c.src || d->dst != c.dst || c.group != !d->priv))
        return 0;
    return !(c.crypt && r == HSD_HEADER && now - c.data_at >= HS_DG_GAP_MS);
}

static void dmr_in(const uint8_t *p, int n, uint32_t now)
{
    struct hs_dgate *g = &L->dg;
    uint32_t value = 0, key;
    struct hbp_dmrd d;
    enum hbp_kind k = hbp_parse(p, n, L->hb.id, &value, &d);
    enum hs_dmr_kind r;

    hbl_heard(&L->hb, now, k, value);
    if (k != HBP_DMRD || L->hb.state != HBL_LINKED || d.slot != L->slot)
        return;
    key = d.stream ? d.stream : 1;
    if (mine() && key != c.stream && !(c.quiet && (c.crypt || now - c.data_at >= HS_DG_GAP_MS)))
        return;                         /* another stream: the one playing keeps the floor */
    if (!mine() && gone_on(key, now))
        return;
    if (mine() && c.crypt && key == c.stream && g->stream != d.stream) {
        /* another stream is in the gate meanwhile: this one's end is all we want of it */
        uint8_t f[3][9];
        uint32_t s, t;
        int grp;

        c.data_at = now;
        if (hs_dmr_rx(d.burst, d.frame_type, d.dtype, f, &s, &t, &grp) == HSD_TERM)
            call_end(now);
        return;
    }
    if (!mine() && g->on && g->crypt < 0 && g->stream != d.stream && d.frame_type != HBP_FT_DATA_SYNC &&
        now - g->last_ms < HS_DG_GAP_MS)
        return;                         /* two at once, both joined late: one after the other */
    r = hs_dg_in(g, d.burst, d.frame_type, d.dtype, d.stream, d.src, d.dst, d.priv, now);
    if (r == HSD_OTHER)
        return;                         /* data: not a call, and nothing to one */
    if (mine() && !dmr_goes_on(&d, r, key, now)) {
        if (key != c.stream && now - c.data_at < HS_DG_GAP_MS && !(g->crypt == 0 && g->n))
            return;                     /* two at once: the first one stays shown until the other has a voice for us */
        if (key == c.stream && r == HSD_HEADER && g->crypt > 0) {       /* that header is a new call's own word */
            hs_dg_reset(g);
            r = hs_dg_in(g, d.burst, d.frame_type, d.dtype, d.stream, d.src, d.dst, d.priv, now);
        }
        call_end(now);
        if (c.quiet)
            call_done();
    }
    if (!mine()) {
        /* it begins with its first voice said to be clear; as encrypted when
           that is known; or shown only, once it ends or goes on with no word
           of it. (A header alone: a PI header may still follow it.) */
        if (!(g->crypt > 0 ? r != HSD_TERM || g->bursts :
              g->crypt == 0 ? g->n > 0 : g->bursts >= HS_DG_SHOW || (r == HSD_TERM && g->bursts)) ||
            !may_begin(d.stream, now)) {
            if (r == HSD_TERM)
                hs_dg_reset(g);
            else if (g->crypt == 0)
                g->n = 0;               /* turned away: what was held is never played */
            return;
        }
        c.src = d.src;                  /* the packet's own IDs: a late entry has them too */
        c.dst = d.dst;
        c.group = !d.priv;
        c.crypt = g->crypt > 0;
        format(c.call, sizeof c.call, "%s", "");
        format(c.room, sizeof c.room, "%s %lu", c.group ? "TG" : "ID", (unsigned long)d.dst);
        call_begin(now, key, 0);
    } else if (g->crypt > 0 && !c.crypt) {
        call_crypt();
    }
    c.data_at = now;
    hs_heard_touch(&nm->heard, 1, now / 1000);
    if (g->crypt == 0 && g->n) {
        if (call_clear(now)) {
            sound_on();
            for (int i = 0; i < g->n; i++)
                hsj_put(&nm->jb, g->f[i], now);
        }
        g->n = 0;
    }
    if (r == HSD_TERM) {
        if (c.quiet)
            refused_end();              /* perhaps turned away when it said it is clear */
        call_end(now);
        hs_dg_reset(g);
    }
}

static void ysf_in(const uint8_t *p, int n, uint32_t now)
{
    char room[YSFN_CALL + 1], src[11];
    struct ysfn_data d;
    enum ysfn_kind k = ysfn_parse(p, n, room, &d);
    uint8_t v[5][9];
    int hdr = 0, term = 0, got;
    uint32_t who;

    ysfl_heard(&L->ys, now, k, room);
    if (L->ys.state != YSFL_LINKED)
        return;
    if (k == YSFN_END) {
        if (mine())
            call_end(now);
        else
            refused_end();
        return;
    }
    if (k != YSFN_DATA)
        return;
    if (!mine()) {
        who = 1;                        /* it has no stream numbers: its talker's */
        for (int i = 0; i < (int)sizeof d.src && d.src[i]; i++)
            who = who * 31 + (uint8_t)d.src[i];
        if (gone_on(who, now) || !may_begin(1, now)) {
            if (d.end)
                refused_end();
            return;
        }
        hs_ysf_rx_reset(hs_ysf_rx_get());
        format(c.call, sizeof c.call, "%s", d.src);
        format(c.room, sizeof c.room, "%s", L->ys.room[0] ? L->ys.room : d.dst);
        c.src = c.dst = 0;
        c.group = 1;
        call_begin(now, who, 1);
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

    m17l_heard(&L->mk, now, k);
    if (k != M17N_STREAM || L->mk.state != M17L_LINKED)
        return;
    if (mine() && s.id != c.stream)
        return;
    if (!mine()) {
        char src[10];

        if (gone_on(s.id ? s.id : 1, now) || !may_begin(s.id, now))
            return;
        hs_m17_src(s.lich, src);
        format(c.call, sizeof c.call, "%s", src);
        format(c.room, sizeof c.room, "%c", L->mk.mod);
        c.src = c.dst = 0;
        c.group = 1;
        call_begin(now, s.id ? s.id : 1, 1);
    }
    hsj_put(&nm->jb, s.payload, now);
    hsj_put(&nm->jb, s.payload + 8, now);
    if (s.last)
        call_end(now);
}

/* ---- P25 / NXDN reflectors: a call gathered in the link's rg (hs_refl.h) until
 * its talker is known, then as any network's. A frame whose voice is not
 * known (NXDN, or a P25 record not as described) only shows who talks. */
static void refl_room(void)
{
    int net = L->net;

    if (c.dst || net == HSN_NXDN)
        format(c.room, sizeof c.room, "TG %lu", (unsigned long)c.dst);
    else
        format(c.room, sizeof c.room, "%s", "P25");
}

/* a voice frame of @bits as the library gives it, into the jitter buffer
 * as its codec's frames go there */
static void refl_frame(const uint8_t *v, int bits, uint32_t now)
{
    int net = L->net;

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

/* the held frames, now that they may be heard, or gone when they never may;
 * a P25 call that has not said which: still held (hs_refl.h) */
static void refl_held(uint32_t now)
{
    struct hs_rgate *g = &L->rg;

    if (L->net == HSN_P25 && g->crypt < 0)
        return;
    if (g->crypt != 1)
        for (int i = 0; i < g->n; i++)
            refl_frame(g->f[i], g->bits, now);
    g->n = 0;
}

/* what is gathered is a call: it begins, its held frames in at once */
static void refl_begin(uint32_t now)
{
    struct hs_rgate *g = &L->rg;

    c.src = g->src;
    c.dst = g->dst;
    c.group = L->net == HSN_P25 || g->group;
    c.crypt = g->crypt == 1;
    format(c.call, sizeof c.call, "%s", "");
    refl_room();
    call_begin(now, 1, 0);
    refl_held(now);
}

/* the talker or the talk group came after the call began */
static void refl_names(void)
{
    struct hs_rgate *g = &L->rg;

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
    struct hs_rgate *g = &L->rg;
    struct sbx_hsn_event ev;
    int k = is_p25 ? p25net_in(now, p, n, &ev) : nxdnnet_in(now, p, n, &ev);

    if (is_p25 ? p25net_state() != P25N_LINKED : nxdnnet_state() != NXDNN_LINKED)
        return;
    if (k != SBX_HSN_DATA)
        return;
    if (mine() && is_p25)
        hs_rg_gap(g, &ev, now - c.data_at);
    if (mine() && ev.source && c.src && ev.source != c.src) {
        call_end(now);                  /* another talker, the last one's end lost */
        hs_rg_reset(g);
    }
    if (!mine()) {
        if (gone_on(ev.source, now)) {
            if (ev.end)
                refused_end();
            return;
        }
        if (hs_rg_hold(g, &ev, now) != HSRG_BEGIN) {
            if (ev.end)
                refused_end();
            return;
        }
        if (!may_begin(1, now)) {       /* turned away: what was held is never played */
            hs_rg_reset(g);
            if (ev.end)
                refused_end();
            return;
        }
        refl_begin(now);
    } else {
        int v = hs_rg_voice(g, &ev);

        refl_names();
        if (g->crypt == 1) {
            if (!c.crypt)
                call_crypt();
            g->n = 0;
        } else {
            hs_rg_keep(g, &ev, v);
            if (is_p25 && g->crypt == 0 && !call_clear(now))
                g->n = 0;
            refl_held(now);
        }
    }
    c.data_at = now;
    hs_heard_touch(&nm->heard, 1, now / 1000);
    if (ev.end) {
        if (c.quiet)
            refused_end();              /* perhaps turned away when it said it is clear */
        call_end(now);
        hs_rg_reset(g);
    }
}

void hs_net_datagram(const uint8_t *p, int n, uint32_t now)
{
    int net = L->net;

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

/* a P25 or NXDN call whose name never came begins without, on any link */
static void refl_due(uint32_t now)
{
    int was = cur;

    for (int i = 0; i < HS_LINK_N; i++) {
        hs_net_select(i);
        if ((L->net != HSN_P25 && L->net != HSN_NXDN) || mine() || !hs_rg_due(&L->rg, now))
            continue;
        if (may_begin(1, now))
            refl_begin(now);
        else
            hs_rg_reset(&L->rg);        /* turned away, as in refl_in */
    }
    hs_net_select(was);
}

void hs_net_play(uint32_t now)
{
    uint8_t f[HS_FRAME_MAX + 1];
    enum hsj_out r;
    int net;

    refl_due(now);
    if (c.on && now - c.start_ms >= HS_NET_CALL_MAX_MS)
        call_long(now);
    net = call_net();
    /* a call with no frames (who is talking only): ended on the
     * network's stream-end or after it goes quiet, and its display closed */
    if ((net == HSN_P25 || net == HSN_NXDN || net == HSN_DMR) && !c.sound) {
        if (c.on && now - c.data_at >= MON_SILENT_MS) {
            call_end(now);
            hs_rg_reset(&nm->k[c.link].rg);
            hs_dg_reset(&nm->k[c.link].dg);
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
                hs_rg_reset(&nm->k[c.link].rg);
                hs_dg_reset(&nm->k[c.link].dg);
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
    char opts[sizeof s->hsx_opts + 1];
    struct hs_pass_got pw;
    struct hbp_config cfg;
    uint32_t id;

    *why = "";
    _Static_assert(HS_PASS_MIN >= LOG_SECRET_MIN, "a password log_secret would ignore");
    if (n != L->net) {                  /* another network: the old one let go */
        const char *w;

        hbl_want(&L->hb, 0, 0, "", "", 0);
        ysfl_want(&L->ys, 0, "");
        m17l_want(&L->mk, 0, "", 'A');
        if (L->net == HSN_P25)          /* (one session each in the library) */
            p25net_configure("", 0, &w);
        if (L->net == HSN_NXDN)
            nxdnnet_configure("", 0, 0, &w);
        if (mine())
            call_end(0);
        hs_rg_reset(&L->rg);
        hs_dg_reset(&L->dg);
        L->long_on = 0;
        L->net = n;
    }
    if (!call[0] && want) {
        *why = "no My Call (SET > My Station)";
        want = 0;
    }
    if (n == HSN_DMR) {
        id = hs_dmr_hotspot_id(s->dmr_id, s->hsx_essid <= 99 ? s->hsx_essid : 0);
        {                               /* only one that is this server's (hs_pass.h) */
            char host[sizeof s->hsx_host + 1];

            memcpy(host, s->hsx_host, sizeof s->hsx_host);
            host[sizeof s->hsx_host] = 0;
            hs_pass_pick(s, cur, hs_card_dmr_own(host), cur ? 0 : hs_card_dmr_plain(), &pw);
        }
        L->pass_from = pw.from;
        L->pass_bind = pw.bind;
        L->pass_srv = pw.srv;
        memcpy(opts, s->hsx_opts, sizeof s->hsx_opts);
        opts[sizeof s->hsx_opts] = 0;
        if (strcmp(pw.pass, L->pass_was)) {
            log_secret(LOG_SECRET_HOTSPOT + cur, pw.pass[0] ? pw.pass : 0);        /* never in the log (log.h) */
            memcpy(L->pass_was, pw.pass, sizeof L->pass_was);
        }
        if (want && !id) {
            *why = "no DMR ID (SET > My Station)";
            want = 0;
        } else if (want && !pw.pass[0]) {
            *why = pw.why;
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
        L->slot = s->hsx_slot == 1 ? 1 : 2;
        hbl_want(&L->hb, want, id, pw.pass, opts, &cfg);
        memset(&pw, 0, sizeof pw);
    } else if (n == HSN_YSF) {
        ysfl_want(&L->ys, want, call);
    } else if (n == HSN_M17) {
        m17l_want(&L->mk, want, call, s->hsx_mod >= 'A' && s->hsx_mod <= 'Z' ? (char)s->hsx_mod : 'A');
    } else if (n == HSN_P25) {
        p25net_configure(call, want, why);
    } else if (n == HSN_NXDN) {
        nxdnnet_configure(call, settings_hsx_tg_id(s), want, why);
    }
}

int hs_net_pass_going(const uint8_t *p, int n, uint32_t *srv)
{
    if (L->net != HSN_DMR || !L->pass_bind || n != HBP_RPTK_LEN || memcmp(p, "RPTK", 4))
        return PWF_NONE;
    *srv = L->pass_srv;
    return L->pass_from;
}

int hs_net_step(uint32_t now, int net_ok, uint8_t *out)
{
    int net = L->net;

    if (net == HSN_DMR)
        return hbl_step(&L->hb, now, net_ok, out);
    if (net == HSN_YSF)
        return ysfl_step(&L->ys, now, net_ok, out);
    if (net == HSN_M17)
        return m17l_step(&L->mk, now, net_ok, out);
    if (net == HSN_P25)
        return p25net_step(now, net_ok, out, HS_NET_OUT_MAX);
    if (net == HSN_NXDN)
        return nxdnnet_step(now, net_ok, out, HS_NET_OUT_MAX);
    return 0;
}

int hs_net_close_now(uint8_t *out)
{
    int n = 0, net = L->net;

    if (net == HSN_DMR)
        n = hbl_close_now(&L->hb, out);
    else if (net == HSN_YSF)
        n = ysfl_unlink_now(&L->ys, out);
    else if (net == HSN_M17)
        n = m17l_disc_now(&L->mk, out);
    else if (net == HSN_P25)
        n = p25net_close(out, HS_NET_OUT_MAX);
    else if (net == HSN_NXDN)
        n = nxdnnet_close(out, HS_NET_OUT_MAX);
    hs_rg_reset(&L->rg);
    hs_dg_reset(&L->dg);
    L->long_on = 0;
    if (c.link == cur) {
        if (c.on)
            call_end(0);
        call_done();
    }
    return n;
}

int hs_net_leave(int to, int moved, uint8_t *out)
{
    if (L->net == HSN_OFF || (to == L->net && !moved))
        return 0;
    return hs_net_close_now(out);
}

int hs_net_link(const char **why, uint32_t *retry_at)
{
    int st = 0, net = L->net;

    *why = "";
    *retry_at = 0;
    if (net == HSN_DMR) {
        st = L->hb.state == HBL_OFF ? 0 : L->hb.state == HBL_LINKED ? 2 : L->hb.state == HBL_WAITING ? 3 : 1;
        *why = L->hb.why ? L->hb.why : "";
        *retry_at = L->hb.retry_at;
    } else if (net == HSN_YSF) {
        st = L->ys.state == YSFL_OFF ? 0 : L->ys.state == YSFL_LINKED ? 2 : L->ys.state == YSFL_WAITING ? 3 : 1;
        *why = L->ys.why ? L->ys.why : "";
        *retry_at = L->ys.retry_at;
    } else if (net == HSN_M17) {
        st = L->mk.state == M17L_OFF ? 0 : L->mk.state == M17L_LINKED ? 2 : L->mk.state == M17L_WAITING ? 3 : 1;
        *why = L->mk.why ? L->mk.why : "";
        *retry_at = L->mk.retry_at;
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
    int net = L ? L->net : HSN_OFF;

    if (net == HSN_DMR)
        return L->hb.pings;
    if (net == HSN_YSF)
        return L->ys.polls;
    if (net == HSN_M17)
        return L->mk.pongs;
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

int hs_net_call_link(void)
{
    return hs_net_active() ? c.link : -1;
}

int hs_net_call_voice(int link)
{
    return hs_net_call_link() == link && !c.quiet;
}

void hs_net_where(char *out, int size)
{
    int net = L->net;

    if (net == HSN_YSF)
        format(out, size, "%s", L->ys.room[0] ? L->ys.room : "YSF");
    else if (net == HSN_M17)
        format(out, size, "M17 %c", L->mk.mod ? L->mk.mod : 'A');
    else if (net == HSN_DMR)
        format(out, size, "TS%d", L->slot);
    else if (net == HSN_P25)
        format(out, size, "%s", "P25");
    else if (net == HSN_NXDN)
        format(out, size, "TG %lu", (unsigned long)sbx_nxdn_talkgroup());
    else
        format(out, size, "%s", "");
}
