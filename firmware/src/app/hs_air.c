/* The hotspot's network -> RF path: see hs_air.h */
#include "chan_listen.h"
#include "lib.h"
#include "tx_guard.h"
#include "hotspot_tx.h"
#include "hs_core.h"
#include "hs_refl.h"
#include "hs_air.h"

/* the switch at power-on (hotspot_tx.h), then "hotspot lock|unlock": never saved */
static volatile int console_unlocked = GEN_TX_BENCH_HOTSPOT;

int hotspot_tx_unlocked(void)
{
    return console_unlocked == 1;
}

int hotspot_tx_unlock(int on, int allowed)
{
    if (!on) {
        console_unlocked = 0;
        return 0;
    }
    if (allowed != 1)
        return -1;
    console_unlocked = 1;
    return 0;
}

/* FM OUT's (hs_fm_out.h), on top of the one above: "hotspot fmlock|fmunlock" */
static volatile int fm_unlocked = HS_FM_OUT_BENCHED;

int hotspot_fm_unlocked(void)
{
    return fm_unlocked == 1;
}

int hotspot_fm_unlock(int on, int allowed)
{
    if (!on) {
        fm_unlocked = 0;
        return 0;
    }
    if (allowed != 1)
        return -1;
    fm_unlocked = 1;
    return 0;
}

const char *hs_air_why_text(int why)
{
    static const char *const t[HSA_WHY_N] = {
        [HSA_OK] = "",
        [HSA_ROUTE] = "not routed to RF",
        [HSA_TX_OFF] = "Transmit is OFF",
        [HSA_NO_FREQ] = "no hotspot FREQ set",
        [HSA_OFF_FREQ] = "the radio is not on the hotspot FREQ",
        [HSA_RADIO_MODE] = "the radio is not in the TX MODE",
        [HSA_RF_BUSY] = "receiving RF (half duplex)",
        [HSA_TERMINAL] = "Terminal is talking",
        [HSA_BUSY] = "another transmission",
        [HSA_FLOOR] = "the RF side has the channel",
        [HSA_REFUSED] = "refused by the transmit guard",
        [HSA_SENT] = "sent",
        [HSA_CUT] = "cut by the transmit guard",
        [HSA_STOPPED] = "stopped",
        [HSA_XC_MEM] = "no memory to transcode",
        [HSA_XC_SLOW] = "transcoding too slow",
        [HSA_NO_ID] = "no call or ID (SET > DV My Station)",
        [HSA_DUPLEX] = "a shift or split is on: simplex only",
        [HSA_VOIP] = "AllStarLink or EchoLink is on",
        [HSA_CHANNEL] = "the channel is not clear",
    };

    return why >= 0 && why < HSA_WHY_N ? t[why] : "?";
}

const char *hs_air_said(const struct hs_air *a, const char *guard)
{
    static const char *const id[HSM_N] = {
        [HSM_DSTAR] = "no MY CALL (SET > DV My Station)",
        [HSM_DMR] = "no DMR ID (SET > DV My Station)",
        [HSM_YSF] = "no MY CALL (SET > DV My Station)",
        [HSM_P25] = "no P25 ID (SET > DV My Station)",
        [HSM_NXDN] = "no NXDN ID (SET > DV My Station)",
        [HSM_M17] = "no MY CALL (SET > DV My Station)",
    };

    if (a->why == HSA_NO_ID && a->sub == HSM_FM)
        return "no MY CALL (SET > My Station)";
    if (a->why == HSA_NO_ID && a->sub < HSM_N)
        return id[a->sub];
    if (a->why == HSA_REFUSED && a->sub)
        return guard;
    if (a->why == HSA_ROUTE)
        return hs_why_text(a->route_why);
    return hs_air_why_text(a->why);
}

uint8_t hs_air_lacks(const char *my_call, uint32_t dmr, uint32_t nxdn, uint32_t p25)
{
    return (uint8_t)((my_call[0] ? 0 : HSM_BIT(HSM_DSTAR) | HSM_BIT(HSM_YSF) | HSM_BIT(HSM_M17)) |
                     (dmr ? 0 : HSM_BIT(HSM_DMR)) | (nxdn ? 0 : HSM_BIT(HSM_NXDN)) | (p25 ? 0 : HSM_BIT(HSM_P25)));
}

