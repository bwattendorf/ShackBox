/* The hotspot's network -> RF path: see hs_air.h */
#include "lib.h"
#include "tx_guard.h"
#include "hotspot_tx.h"
#include "hs_core.h"
#include "hs_air.h"

static volatile int console_unlocked;   /* "hotspot unlock": never saved */

int hotspot_tx_unlocked(void)
{
    return GEN_TX_BENCH_HOTSPOT == 1 || console_unlocked == 1;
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
    };

    return why >= 0 && why < HSA_WHY_N ? t[why] : "?";
}

void hs_air_init(struct hs_air *a)
{
    int (*take)(int, uint8_t *) = a->feed.take;
    hs_air_xc_fn xc = a->xc;
    int (*xc_room)(int, int) = a->xc_room;

    memset(a, 0, sizeof *a);
    a->feed.take = take;                /* the task's callbacks stay */
    a->xc = xc;
    a->xc_room = xc_room;
}

int hs_air_busy(const struct hs_air *a)
{
    return a->state != HSA_IDLE;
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
    a->calls++;
    a->route_why = r.why;
    if (r.why != HSW_OK)
        return refuse(a, HSA_ROUTE);
    if (!ops->tx_enabled())
        return refuse(a, HSA_TX_OFF);
    if (!me->rx_hz)
        return refuse(a, HSA_NO_FREQ);
    if (rd->hz != me->rx_hz)
        return refuse(a, HSA_OFF_FREQ);
    if (rd->mode != r.to_mode)
        return refuse(a, HSA_RADIO_MODE);
    if (rd->rf_busy)
        return refuse(a, HSA_RF_BUSY);
    if (rd->nt_talking)
        return refuse(a, HSA_TERMINAL);
    if (rd->other_tx)
        return refuse(a, HSA_BUSY);
    if (r.how == HSR_TRANSCODE &&       /* the room asked before keying */
        (!a->xc || !a->xc_room || !a->xc_room(hs_codec_of(hs_net_mode(cfg->net)), hs_codec_of(r.to_mode))))
        return refuse(a, HSA_XC_MEM);
    if (!hs_floor_take(fl, HS_SIDE_NET, now))
        return refuse(a, HSA_FLOOR);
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
    a->net_codec = (uint8_t)hs_codec_of(hs_net_mode(cfg->net));
    a->xc_on = r.how == HSR_TRANSCODE;
    a->xc_why = 0;
    a->xc_done = 0;
    if (a->xc_on)
        a->xcoded++;
    a->mode = r.to_mode;
    a->wr = a->rd = 0;
    a->net_ended = 0;
    a->why = HSA_OK;
    a->asked_ms = a->frame_ms = now;
    a->state = HSA_ASKED;
    s = me->tot_s > 0 && me->tot_s < HS_AIR_ASK_MAX_S ? me->tot_s : HS_AIR_ASK_MAX_S;
    ops->ask(s, TXG_SRC_HOTSPOT);       /* radio.c and tx_guard decide */
    return HSA_OK;
}

void hs_air_frame(struct hs_air *a, const uint8_t *f, struct hs_floor *fl, uint32_t now)
{
    if (a->state != HSA_ASKED && a->state != HSA_ON)
        return;
    a->frame_ms = now;
    hs_floor_frame(fl, HS_SIDE_NET, now);
    if (a->wr - a->rd >= HS_AIR_RING) {
        a->dropped++;
        return;
    }
    memcpy(a->ring[a->wr % HS_AIR_RING], f, 9);
    __asm__ volatile("" ::: "memory");  /* the frame before the index */
    a->wr++;
    a->frames++;
}

void hs_air_end(struct hs_air *a)
{
    a->net_ended = 1;
}

/* a transcoded call's next frame (the voc task) */
static int take_xc(struct hs_air *a, uint8_t *f)
{
    uint8_t in[9];
    int r;

    if (a->xc_why || !a->xc)
        return 0;                       /* stopped: hs_air_poll lets go */
    if (a->rd == a->wr) {
        if (a->net_ended && !a->xc_done) {      /* the end: the encoder's look-ahead out */
            r = a->xc(a, 0, f);
            if (r > 0)
                return 1;
            a->xc_done = 1;
            return 0;
        }
        a->underruns++;
        return 0;
    }
    memcpy(in, a->ring[a->rd % HS_AIR_RING], 9);
    __asm__ volatile("" ::: "memory");
    a->rd++;
    r = a->xc(a, in, f);
    if (r < 0) {
        a->xc_why = (uint8_t)(-r == HSA_XC_MEM ? HSA_XC_MEM : HSA_XC_SLOW);
        return 0;
    }
    return r > 0;                       /* 0: the look-ahead (the mode sends its silence once) */
}

int hs_air_take(struct hs_air *a, int codec, uint8_t *f)
{
    if (a->state == HSA_IDLE || codec != a->codec)
        return 0;
    if (a->xc_on)
        return take_xc(a, f);
    if (a->rd == a->wr) {
        a->underruns++;
        return 0;
    }
    memcpy(f, a->ring[a->rd % HS_AIR_RING], 9);
    __asm__ volatile("" ::: "memory");
    a->rd++;
    return 1;
}

static void over(struct hs_air *a, struct hs_floor *fl, int why, uint32_t now)
{
    a->state = HSA_IDLE;
    a->why = (uint8_t)why;
    hs_floor_end(fl, HS_SIDE_NET, now);
}

void hs_air_poll(struct hs_air *a, const struct hs_cfg *cfg, const struct hs_air_radio *rd, const struct hs_air_me *me,
                 struct hs_floor *fl, const struct hs_air_ops *ops, uint32_t now)
{
    int mine = ops->keyed_src() == TXG_SRC_HOTSPOT;
    int stop = !ops->tx_enabled() || cfg->tx_unlocked != 1 || cfg->rf_tx != 1 || !cfg->on ||
               rd->mode != a->mode || rd->hz != me->rx_hz || now - a->frame_ms >= HS_FLOOR_LOST_MS;

    if (a->state == HSA_ASKED) {
        if (mine) {
            a->state = HSA_ON;          /* keyed now: on below */
            a->keyed++;
        } else if (stop || now - a->asked_ms >= HS_AIR_REFUSED_MS) {
            ops->ask(0, TXG_SRC_HOTSPOT);       /* an ask never taken can not key later */
            a->refused++;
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
            ops->ask(0, TXG_SRC_HOTSPOT);       /* radio.c ends it, the voc task its terminator */
            a->state = HSA_ENDING;
            a->why = HSA_STOPPED;
        } else if (a->xc_on && a->xc_why) {     /* the transcoder stopped (memory, the CPU guard) */
            ops->ask(0, TXG_SRC_HOTSPOT);
            a->state = HSA_ENDING;
            a->why = a->xc_why;
        } else if (a->net_ended && a->rd == a->wr && (!a->xc_on || a->xc_done)) {
            ops->ask(0, TXG_SRC_HOTSPOT);
            a->state = HSA_ENDING;
            a->why = HSA_SENT;
        }
    } else if (a->state == HSA_ENDING && !mine) {
        over(a, fl, a->why, now);
    }
}
