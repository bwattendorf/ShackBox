/* A code plug channel picked: see cp_tune.h */
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "cp_tune.h"
#include "duplex.h"
#include "dv_cs.h"
#include "dv_filter.h"
#include "dv_tx.h"
#include "radio.h"
#include "radio_ui.h"
#include "settings.h"
#include "tone_sql.h"
#include "tx_guard.h"
#include "txfreq.h"

/* MENU > CS's field saved (cs_ui.c; its header is the page's) */
void cs_save(int f, const char *v);

/* the receive-only channel's frequency (0 none), and whether the radio
 * has been asked for it since: let go only after that, so a pick is not
 * let go before its own radio_request */
static uint32_t lock_hz;
static uint8_t lock_seen;

/* ---- the shift */

static void set_shift(const struct sbx_cp_channel *c, int tx_off, unsigned *ns)
{
    struct settings s;
    int mode = c->mode, want = DUP_SIMPLEX, from_auto = 0;

    txfreq_set_split(0);
    duplex_set(DUP_SIMPLEX);
    if (!tx_off && c->tx_hz != c->rx_hz) {
        uint32_t d = c->tx_hz > c->rx_hz ? c->tx_hz - c->rx_hz : c->rx_hz - c->tx_hz;
        int band = duplex_band(c->rx_hz);

        if (duplex_mode_ok(mode) && band >= 0 && d % DUP_OFFSET_STEP == 0 && d <= duplex_offset_max(band) &&
            duplex_set_offset(band, d) == 0) {
            want = c->tx_hz > c->rx_hz ? DUP_PLUS : DUP_MINUS;
            duplex_set(want);
        } else if (txfreq_set_split_hz(c->tx_hz) == 0) {
            txfreq_set_split(1);        /* the TX frequency: tx_guard and txfreq_plan check it at key-up */
        } else {
            *ns |= CPT_N_SHIFT;
        }
    }
    if (want == DUP_SIMPLEX && !txfreq_split() && duplex_dir_at(mode, c->rx_hz, &from_auto) != DUP_SIMPLEX &&
        from_auto)
        *ns |= CPT_N_AUTO;
    settings_get(&s);
    duplex_store(&s);
    txfreq_store(&s);
    settings_set(&s);
}

/* ---- FM's tone */

static int ctcss_index(int dhz)
{
    for (int i = 0; i < TONE_CTCSS_N; i++)
        if (tone_ctcss_dhz[i] == dhz)
            return i;
    return -1;
}

static void set_tone(const struct sbx_cp_channel *c, unsigned *ns)
{
    struct tone_cfg t = radio_tone;
    int tx = c->tx_sq_kind, rx = c->rx_sq_kind;

    if (tx == SBX_CP_SQ_DCS || (tx == SBX_CP_SQ_NONE && rx == SBX_CP_SQ_DCS)) {
        const int dcs = tx == SBX_CP_SQ_DCS ? c->tx_sq_value : c->rx_sq_value;

        if (tone_dcs_index(dcs) < 0) {
            *ns |= CPT_N_TONE;
            return;
        }
        t.mode = TONE_DTCS;             /* one code serves both ways, as the radio has it */
        t.dcs = dcs;
        t.dcs_inv = tx == SBX_CP_SQ_DCS ? c->tx_sq_inv != 0 : c->rx_sq_inv != 0;
        if ((tx == SBX_CP_SQ_DCS && rx != SBX_CP_SQ_NONE &&
             (rx != SBX_CP_SQ_DCS || c->rx_sq_value != dcs || (c->rx_sq_inv != 0) != t.dcs_inv)))
            *ns |= CPT_N_TONE;
    } else if (tx == SBX_CP_SQ_TONE || rx == SBX_CP_SQ_TONE) {
        int k = ctcss_index(tx == SBX_CP_SQ_TONE ? c->tx_sq_value : c->rx_sq_value);

        if (k < 0) {
            *ns |= CPT_N_TONE;
            return;
        }
        t.ctcss = k;
        /* the tone sent alone (TONE), or listened for as well (TSQL: the
         * radio has one tone for both) */
        t.mode = rx == SBX_CP_SQ_TONE ? TONE_TSQL : TONE_TONE;
        if (tx == SBX_CP_SQ_TONE && rx == SBX_CP_SQ_TONE && c->rx_sq_value != c->tx_sq_value)
            *ns |= CPT_N_TONE;
        if (rx == SBX_CP_SQ_DCS)
            *ns |= CPT_N_TONE;
    } else {
        t.mode = TONE_OFF;
    }
    radio_ui_tone_save(&t);
}