void hs_air_init(struct hs_air *a)
{
    int (*take)(int, uint8_t *) = a->feed.take;
    hs_air_xc_fn xc = a->xc;
    void *(*xc_take)(int, int) = a->xc_take;
    void (*xc_give)(void *) = a->xc_give;

    if (a->xc_mem && xc_give)
        xc_give(a->xc_mem);             /* (no call runs: init is before the voc task's use) */
    memset(a, 0, sizeof *a);
    a->feed.take = take;                /* the task's callbacks stay */
    a->xc = xc;
    a->xc_take = xc_take;
    a->xc_give = xc_give;
}

/* the hotspot task: the transcoder's memory back once the call is over and
 * the voc task is not inside hs_air_take (hs_air.h: voc_in) */
static void xc_give_back(struct hs_air *a)
{
    void *p = a->xc_mem;

    if (!p || a->state != HSA_IDLE)
        return;
    __asm__ volatile("" ::: "memory");  /* HSA_IDLE written before voc_in is read */
    if (a->voc_in)
        return;                         /* still in its last take: the next poll */
    a->xc_mem = 0;
    a->xc_pair = 0;
    if (a->xc_give)
        a->xc_give(p);
}

int hs_air_busy(const struct hs_air *a)
{
    return a->state != HSA_IDLE;
}

int hs_air_own_header(int src)
{
    return src == TXG_SRC_HOTSPOT;
}

/* @call as 8 characters and module @m ("W1BAW  B") */
static void rpt(char out[9], const char *call, char m)
{
    int i = 0;

    for (; i < 7 && call[i]; i++)
        out[i] = call[i];
    for (; i < 7; i++)
        out[i] = ' ';
    out[7] = m;
    out[8] = 0;
}

/* the channel let go */
static void over(struct hs_air *a, struct hs_floor *fl, int why, uint32_t now)
{
    a->state = HSA_IDLE;
    a->why = (uint8_t)why;
    hs_floor_end(fl, HS_SIDE_NET, now);
}

/* radio.c ends it, the voc task its terminator; or an ask not taken yet is gone */
static void let_go(const struct hs_air_ops *ops, const struct hs_air_radio *rd)
{
    ops->ask(0, TXG_SRC_HOTSPOT, rd->hz, rd->radio_mode);
}

static int refuse(struct hs_air *a, int why)
{
    a->why = (uint8_t)why;
    a->refused++;
    return why;
}

int hs_air_begin(struct hs_air *a, const struct hs_cfg *cfg, const struct hs_air_radio *rd, const struct hs_air_me *me,
                 struct hs_floor *fl, const struct hs_air_call *c, const struct hs_air_ops *ops, uint32_t now)
{
    struct hs_route r = hs_route_net(cfg);
    int s;

