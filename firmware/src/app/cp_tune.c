/* A code plug channel picked: see cp_tune.h */
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "cp_tune.h"
#include "duplex.h"
#include "dv_cs.h"
#include "dv_filter.h"
#include "dv_tx.h"
#include "gen_tx.h"
#include "radio.h"
#include "settings.h"
#include "tone_sql.h"
#include "tx_guard.h"
#include "txfreq.h"

/* what a pick writes to the settings, all at once (put_all) */
struct save {
    const struct sbx_cp_channel *c;
    struct tone_cfg tone;               /* FM's tone (tone_set) */
    struct dv_filter f;                 /* the receive filters (dv) */
    char ur[DV_CS_LEN + 1], r1[DV_CS_LEN + 1], r2[DV_CS_LEN + 1];
    uint8_t tone_set, dv, ur_set, rpt_set, ran;
    uint8_t rx_only;                    /* the channel receive only already, before the DV parts */
    unsigned ns;                        /* the DV parts out of the radio's range (put_all) */
};

/* ---- the shift: DUP-/DUP+ with the channel's own offset, else SPLIT */

static void set_shift(const struct sbx_cp_channel *c, int rx_only_ch, unsigned *ns)
{
    txfreq_set_split(0);
    duplex_set(DUP_SIMPLEX);
    duplex_set_channel(c->rx_hz, c->rx_hz);     /* the channel's own: no Auto Repeater shift on it */
    if (!rx_only_ch && c->tx_hz != c->rx_hz) {
        if (duplex_mode_ok(c->mode) && duplex_set_channel(c->rx_hz, c->tx_hz) == 0)
            duplex_set(c->tx_hz > c->rx_hz ? DUP_PLUS : DUP_MINUS);
        else if (txfreq_set_split_hz(c->tx_hz) == 0)
            txfreq_set_split(1);        /* the TX frequency: tx_guard and txfreq_plan check it at key-up */
        else
            *ns |= CPT_N_SHIFT;         /* left simplex: the channel receive only */
    }
}

/* ---- FM's tone: 1 and *@t, or 0 and said */

static int ctcss_index(int dhz)
{
    for (int i = 0; i < TONE_CTCSS_N; i++)
        if (tone_ctcss_dhz[i] == dhz)
            return i;
    return -1;
}

static int plan_tone(const struct sbx_cp_channel *c, struct tone_cfg *t, unsigned *ns)
{
    int tx = c->tx_sq_kind, rx = c->rx_sq_kind;

    *t = radio_tone;
    if (tx == SBX_CP_SQ_DCS || (tx == SBX_CP_SQ_NONE && rx == SBX_CP_SQ_DCS)) {
        const int dcs = tx == SBX_CP_SQ_DCS ? c->tx_sq_value : c->rx_sq_value;

        if (tone_dcs_index(dcs) < 0) {
            *ns |= CPT_N_TONE;
            return 0;
        }
        t->mode = TONE_DTCS;            /* one code serves both ways, as the radio has it */
        t->dcs = dcs;
        t->dcs_inv = tx == SBX_CP_SQ_DCS ? c->tx_sq_inv != 0 : c->rx_sq_inv != 0;
        if ((tx == SBX_CP_SQ_DCS && rx != SBX_CP_SQ_NONE &&
             (rx != SBX_CP_SQ_DCS || c->rx_sq_value != dcs || (c->rx_sq_inv != 0) != t->dcs_inv)))
            *ns |= CPT_N_TONE;
    } else if (tx == SBX_CP_SQ_TONE || rx == SBX_CP_SQ_TONE) {
        int k = ctcss_index(tx == SBX_CP_SQ_TONE ? c->tx_sq_value : c->rx_sq_value);

        if (k < 0) {
            *ns |= CPT_N_TONE;
            return 0;
        }
        t->ctcss = k;
        /* the tone sent alone (TONE), or listened for as well (TSQL: the
         * radio has one tone for both) */
        t->mode = rx == SBX_CP_SQ_TONE ? TONE_TSQL : TONE_TONE;
        if (tx == SBX_CP_SQ_TONE && rx == SBX_CP_SQ_TONE && c->rx_sq_value != c->tx_sq_value)
            *ns |= CPT_N_TONE;
        if (rx == SBX_CP_SQ_DCS)
            *ns |= CPT_N_TONE;
    } else {
        t->mode = TONE_OFF;
    }
    return 1;
}