/* ---- the DV modes */

/* @f to @v, or said */
static void dv_set(struct dv_tx_cfg *t, int f, uint32_t v, unsigned *ns)
{
    if (dv_tx_set(t, f, v))
        *ns |= CPT_N_DV;
}

static void set_dv(const struct sbx_cp_channel *c, unsigned *ns)
{
    struct settings s;
    struct dv_tx_cfg t;
    struct dv_filter f = dv_filter;
    int group = c->dest_kind == SBX_CP_KIND_GROUP, priv = c->dest_kind == SBX_CP_KIND_PRIVATE;

    settings_get(&s);
    dv_tx_load(&t, &s);
    switch (c->mode) {
    case RADIO_DMR:
        dv_set(&t, DVTX_F_DMR_CC, c->code_a, ns);
        if (group || priv) {
            dv_set(&t, DVTX_F_DMR_TG, group ? c->dest_id : t.dmr_tg, ns);
            dv_set(&t, DVTX_F_DMR_CONTACT, priv ? c->dest_id : 0, ns);
        } else if (c->dest_kind != SBX_CP_KIND_NONE) {
            *ns |= CPT_N_DV;            /* All Call: not one of the radio's */
        }
        if (c->code_a <= DV_TX_DMR_CC_MAX)
            f.dmr_cc = c->code_a;
        f.dmr_ts = c->code_b == 1 || c->code_b == 2 ? c->code_b : 0;
        break;
    case RADIO_YSF:
        dv_set(&t, DVTX_F_YSF_DGID, c->code_a, ns);
        if (c->code_b <= DV_TX_YSF_DGID_MAX)
            f.ysf_dgid = c->code_b;     /* 0 listens for all */
        break;
    case RADIO_P25:
        dv_set(&t, DVTX_F_P25_NAC, c->nac, ns);
        if (group)
            dv_set(&t, DVTX_F_P25_TG, c->dest_id, ns);
        else if (c->dest_kind != SBX_CP_KIND_NONE)
            *ns |= CPT_N_DV;
        if (c->nac <= DV_TX_P25_NAC_MAX)
            f.p25_nac = c->nac;
        break;
    case RADIO_NXDN48:
    case RADIO_NXDN96:
        dv_set(&t, DVTX_F_NXDN_RAN, c->code_a, ns);
        if (group)
            dv_set(&t, DVTX_F_NXDN_GRP, c->dest_id, ns);
        else if (c->dest_kind != SBX_CP_KIND_NONE)
            *ns |= CPT_N_DV;
        if (c->code_a <= DV_TX_NXDN_RAN_MAX)
            f.nxdn_ran = c->code_a;     /* 0 any */
        break;
    case RADIO_M17:
        dv_set(&t, DVTX_F_M17_CAN, c->code_a, ns);
        if (c->dest_kind == SBX_CP_KIND_CALL) {
            if (dv_tx_set_text(&t, DVTX_F_M17_DST, c->dest_text))
                *ns |= CPT_N_DV;
        } else if (c->dest_kind == SBX_CP_KIND_ALL || c->dest_kind == SBX_CP_KIND_NONE) {
            dv_tx_set_text(&t, DVTX_F_M17_DST, "");     /* ALL */
        } else {
            *ns |= CPT_N_DV;            /* a reflector: the hotspot's, not a call's */
        }
        if (c->code_a <= DV_TX_M17_CAN_MAX)
            f.m17_can = c->code_a;
        break;
    default:
        return;
    }
    dv_tx_store(&t, &s);
    dv_filter = f;                      /* the receivers', as SET > DV Modes sets it */
    dvf_store(&dv_filter, &s);
    settings_set(&s);
}