    if (a->state != HSA_IDLE)
        return HSA_BUSY;                /* one at a time: the one on goes on */
    xc_give_back(a);                    /* the last call's transcoder, if not given back yet */
    a->calls++;
    a->route_why = r.why;
    if (r.why != HSW_OK)
        return refuse(a, HSA_ROUTE);
    if (!ops->tx_enabled())
        return refuse(a, HSA_TX_OFF);
    if (!me->rx_hz)
        return refuse(a, HSA_NO_FREQ);
    if (me->lacks & HSM_BIT(r.to_mode)) {   /* before the channel and the transcoder are taken, and the radio asked */
        a->sub = r.to_mode;
        return refuse(a, HSA_NO_ID);
    }
    if (rd->hz != me->rx_hz)
        return refuse(a, HSA_OFF_FREQ);
    if (rd->mode != r.to_mode)
        return refuse(a, HSA_RADIO_MODE);
    if (r.to_mode == HSM_FM && rd->duplex)
        return refuse(a, HSA_DUPLEX);
    if (r.to_mode == HSM_FM && rd->voip)
        return refuse(a, HSA_VOIP);
    if (rd->rf_busy)
        return refuse(a, HSA_RF_BUSY);
    if (rd->nt_talking)
        return refuse(a, HSA_TERMINAL);
    if (rd->other_tx)
        return refuse(a, HSA_BUSY);
    if (rd->chan != CHAN_L_FREE)
        return refuse(a, HSA_CHANNEL);
    if (r.how == HSR_TRANSCODE) {       /* the transcoder's memory taken here, before any ask */
        int from = hs_codec_of(hs_net_voice(cfg->net, HS_FROM_NET)), to = hs_codec_of(r.to_mode);
        uint16_t pair = (uint16_t)(from << 8 | to);

        /* the last call's still held (the voc task was inside its last
           take, #107): the same codecs, so the same size: used again (the
           voc task sets it up afresh for the new a->calls; nothing here
           writes in it) */
        if (a->xc_mem && a->xc_pair == pair && a->xc) {
        } else if (!a->xc || !a->xc_take || a->xc_mem || !(a->xc_mem = a->xc_take(from, to))) {
            a->xc_refused++;
            return refuse(a, HSA_XC_MEM);
        }
        a->xc_pair = pair;
    }
    if (!hs_floor_take(fl, HS_SIDE_NET, now)) {
        xc_give_back(a);                /* still HSA_IDLE: back at once */
        return refuse(a, HSA_FLOOR);
    }
    /* the transmission's IDs (dv_feed.h) */
    {
        int (*take)(int, uint8_t *) = a->feed.take;

        memset(&a->feed, 0, sizeof a->feed);
        a->feed.take = take;
    }
    format(a->feed.my, sizeof a->feed.my, "%s", c->call);
    format(a->feed.my2, sizeof a->feed.my2, "%s", c->sfx);
    if (me->call[0]) {
        rpt(a->feed.rpt1, me->call, 'B');
        rpt(a->feed.rpt2, me->call, 'G');
    }
    a->feed.src_id = hs_dmr_id_ok(c->src) ? c->src : 0;
    a->feed.dst_id = hs_dmr_id_ok(c->dst) ? c->dst : 0;
    a->feed.priv = c->priv == 1;
    a->feed.cc = me->cc <= 15 ? me->cc : 1;
    a->codec = (uint8_t)hs_codec_of(r.to_mode);
    a->net_codec = (uint8_t)hs_codec_of(hs_net_voice(cfg->net, HS_FROM_NET));
    a->xc_on = r.how == HSR_TRANSCODE;
    a->xc_why = 0;
    a->xc_done = 0;
    a->fm_done = 0;
    if (a->xc_on)
        a->xcoded++;
    a->mode = r.to_mode;
    a->wr = a->rd = 0;
    a->cut = 0;
    a->net_ended = 0;
    a->why = HSA_OK;
    a->asked_ms = a->frame_ms = now;
    __asm__ volatile("" ::: "memory");  /* xc_mem and the rest before the state the voc task reads */
    a->state = HSA_ASKED;
    s = me->tot_s > 0 && me->tot_s < HS_AIR_ASK_MAX_S ? me->tot_s : HS_AIR_ASK_MAX_S;
    if (!ops->ask(s, TXG_SRC_HOTSPOT, rd->hz, rd->radio_mode)) {        /* radio.c and tx_guard decide */
        over(a, fl, HSA_BUSY, now);     /* another's request came in between: not over it */
        a->refused++;
        return HSA_BUSY;
    }
    return HSA_OK;
}

void hs_air_not_clear(struct hs_air *a)
{
    if (a->state == HSA_IDLE) {
        a->calls++;
        refuse(a, HSA_CHANNEL);
    }
}

void hs_air_frame(struct hs_air *a, const uint8_t *f, struct hs_floor *fl, uint32_t now)
{
    if ((a->state != HSA_ASKED && a->state != HSA_ON) || a->cut)
        return;
    a->frame_ms = now;
    hs_floor_frame(fl, HS_SIDE_NET, now);
    if (a->wr - a->rd >= HS_AIR_RING) {
        a->dropped++;
        return;
    }
    memcpy(a->ring[a->wr % HS_AIR_RING], f, a->net_codec == HSC_IMBE ? HS_AIR_NET_FRAME : HS_AIR_NET_9);
    __asm__ volatile("" ::: "memory");  /* the frame before the index */
    a->wr++;
    a->frames++;
}

void hs_air_end(struct hs_air *a)
{
    a->net_ended = 1;
}

void hs_air_cut(struct hs_air *a)
{
    /* a word, not the ring emptied: the voc task may be in the middle of
       taking a frame, and moves rd itself (hs_air_take looks again after) */
    a->cut = 1;
}

/* the ring's next frame into @f (HS_AIR_FRAME bytes) as the radio's codec
 * takes it: its bytes (the voc task; the ring is not empty) */
static int ring_get(struct hs_air *a, uint8_t *f)
{
    const uint8_t *r = a->ring[a->rd % HS_AIR_RING];
    int n = HS_AIR_NET_9;

    if (a->net_codec == HSC_IMBE) {
        hs_imbe_unpack(r, f);           /* its error correction put back */
        n = HS_AIR_FRAME;
    } else {
        memcpy(f, r, HS_AIR_NET_9);
    }
    __asm__ volatile("" ::: "memory");
    a->rd++;
    return n;
}