/* ---- the DV modes */

/* the receive filters for @c, from those in force: 1, or 0 not a DV mode */
static int plan_filter(const struct sbx_cp_channel *c, struct dv_filter *f)
{
    *f = dv_filter;
    switch (c->mode) {
    case RADIO_DMR:
        if (c->code_a <= DV_TX_DMR_CC_MAX)
            f->dmr_cc = c->code_a;
        f->dmr_ts = c->code_b == 1 || c->code_b == 2 ? c->code_b : 0;
        return 1;
    case RADIO_YSF:
        if (c->code_b <= DV_TX_YSF_DGID_MAX)
            f->ysf_dgid = c->code_b;    /* 0 listens for all */
        return 1;
    case RADIO_P25:
        if (c->nac <= DV_TX_P25_NAC_MAX)
            f->p25_nac = c->nac;
        return 1;
    case RADIO_NXDN48:
    case RADIO_NXDN96:
        if (c->code_a <= DV_TX_NXDN_RAN_MAX)
            f->nxdn_ran = c->code_a;    /* 0 any */
        return 1;
    case RADIO_M17:
        if (c->code_a <= DV_TX_M17_CAN_MAX)
            f->m17_can = c->code_a;
        return 1;
    default:
        return 0;
    }
}

/* @f to @v: 0, or CPT_N_DV */
static unsigned dv_set(struct dv_tx_cfg *t, int f, uint32_t v)
{
    return dv_tx_set(t, f, v) ? CPT_N_DV : 0;
}

/* the transmit settings for @c into @t; what could not be set. A
 * destination missing (or one the radio does not have) is not set: the
 * last channel's would stay, so the channel is receive only */
static unsigned dv_apply(const struct sbx_cp_channel *c, struct dv_tx_cfg *t)
{
    int group = c->dest_kind == SBX_CP_KIND_GROUP, priv = c->dest_kind == SBX_CP_KIND_PRIVATE;
    unsigned ns = 0;

    switch (c->mode) {
    case RADIO_DMR:
        ns |= dv_set(t, DVTX_F_DMR_CC, c->code_a);
        if (group || priv) {
            ns |= dv_set(t, DVTX_F_DMR_TG, group ? c->dest_id : t->dmr_tg);
            ns |= dv_set(t, DVTX_F_DMR_CONTACT, priv ? c->dest_id : 0);
        } else {
            ns |= CPT_N_DV;             /* none, or All Call: not one of the radio's */
        }
        break;
    case RADIO_YSF:
        ns |= dv_set(t, DVTX_F_YSF_DGID, c->code_a);
        break;
    case RADIO_P25:
        ns |= dv_set(t, DVTX_F_P25_NAC, c->nac);
        ns |= group ? dv_set(t, DVTX_F_P25_TG, c->dest_id) : CPT_N_DV;
        break;
    case RADIO_NXDN48:
    case RADIO_NXDN96:
        ns |= dv_set(t, DVTX_F_NXDN_RAN, c->code_a);
        ns |= group ? dv_set(t, DVTX_F_NXDN_GRP, c->dest_id) : CPT_N_DV;
        break;
    case RADIO_M17:
        ns |= dv_set(t, DVTX_F_M17_CAN, c->code_a);
        if (c->dest_kind == SBX_CP_KIND_CALL)
            ns |= dv_tx_set_text(t, DVTX_F_M17_DST, c->dest_text) ? CPT_N_DV : 0;
        else if (c->dest_kind == SBX_CP_KIND_ALL || c->dest_kind == SBX_CP_KIND_NONE)
            ns |= dv_tx_set_text(t, DVTX_F_M17_DST, "") ? CPT_N_DV : 0;    /* ALL */
        else
            ns |= CPT_N_DV;             /* a reflector: the hotspot's, not a call's */
        break;
    }
    return ns;
}

