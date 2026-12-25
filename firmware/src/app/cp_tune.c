/* A code plug channel picked: see cp_tune.h */
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "cp_state.h"
#include "cp_tune.h"
#include "dr.h"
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
    uint8_t tx_off;                     /* the file's own: its TX off */
    unsigned ns;                        /* the parts not to be had (CPT_N_*) */
};

/* what a pick changes besides the frequency: as it was before the pick
 * under way, and as the pick set it. Put back when the radio does not go
 * there (cp_tune_watch), each only if it still is as the pick set it: the
 * operator's own change meanwhile stays. Written by the GUI task while no
 * pick waits, read by the remote task while one has failed: never both */
struct set {
    struct tone_cfg tone;
    struct dv_filter f;
    struct dv_tx_cfg t;                 /* the settings': in force only if @ran */
    char ur[DV_CS_LEN], r1[DV_CS_LEN], r2[DV_CS_LEN];
    int split, dtx, filter;             /* @filter: FM's, -1 not in FM */
    uint8_t dir;                        /* duplex_dir_saved's */
};
static struct set was, did;
static struct tx_guard_cp_chs was_ch;
static struct dr_access was_acc, did_acc;
static uint8_t ran;                     /* the settings took the pick */
static volatile uint8_t closing;        /* cp_tune_close: another program is about to start */

static void set_now(struct set *w)
{
    w->tone = radio_tone;
    w->f = dv_filter;
    w->split = txfreq_split();
    w->dtx = txfreq_dtx();
    w->filter = radio.mode == RADIO_FM ? radio.filter : -1;
    w->dir = duplex_dir_saved();
}

/* the settings' part: the DV codes and D-STAR's route */
static void set_saved(struct set *w, const struct settings *s)
{
    dv_tx_load(&w->t, s);
    memcpy(w->ur, s->dv_ur, DV_CS_LEN);
    memcpy(w->r1, s->dv_r1, DV_CS_LEN);
    memcpy(w->r2, s->dv_r2, DV_CS_LEN);
}

/* ---- the shift */

/* @a and @b in one amateur band (or both in none: the band plan's to refuse) */
static int same_band(uint32_t a, uint32_t b)
{
    return duplex_band(a) == duplex_band(b) && tx_guard_band_of(a, a) == tx_guard_band_of(b, b);
}

/* ---- FM's tone: 1 and *@t, or 0 and said. The radio has one tone for both
 * ways and sends the one it listens for: a channel with one to listen for
 * and none to send is receive only */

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
        if (tx == SBX_CP_SQ_NONE)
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
        if (rx == SBX_CP_SQ_DCS || tx == SBX_CP_SQ_NONE)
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

/* the transmit settings for @c into @t; what the radio cannot send. A
 * destination missing (or one the radio does not have) is not set: the
 * last channel's would stay, so the channel is receive only */