/* D-STAR: UR from the channel's call or reflector (+ module + 'L', the
 * link command), RPT1 and RPT2 as written (none: simplex) */
static void set_route(const struct sbx_cp_channel *c, unsigned *ns)
{
    char in[DV_CS_LEN + 1], ur[DV_CS_LEN + 1], r1[DV_CS_LEN + 1], r2[DV_CS_LEN + 1];
    int ok = 1;

    ur[0] = 0;
    if (c->dest_kind == SBX_CP_KIND_REFLECTOR) {
        int n = 0;

        while (c->dest_text[n] && c->dest_text[n] != ' ' && n < 7)
            n++;
        if (n >= 1 && n <= 6 && c->module >= 'A' && c->module <= 'Z') {
            format(in, sizeof in, "%6s%cL", "", c->module);     /* 6 blanks, the module, L */
            memcpy(in, c->dest_text, (unsigned)n);
            ok = !dv_cs_take(DV_CS_UR, in, ur);
        } else {
            ok = 0;
        }
    } else if (c->dest_kind == SBX_CP_KIND_CALL || c->dest_text[0]) {
        ok = !dv_cs_take(DV_CS_UR, c->dest_text, ur);
    } else {
        ok = !dv_cs_take(DV_CS_UR, "CQCQCQ", ur);
    }
    if (ok)
        cs_save(DV_CS_UR, ur);
    else
        *ns |= CPT_N_ROUTE;
    if (dv_cs_take(DV_CS_R1, c->rpt1, r1) || dv_cs_take(DV_CS_R2, c->rpt2, r2) || dv_cs_pair(r1, r2)) {
        *ns |= CPT_N_ROUTE;
        return;
    }
    cs_save(DV_CS_R1, r1);
    cs_save(DV_CS_R2, r2);
}

int cp_tune(const struct sbx_cp_channel *c, unsigned *not_set)
{
    uint32_t hz = c->rx_hz;
    int mode = c->mode, tx_off = (c->flags & SBX_CP_FLAG_TX_OFF) || !c->tx_hz;
    unsigned ns = 0;

    if (not_set)
        *not_set = 0;
    if (radio_tx.on)
        return -2;                      /* nothing changed under a transmission */
    if (!radio_can_tune(hz) || !radio_mode_ok(mode, hz))
        return -1;
    /* the refusal first, before the radio is anywhere near the channel */
    taskENTER_CRITICAL();
    lock_hz = tx_off ? hz : 0;
    lock_seen = 0;
    tx_guard_set_cp_rx(tx_off);
    taskEXIT_CRITICAL();
    set_shift(c, tx_off, &ns);
    if (mode == RADIO_FM)
        set_tone(c, &ns);
    if (mode == RADIO_DV)
        set_route(c, &ns);
    else
        set_dv(c, &ns);
    radio_request(hz, mode);
    if (mode == RADIO_FM) {
        if (radio_filter_count(RADIO_FM) >= 2)
            radio_want_filter = c->flags & SBX_CP_FLAG_NARROW ? 1 : 0;  /* FIL2: FM-N; after the mode */
        else if (c->flags & SBX_CP_FLAG_NARROW)
            ns |= CPT_N_NARROW;
    }
    if (not_set)
        *not_set = ns;
    return 0;
}

void cp_tune_watch(void)
{
    uint32_t want = radio_want_hz;

    taskENTER_CRITICAL();
    if (lock_hz) {
        if (want == lock_hz)
            lock_seen = 1;
        else if (lock_seen) {
            lock_hz = 0;                /* tuned off the channel: the operator's again */
            lock_seen = 0;
            tx_guard_set_cp_rx(0);
        }
    }
    taskEXIT_CRITICAL();
}