/* D-STAR: UR from the channel's call or reflector (+ module + 'L', the
 * link command), RPT1 and RPT2 as written (none: simplex) */
static void plan_route(const struct sbx_cp_channel *c, struct save *v, unsigned *ns)
{
    char in[DV_CS_LEN + 1];
    int ok;

    if (c->dest_kind == SBX_CP_KIND_REFLECTOR) {
        int n = 0;

        while (c->dest_text[n] && c->dest_text[n] != ' ' && n < 7)
            n++;
        ok = n >= 1 && n <= 6 && c->module >= 'A' && c->module <= 'Z';
        if (ok) {
            format(in, sizeof in, "%6s%cL", "", c->module);     /* 6 blanks, the module, L */
            memcpy(in, c->dest_text, (unsigned)n);
            ok = !dv_cs_take(DV_CS_UR, in, v->ur);
        }
    } else if (c->dest_kind == SBX_CP_KIND_CALL || c->dest_text[0]) {
        ok = !dv_cs_take(DV_CS_UR, c->dest_text, v->ur);
    } else {
        ok = !dv_cs_take(DV_CS_UR, "CQCQCQ", v->ur);
    }
    v->ur_set = (uint8_t)ok;
    v->rpt_set = !dv_cs_take(DV_CS_R1, c->rpt1, v->r1) && !dv_cs_take(DV_CS_R2, c->rpt2, v->r2) &&
                 !dv_cs_pair(v->r1, v->r2);
    if (!v->ur_set || !v->rpt_set)
        *ns |= CPT_N_ROUTE;
}

/* a D-STAR field (8 characters, NUL padded) */
static void put_cs(char *to, const char *v)
{
    int i = 0;

    for (; i < DV_CS_LEN && v[i]; i++)
        to[i] = v[i];
    for (; i < DV_CS_LEN; i++)
        to[i] = 0;
}

/* settings_update's: everything the pick saves, at once */
static int put_all(struct settings *s, void *arg)
{
    struct save *v = arg;

    v->ran = 1;
    duplex_store(s);                    /* DUP; the operator's offsets as they were, never the channel's */
    txfreq_store(s);
    if (v->tone_set)
        tone_cfg_store(&v->tone, &s->tone_mode, &s->tone_ctcss, &s->tone_dcs, &s->tone_dcs_inv);
    if (v->dv) {
        struct dv_tx_cfg t;

        dv_tx_load(&t, s);
        v->ns |= dv_apply(v->c, &t);
        dv_tx_store(&t, s);
        dvf_store(&v->f, s);
    }
    if (v->ur_set)
        put_cs(s->dv_ur, v->ur);
    if (v->rpt_set) {
        put_cs(s->dv_r1, v->r1);
        put_cs(s->dv_r2, v->r2);
    }
    if (v->rx_only || v->ns)            /* the lock with the frequency: never the one saved without the other */
        s->cp_lock_hz = v->c->rx_hz;    /* (cp_tune_watch puts it right if the radio does not go there) */
    return 1;
}

int cp_tune_keying(void)
{
    return radio_tx.on || radio_tx_hold || radio_want_tx > 0 || gen_tx_now() != 0;
}

