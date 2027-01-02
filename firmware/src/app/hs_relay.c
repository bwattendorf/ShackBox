/* The hotspot's RF -> network relay: see hs_relay.h */
#include "lib.h"
#include "call_rx.h"
#include "hs_core.h"
#include "nt_tx.h"
#include "hs_refl.h"
#include "hs_relay.h"

/* ------------------------------------------------------------ the tap's ring */

void hs_rf_ring_init(struct hs_rf_ring *r)
{
    memset(r, 0, sizeof *r);
}

int hs_rf_put(struct hs_rf_ring *r, int type, int a, uint32_t src, uint32_t dst, const uint8_t *d, int n)
{
    struct hs_rf_ev *e;

    if (r->wr - r->rd >= HS_RF_RING) {
        r->lost++;
        return 0;
    }
    e = &r->e[r->wr % HS_RF_RING];
    e->type = (uint8_t)type;
    e->a = (uint8_t)a;
    e->src = src;
    e->dst = dst;
    if (n < 0 || !d)
        n = 0;
    memset(e->d, 0, sizeof e->d);
    if (type == HSE_FRAME && a == HSC_IMBE && n == HS_IMBE_AIR) {
        hs_imbe_pack(d, e->d);          /* its errors corrected, as the network takes it */
        n = HS_IMBE_BITS;
    } else {
        if (n > HSE_DATA)
            n = HSE_DATA;
        if (n)
            memcpy(e->d, d, (unsigned)n);
    }
    e->n = (uint8_t)n;
    __asm__ volatile("" ::: "memory");  /* the event before the index */
    r->wr++;
    return 1;
}

int hs_rf_get(struct hs_rf_ring *r, struct hs_rf_ev *e)
{
    if (r->rd == r->wr)
        return 0;
    *e = r->e[r->rd % HS_RF_RING];
    __asm__ volatile("" ::: "memory");  /* the copy before the index */
    r->rd++;
    return 1;
}

/* ------------------------------------------------------------ the relay */

void hs_relay_init(struct hs_relay *r)
{
    memset(r, 0, sizeof *r);
    r->c.mode = -1;
}

/* a text field into @out (size @size): the printable characters, the
 * trailing spaces off (D-STAR's are padded to 8, YSF's to 10) */
static void field(char *out, int size, const uint8_t *d, int n)
{
    int k = 0;

    for (int i = 0; i < n && k < size - 1; i++)
        out[k++] = d[i] >= 0x20 && d[i] < 0x7F ? (char)d[i] : ' ';
    while (k > 0 && out[k - 1] == ' ')
        k--;
    out[k] = 0;
}

int hs_relay_ctx(const struct nt_tx_ctx *me, const struct hs_rf_call *c, struct nt_tx_ctx *out)
{
    *out = *me;
    memset(out->my, 0, sizeof out->my);
    memset(out->my2, 0, sizeof out->my2);
    out->priv = 0;
    if (!me->call[0])
        return HSW_NO_ID;               /* our own call: the gateway's name on every network */
    switch (me->net) {
    case HSN_DEXTRA:                    /* the speaker's MY */
        if (c->mode != HSM_DSTAR) {     /* transcoded: its call if it sent one, else ours */
            if (c->call[0])
                format(out->my, sizeof out->my, "%s", c->call);
            return HSW_OK;
        }
        if (!c->call[0])
            return HSW_NO_ID;
        format(out->my, sizeof out->my, "%s", c->call);
        format(out->my2, sizeof out->my2, "%s", c->sfx);
        return HSW_OK;
    case HSN_DMR:
        if (c->mode == HSM_DMR) {       /* the handheld's own IDs where it sent them */
            if (hs_dmr_id_ok(c->src))
                out->src = c->src;
            if (hs_dmr_id_ok(c->dst)) {
                out->dst = c->dst;
                out->priv = !c->group;
            }
        }                               /* cross-mode: ours (me) */
        return hs_dmr_id_ok(out->src) && hs_dmr_id_ok(out->dst) ? HSW_OK : HSW_NO_ID;
    case HSN_P25:                       /* 24-bit unit IDs, as DMR's; 16-bit talk groups */
        if (c->mode == HSM_P25) {
            if (!c->group && c->dst)
                return HSW_NO_ID;       /* unit to unit: a reflector has groups only */
            if (hs_dmr_id_ok(c->src))
                out->src = c->src;
            if (c->group && c->dst)
                out->dst = c->dst;
        }                               /* cross-mode: ours (me) */
        return hs_dmr_id_ok(out->src) && out->dst && out->dst <= 0xFFFFu ? HSW_OK : HSW_NO_ID;
    case HSN_YSF:
        if (c->mode == HSM_YSF && c->call[0])
            format(out->my, sizeof out->my, "%s", c->call);
        return HSW_OK;                  /* cross-mode: our call */
    case HSN_M17:
        if (c->mode != HSM_M17) {       /* transcoded: its call if it sent one, else ours */
            if (c->call[0])
                format(out->my, sizeof out->my, "%s", c->call);
            return HSW_OK;
        }
        if (!c->call[0])
            return HSW_NO_ID;
        format(out->my, sizeof out->my, "%s", c->call);
        return HSW_OK;
    }
    return HSW_NO_NET;
}