static unsigned dv_apply(const struct sbx_cp_channel *c, struct dv_tx_cfg *t)
{
    int group = c->dest_kind == SBX_CP_KIND_GROUP, priv = c->dest_kind == SBX_CP_KIND_PRIVATE;
    unsigned ns = 0;

    switch (c->mode) {
    case RADIO_DMR:
        if (c->tx_hz != c->rx_hz)
            ns |= CPT_N_DV;             /* a repeater: its slot, which the radio has no setting for */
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
    else if (v->r1[0] && c->tx_hz != c->rx_hz)
        *ns |= CPT_N_RPT;               /* the repeater's input elsewhere: D-STAR duplex not checked yet (dr.h) */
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

/* some region's Auto Repeater shifts an FM key-up on @hz (duplex.h) */
static int auto_shifts(uint32_t hz)
{
    for (int r = 0; r < TXG_REGION_N; r++)
        if (duplex_auto_dir(hz, r) != DUP_SIMPLEX)
            return 1;
    return 0;
}

/* what the pick makes of key-ups there, to tx_guard: the channel's TX and
 * what it sends (@id), and receive only if a part is not to be had */
static void to_guard(const struct save *v, uint32_t id)
{
    const struct tx_guard_cp_ch g = { v->c->rx_hz, v->c->tx_hz, id, v->c->mode, (uint16_t)auto_shifts(v->c->rx_hz) };

    if (!v->tx_off)
        tx_guard_cp_channel(&g);
    if (v->tx_off || (v->ns & CPT_N_PARTS))
        tx_guard_cp_deny(v->c->rx_hz, v->c->mode);
}

/* settings_update's: everything the pick saves, at once */
static int put_all(struct settings *s, void *arg)
{
    struct save *v = arg;
    uint32_t id = 0;

    v->ran = 1;
    set_saved(&was, s);
    duplex_store_dir(s);                /* DUP, SPLIT and dTX off; the operator's offsets never the channel's */
    txfreq_store(s);
    if (v->tone_set) {
        id = tone_tx_id(&v->tone, (v->c->flags & SBX_CP_FLAG_NARROW) != 0, 0);
        tone_cfg_store(&v->tone, &s->tone_mode, &s->tone_ctcss, &s->tone_dcs, &s->tone_dcs_inv);
    }
    if (v->dv) {
        struct dv_tx_cfg t = was.t;
        unsigned no = dv_apply(v->c, &t);

        dv_tx_store(&t, s);
        dvf_store(&v->f, s);
        id = no ? DV_TX_ID_NONE : dv_tx_id(v->c->mode, &t);
        if (no || dv_tx_sends(v->c->mode, s) != id)
            v->ns |= CPT_N_DV;          /* bench-locked: a PTT sends the fixed codes (dv_tx_effective) */
    }
    if (v->ur_set)
        put_cs(s->dv_ur, v->ur);
    if (v->rpt_set) {
        put_cs(s->dv_r1, v->r1);
        put_cs(s->dv_r2, v->r2);
    }
    if (v->c->mode == RADIO_DV)
        id = v->ur_set && v->rpt_set ? dr_id(s->dv_ur, s->dv_r1, s->dv_r2) : DV_TX_ID_NONE;
    set_saved(&did, s);
    to_guard(v, id);
    return 1;
}

uint32_t cp_tune_sends(int mode, int src)
{
    static struct settings s;           /* 1 KB: not on the radio task's stack */

    if (!RADIO_MODE_DV(mode) || src == TXG_SRC_DVREPLY)
        return 0;                       /* a reply goes to its caller's call: never a channel's */
    settings_get(&s);
    return mode == RADIO_DV ? dr_id(s.dv_ur, s.dv_r1, s.dv_r2) : dv_tx_sends(mode, &s);
}

int cp_tune_keying(void)
{
    return radio_tx.on || radio_tx_hold || radio_want_tx > 0 || gen_tx_now() != 0;
}

int cp_tune(const struct sbx_cp_channel *c, unsigned *not_set)
{
    uint32_t hz = c->rx_hz;
    int mode = c->mode, tx_off = (c->flags & SBX_CP_FLAG_TX_OFF) || !c->tx_hz;
    int narrow = (c->flags & SBX_CP_FLAG_NARROW) != 0;
    struct save v;

    if (not_set)
        *not_set = 0;
    if (cp_tune_keying())
        return -2;                      /* nothing changed under a transmission */
    if (tx_guard_cp_waiting() || closing)
        return -3;                      /* the last pick not carried out yet; or leaving, the card written last */
    if (!radio_can_tune(hz) || !radio_mode_ok(mode, hz))
        return -1;
    if (!tx_guard_cp_room_for(hz, mode))
        return -4;                      /* no place for a lock, if it needs one: known only once set */
    /* first: every key-up refused from here until the radio is on the
     * channel (and there after, if receive only) */
    tx_guard_cp_pick(hz);
    memset(&was, 0, sizeof was);        /* no padding to differ */
    memset(&did, 0, sizeof did);
    set_now(&was);
    ran = 0;
    dr_access_get(&was_acc);
    tx_guard_cp_chans(&was_ch);
    memset(&v, 0, sizeof v);
    v.c = c;
    v.tx_off = (uint8_t)tx_off;
    duplex_clear();                     /* the channel's own shift is tx_guard's (duplex.h) */
    txfreq_set_split(0);
    txfreq_set_dtx(0);
    if (!tx_off && !same_band(hz, c->tx_hz))
        v.ns |= CPT_N_SHIFT;
    if (mode == RADIO_FM)
        v.tone_set = (uint8_t)plan_tone(c, &v.tone, &v.ns);
    if (mode == RADIO_DV)
        plan_route(c, &v, &v.ns);
    else
        v.dv = (uint8_t)plan_filter(c, &v.f);
    if (mode == RADIO_FM && narrow && radio_filter_count(RADIO_FM) < 2)
        v.ns |= CPT_N_NARROW;
    settings_update(put_all, &v);
    if (v.ran) {
        ran = 1;
        if (v.tone_set)
            radio_tone = v.tone;        /* in force, as the radio's tone page sets it */
        if (v.dv)
            dv_filter = v.f;            /* the receivers', as SET > DV Modes sets them */
        if (mode == RADIO_DV && v.rpt_set && v.r1[0] && !tx_off)
            dr_access_set(v.r1, hz, (int32_t)(c->tx_hz - hz));  /* chosen, as the DR page chooses it: a simplex
                                                                   hotspot sends, a repeater says why not */
    } else {                            /* the settings held: none of it in force */
        v.ns |= (v.tone_set ? CPT_N_TONE : 0) | (v.dv ? CPT_N_DV : 0) | (mode == RADIO_DV ? CPT_N_ROUTE : 0);
        to_guard(&v, v.tone_set || v.dv || mode == RADIO_DV ? DV_TX_ID_NONE : 0);
    }
    set_now(&did);
    dr_access_get(&did_acc);
    did.filter = mode == RADIO_FM && radio_filter_count(RADIO_FM) >= 2 ? narrow : -1;
    if (tx_off || (v.ns & CPT_N_PARTS))
        v.ns |= CPT_RX_ONLY;
    else if (tx_guard_cp_locked(hz, mode))
        v.ns |= CPT_STILL;              /* where a receive-only channel is locked: it stays */
    taskENTER_CRITICAL();               /* the request and its number together (tx_guard_cp_asked) */
    radio_request(hz, mode);
    tx_guard_cp_asked(radio_want_seq);
    taskEXIT_CRITICAL();
    if (mode == RADIO_FM && radio_filter_count(RADIO_FM) >= 2)
        radio_want_filter = narrow ? 1 : 0;     /* FIL2: FM-N; after the mode */
    if (not_set)
        *not_set = v.ns;
    return 0;
}

int cp_tune_unlock(struct cp_unlock *u, uint32_t now_ms, int hand)
{
    uint32_t since = now_ms - u->at, lo, hi;
    int what = tx_guard_cp_unlocks(&lo, &hi), again = u->what && u->what == what && u->lo == lo && u->hi == hi;

    if (!hand) {                        /* the console's, the web page's: never, nor a first touch */
        memset(u, 0, sizeof *u);
        return CPU_HAND;
    }
    u->at = now_ms;
    u->what = what;
    u->lo = lo;
    u->hi = hi;
    if (closing)
        return CPU_BUSY;
    if (what == TXG_CP_U_NONE)
        return CPU_NONE;
    if (!again || since < CP_UNLOCK_MIN_MS || since > CP_UNLOCK_MAX_MS)
        return CPU_AGAIN;               /* the first touch, or a run of quick ones: another asked */
    u->what = TXG_CP_U_NONE;
    if (tx_guard_cp_unlock(lo, hi))
        return CPU_BUSY;
    if (what == TXG_CP_U_ALL)
        lo = hi = radio.hz;             /* a lock here is still there */
    return tx_guard_cp_overlaps(lo, hi) ? CPU_MORE : CPU_DONE;
}

/* settings_update's: what a pick the radio did not carry out had set */
static int put_was(struct settings *s, void *arg)
{
    struct set now;

    (void)arg;
    duplex_store_dir(s);
    txfreq_store(s);
    tone_cfg_store(&radio_tone, &s->tone_mode, &s->tone_ctcss, &s->tone_dcs, &s->tone_dcs_inv);
    dvf_store(&dv_filter, s);
    memset(&now, 0, sizeof now);
    set_saved(&now, s);
    if (!memcmp(&now.t, &did.t, sizeof now.t))
        dv_tx_store(&was.t, s);
    if (!memcmp(now.ur, did.ur, sizeof now.ur))
        memcpy(s->dv_ur, was.ur, DV_CS_LEN);
    if (!memcmp(now.r1, did.r1, sizeof now.r1) && !memcmp(now.r2, did.r2, sizeof now.r2)) {
        memcpy(s->dv_r1, was.r1, DV_CS_LEN);
        memcpy(s->dv_r2, was.r2, DV_CS_LEN);
    }
    return 1;
}

static void put_back(void)
{
    struct dr_access a;

    if (duplex_dir_saved() == did.dir)
        duplex_load_dir(was.dir);
    if (txfreq_split() == did.split)
        txfreq_set_split(was.split);
    if (txfreq_dtx() == did.dtx)
        txfreq_set_dtx(was.dtx);
    if (!memcmp(&radio_tone, &did.tone, sizeof did.tone))
        radio_tone = was.tone;
    if (!memcmp(&dv_filter, &did.f, sizeof did.f))
        dv_filter = was.f;
    if (was.filter >= 0 && radio.mode == RADIO_FM && did.filter >= 0 &&
        (radio.filter == did.filter || radio_want_filter == did.filter))
        radio_want_filter = was.filter;
    dr_access_get(&a);
    if (!memcmp(&a, &did_acc, sizeof a))
        dr_access_put(&was_acc);
    if (ran)
        settings_update(put_was, 0);
}

void cp_tune_close(void)
{
    closing = 1;
}

void cp_tune_watch(void)
{
    closing = 0;                        /* the remote task is back at its turns: the other program did not start */
    if (tx_guard_cp_failed()) {
        put_back();
        tx_guard_cp_back(&was_ch);      /* key-ups judged again; a lock the pick made stays */
    }
    cp_state_poll();                    /* a pick, a lock let go: on the card now, not 5 s later */
}

int cp_tune_saved(void)
{
    if (tx_guard_cp_waiting())
        return 0;
    return cp_state_saved() || !tx_guard_cp_any();
}