/* a transcoded call's next frame (the voc task) */
static int take_xc(struct hs_air *a, uint8_t *f)
{
    uint8_t in[HS_AIR_FRAME];
    int r, n;

    if (a->xc_why || !a->xc)
        return 0;                       /* stopped: hs_air_poll lets go */
    if (a->rd == a->wr) {
        if (a->net_ended && !a->xc_done) {      /* the end: the encoder's look-ahead out */
            r = a->xc(a, 0, 0, f);
            if (r > 0)
                return 1;
            a->xc_done = 1;
            return 0;
        }
        a->underruns++;
        return 0;
    }
    n = ring_get(a, in);
    r = a->xc(a, in, n, f);
    if (r < 0) {
        a->xc_why = (uint8_t)(-r == HSA_XC_MEM ? HSA_XC_MEM : HSA_XC_SLOW);
        return 0;
    }
    return r > 0;                       /* 0: the look-ahead (the mode sends its silence once) */
}

static int take_plain(struct hs_air *a, uint8_t *f)
{
    if (a->rd == a->wr) {
        a->underruns++;
        return 0;
    }
    ring_get(a, f);
    return 1;
}

int hs_air_take(struct hs_air *a, int codec, uint8_t *f)
{
    int r = 0;

    a->voc_in = 1;                      /* in before the state is looked at (xc_give_back) */
    __asm__ volatile("" ::: "memory");
    if (a->state != HSA_IDLE && !a->cut && codec == a->codec)
        r = a->xc_on ? take_xc(a, f) : take_plain(a, f);
    __asm__ volatile("" ::: "memory");
    if (a->cut)
        r = 0;                          /* cut in the middle of this take: not this one either */
    __asm__ volatile("" ::: "memory");
    a->voc_in = 0;
    return r;
}

void hs_air_poll(struct hs_air *a, const struct hs_cfg *cfg, const struct hs_air_radio *rd, const struct hs_air_me *me,
                 struct hs_floor *fl, const struct hs_air_ops *ops, uint32_t now)
{
    int mine = ops->keyed_src() == TXG_SRC_HOTSPOT, is_fm = a->mode == HSM_FM;
    int lost = now - a->frame_ms >= HS_FLOOR_LOST_MS;
    int stop = !ops->tx_enabled() || cfg->tx_unlocked != 1 || cfg->rf_tx != 1 || !cfg->on ||
               rd->mode != a->mode || rd->hz != me->rx_hz || (lost && !is_fm) ||
               (is_fm && (cfg->fm_unlocked != 1 || rd->voip)) ||
               a->cut ||                        /* its voice is not to be sent (hs_air_cut) */
               (a->xc_on && cfg->xcode != 1);   /* XCODE turned off during a transcoded call */

    xc_give_back(a);                    /* a call over (an earlier poll): its transcoder's memory back */

    /* FM OUT: the call sign goes out after the last frame, so the frames
       stopping are the call's end, not the transmission's (its own time asked
       for ends it in any case); the channel is ours until then */
    if (is_fm && a->state != HSA_IDLE) {
        if (lost)
            a->net_ended = 1;
        hs_floor_frame(fl, HS_SIDE_NET, now);
    }
    if (a->state == HSA_ASKED) {
        if (mine) {
            a->state = HSA_ON;          /* keyed now: on below */
            a->keyed++;
        } else if (stop || now - a->asked_ms >= HS_AIR_REFUSED_MS) {
            let_go(ops, rd);            /* an ask never taken can not key later */
            a->refused++;
            a->sub = !stop && ops->refused ? (uint8_t)ops->refused() : 0;
            over(a, fl, stop ? HSA_STOPPED : HSA_REFUSED, now);
            return;
        } else {
            return;
        }
    }
    if (a->state == HSA_ON) {
        if (!mine) {
            over(a, fl, HSA_CUT, now);
        } else if (stop) {
            let_go(ops, rd);
            a->state = HSA_ENDING;
            a->why = HSA_STOPPED;
        } else if (a->xc_on && a->xc_why) {     /* the transcoder stopped (memory, the CPU guard) */
            let_go(ops, rd);
            a->state = HSA_ENDING;
            a->why = a->xc_why;
        } else if (is_fm ? a->fm_done : a->net_ended && a->rd == a->wr && (!a->xc_on || a->xc_done)) {
            let_go(ops, rd);
            a->state = HSA_ENDING;
            a->why = HSA_SENT;
        }
    } else if (a->state == HSA_ENDING) {
        if (mine)
            let_go(ops, rd);            /* again, till it is off: the one before may be lost */
        else
            over(a, fl, a->why, now);
    } else if (a->state == HSA_IDLE && mine) {
        let_go(ops, rd);                /* keyed the very moment it was given up */
    }
}