static void end_call(struct hs_relay *r, struct hs_floor *fl, uint32_t now, nt_send_fn send, void *arg)
{
    if (r->state == HSRL_SENDING) {
        nt_tx_end(&r->t, send, arg);
        hs_floor_end(fl, HS_SIDE_RF, now);
    }
    r->state = HSRL_IDLE;
}

/* the call's first frame (of @codec): out or not */
static void decide(struct hs_relay *r, const struct hs_cfg *cfg, int linked, struct hs_floor *fl, uint32_t now,
                   const struct nt_tx_ctx *me, uint32_t stream, int codec)
{
    struct hs_route rt = hs_route_rf(cfg, r->c.mode, linked);
    struct nt_tx_ctx x;
    int why = rt.why;

    /* the frames must be in the codec the route sends: the mode's own,
       or (transcoded) the network's, as the tap gave them */
    if (why == HSW_OK && codec != hs_codec_of(rt.how == HSR_TRANSCODE ? rt.to_mode : r->c.mode))
        why = rt.how != HSR_TRANSCODE || codec != hs_codec_of(r->c.mode) ? HSW_BAD_MODE
              : hs_relay_ctx(me, &r->c, &x) != HSW_OK ? HSW_NO_ID
              : hs_floor_owner(fl, now) == HS_SIDE_NET ? HSW_FLOOR : HSW_BAD_MODE;  /* why hs_relay_xc_want had it left */
    if (r->c.mode == HSM_DMR && r->c.crypt)
        why = HSW_PRIV;
    if (why == HSW_OK && rt.how == HSR_TRANSCODE && r->c.crypt)
        why = HSW_CRYPT;                /* its voice can not be decoded: noise to the network */
    if (why == HSW_OK)
        why = hs_relay_ctx(me, &r->c, &x);
    if (why == HSW_OK && !hs_floor_take(fl, HS_SIDE_RF, now))
        why = HSW_FLOOR;
    r->why = (uint8_t)why;
    if (why != HSW_OK) {
        r->state = HSRL_REFUSED;
        r->refused++;
        return;
    }
    r->to_mode = rt.to_mode;
    r->codec = (uint8_t)codec;
    r->xcoded = rt.how == HSR_TRANSCODE;
    if (r->xcoded)
        r->xcoded_calls++;
    nt_tx_begin(&r->t, &x, stream);
    r->frame_ms = now;
    r->state = HSRL_SENDING;
    r->sent++;
}