int cp_tune(const struct sbx_cp_channel *c, unsigned *not_set)
{
    uint32_t hz = c->rx_hz;
    int mode = c->mode, rx_only_ch = (c->flags & SBX_CP_FLAG_TX_OFF) || !c->tx_hz;
    int narrow = (c->flags & SBX_CP_FLAG_NARROW) != 0;
    unsigned ns = 0;
    struct save v;

    if (not_set)
        *not_set = 0;
    if (cp_tune_keying())
        return -2;                      /* nothing changed under a transmission */
    if (tx_guard_cp_waiting())
        return -3;                      /* the last pick not carried out yet */
    if (!radio_can_tune(hz) || !radio_mode_ok(mode, hz))
        return -1;
    /* first: every key-up refused from here until the radio is on the
     * channel (and there after, if receive only) */
    tx_guard_cp_pick(hz, rx_only_ch);
    memset(&v, 0, sizeof v);
    v.c = c;
    set_shift(c, rx_only_ch, &ns);
    if (mode == RADIO_FM)
        v.tone_set = (uint8_t)plan_tone(c, &v.tone, &ns);
    if (mode == RADIO_DV)
        plan_route(c, &v, &ns);
    else
        v.dv = (uint8_t)plan_filter(c, &v.f);
    if (mode == RADIO_FM && narrow && radio_filter_count(RADIO_FM) < 2)
        ns |= CPT_N_NARROW;
    v.rx_only = rx_only_ch || (ns & CPT_N_PARTS);
    settings_update(put_all, &v);
    if (v.ran) {
        ns |= v.ns;
        if (v.tone_set)
            radio_tone = v.tone;        /* in force, as the radio's tone page sets it */
        if (v.dv)
            dv_filter = v.f;            /* the receivers', as SET > DV Modes sets them */
    } else {                            /* the settings held: none of it in force */
        ns |= (v.tone_set ? CPT_N_TONE : 0) | (v.dv ? CPT_N_DV : 0) | (mode == RADIO_DV ? CPT_N_ROUTE : 0);
    }
    if (!rx_only_ch && (ns & CPT_N_PARTS)) {
        rx_only_ch = 1;                    /* not as the channel says: receive only, before the radio goes there */
        tx_guard_cp_pick(hz, 1);
    }
    if (!rx_only_ch && tx_guard_cp_lock() == hz)
        ns |= CPT_STILL;                /* a receive-only lock's frequency stays so */
    taskENTER_CRITICAL();               /* the request and its number together (tx_guard_cp_asked) */
    radio_request(hz, mode);
    tx_guard_cp_asked(radio_want_seq);
    taskEXIT_CRITICAL();
    if (mode == RADIO_FM && radio_filter_count(RADIO_FM) >= 2)
        radio_want_filter = narrow ? 1 : 0;     /* FIL2: FM-N; after the mode */
    if (rx_only_ch)
        ns |= CPT_RX_ONLY;
    if (not_set)
        *not_set = ns;
    return 0;
}

int cp_tune_unlock(struct cp_unlock *u, uint32_t now_ms)
{
    uint32_t hz = tx_guard_cp_lock(), since = now_ms - u->at;
    int again = u->hz && u->hz == hz;

    u->at = now_ms;
    u->hz = hz;
    if (!hz)
        return CPU_NONE;
    if (!again || since < CP_UNLOCK_MIN_MS || since > CP_UNLOCK_MAX_MS)
        return CPU_AGAIN;               /* the first touch, or a run of quick ones: another asked */
    u->hz = 0;
    return tx_guard_cp_unlock() ? CPU_BUSY : CPU_DONE;
}

void cp_tune_load(const struct settings *s)
{
    tx_guard_cp_restore(s->cp_lock_hz);
}

static int put_lock(struct settings *s, void *arg)
{
    uint32_t hz = *(const uint32_t *)arg;

    if (s->cp_lock_hz == hz)
        return 0;
    s->cp_lock_hz = hz;
    return 1;
}

void cp_tune_watch(void)
{
    uint32_t saved_hz, hz;

    if (tx_guard_cp_waiting())
        return;                         /* the pick's own, not carried out yet (put_all) */
    hz = tx_guard_cp_lock();
    /* against the settings themselves, not what was last put there: a task
       saving an older copy of them over it is put right too */
    settings_read(offsetof(struct settings, cp_lock_hz), &saved_hz, sizeof saved_hz);
    if (saved_hz != hz)
        settings_update(put_lock, &hz);
}