int hs_relay_event(struct hs_relay *r, const struct hs_rf_ev *e, const struct hs_cfg *cfg, int linked,
                   struct hs_floor *fl, uint32_t now, const struct nt_tx_ctx *me, uint32_t stream,
                   nt_send_fn send, void *arg)
{
    switch (e->type) {
    case HSE_BEGIN:
        end_call(r, fl, now, send, arg);        /* one before it with no end: over */
        memset(&r->c, 0, sizeof r->c);
        r->c.mode = (int8_t)hs_mode_of_call(e->a);
        r->tap_id = e->src;             /* the tap's number (hs_xcode.c), else 0 */
        r->state = HSRL_HEARD;
        r->calls++;
        return r->c.mode >= 0;
    case HSE_IDS:
        r->c.src = e->src;
        r->c.dst = e->dst;
        r->c.group = (e->a & CALL_GROUP) != 0;
        r->c.crypt |= (e->a & CALL_CRYPT) != 0;
        if (r->c.crypt && r->c.mode == HSM_DMR && (r->state == HSRL_HEARD || r->state == HSRL_SENDING)) {
            end_call(r, fl, now, send, arg);    /* no frame of it comes (modes/dmr.c): said now */
            r->state = HSRL_REFUSED;
            r->why = HSW_PRIV;
            r->refused++;
        }
        if (r->c.crypt && r->state == HSRL_SENDING && r->xcoded) {  /* found out after it began */
            end_call(r, fl, now, send, arg);
            r->state = HSRL_REFUSED;
            r->why = HSW_CRYPT;
            r->refused++;
        }
        return 0;
    case HSE_TEXT:
        if (e->a == CALL_T_SRC)
            field(r->c.call, sizeof r->c.call, e->d, e->n);
        else if (e->a == CALL_T_SFX)
            field(r->c.sfx, sizeof r->c.sfx, e->d, e->n);
        return 0;
    case HSE_FRAME:
        if (r->state == HSRL_SENDING && cfg->off_freq) {     /* tuned away during it: what comes now is another's */
            end_call(r, fl, now, send, arg);
            r->state = HSRL_REFUSED;
            r->why = HSW_OFF_FREQ;
            r->refused++;
        }
        if (r->state == HSRL_HEARD)
            decide(r, cfg, linked, fl, now, me, stream, e->a);  /* another codec than the route's: refused */
        if (r->state == HSRL_SENDING && e->a == r->codec) {
            nt_tx_frame(&r->t, e->d, send, arg);
            hs_floor_frame(fl, HS_SIDE_RF, now);
            r->frame_ms = now;
            r->frames++;
        }
        return 0;
    case HSE_END:
        end_call(r, fl, now, send, arg);
        return 0;
    case HSE_XFAIL:                     /* the transcoder could not start, or was too slow */
        if (r->state == HSRL_HEARD || r->state == HSRL_SENDING) {
            end_call(r, fl, now, send, arg);    /* what was sent ends cleanly */
            r->state = HSRL_REFUSED;
            r->why = e->a;
            r->refused++;
        }
        return 0;
    }
    return 0;
}

void hs_relay_lost(struct hs_relay *r, struct hs_floor *fl, uint32_t now, nt_send_fn send, void *arg)
{
    end_call(r, fl, now, send, arg);
}

int hs_relay_tick(struct hs_relay *r, struct hs_floor *fl, uint32_t now, int call_on, nt_send_fn send, void *arg)
{
    if (r->state != HSRL_SENDING || now - r->frame_ms < HS_FLOOR_LOST_MS)
        return 0;
    end_call(r, fl, now, send, arg);
    if (call_on)
        r->state = HSRL_HEARD;
    return 1;
}

void hs_relay_refuse(struct hs_relay *r, int why)
{
    if (r->state != HSRL_HEARD)
        return;
    r->state = HSRL_REFUSED;
    r->why = (uint8_t)why;
    r->refused++;
}

uint32_t hs_relay_xc_want(uint32_t want, const struct nt_tx_ctx *me, struct hs_floor *fl, uint32_t now)
{
    struct hs_rf_call c;
    struct nt_tx_ctx x;

    if (!(want & 0xFFu))
        return want;
    memset(&c, 0, sizeof c);
    c.mode = -1;                        /* another mode than the network's: its IDs ours */
    if (hs_relay_ctx(me, &c, &x) != HSW_OK || hs_floor_owner(fl, now) == HS_SIDE_NET)
        return want & ~0xFFFFu;
    return want;
}

uint32_t hs_relay_tap_stop(const struct hs_relay *r)
{
    return r->state == HSRL_REFUSED ? r->tap_id : 0;
}
