/* A code plug channel picked: see cp_tune.h */
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "cp_tune.h"
#include "dr.h"
#include "cp_list.h"
#include "duplex.h"
#include "dv_cs.h"
#include "dv_filter.h"
#include "dv_tx.h"
#include "gen_tx.h"
#include "log.h"
#include "radio.h"
#include "settings.h"
#include "settings_own.h"
#include "tone_sql.h"
#include "tx_guard.h"
#include "txfreq.h"

#undef LOG_TAG
#define LOG_TAG "cp"

/* what a pick writes to the settings, all at once (put_all) */
struct save {
    uint32_t crc;                       /* cp_tune_crc */
    const struct sbx_cp_channel *c;
    struct tone_cfg tone;               /* FM's tone (tone_set) */
    struct dv_filter f;                 /* the receive filters (dv) */
    char ur[DV_CS_LEN + 1], r1[DV_CS_LEN + 1], r2[DV_CS_LEN + 1];
    uint8_t tone_set, dv, ur_set, rpt_set, ran;
    uint8_t tx_off;                     /* the file's own: its TX off */
    unsigned ns;                        /* the parts not to be had (CPT_N_*) */
};

/* the settings a channel's pick sets (settings_own.h): the operator's own
 * (@vfo, as before the first pick, while @vfo_on) are all put back at once
 * when the channel is left */

/* the VFO's (cp_ch 0), and all as it was before the pick under way: written
 * by the GUI task while every key-up is refused, read by the radio task
 * once the radio has left or the pick has failed: never both */
static struct settings vfo, was;
static struct dr_access vfo_acc, was_acc;
static struct sbx_cp_channel cur, was_cur;      /* the channel set last (cp_tune_channel) */
static volatile uint8_t vfo_on;         /* @vfo holds them: a channel's are in the settings */
static uint8_t vfo_mode;                /* the VFO's, RADIO_* */
static uint8_t homing;                  /* cp_tune is cp_tune_home_poll's: the wait is its own */
static volatile uint8_t closing;        /* cp_tune_close: another program is about to start */
static volatile uint8_t off_now;        /* the radio task in left(): the GUI task can come in between */
static volatile unsigned turns;         /* one more at each pick, and at each leaving's end (cp_tune_now) */
static unsigned pick_seq;               /* the pick's request (radio_want_seq) */

/* the channel to come back to: after a start, or after a page that had the
 * radio for itself (cp_tune_home_poll) */
static struct {
    volatile uint16_t ch;               /* the channel; 0 none */
    uint32_t crc;
    unsigned seq;                       /* radio_want_seq as it should still be, ... */
    uint32_t hz;                        /* or its frequency: another request for the same is no tuning away */
    volatile uint8_t off;               /* being let go: decided in left(), once the last request is done (let_go) */
    volatile uint8_t to_vfo;            /* the settings held: to the VFO's frequency instead */
    volatile uint8_t have;              /* @c is it (cp_tune_home): no card needed, and the VFO was here: */
    uint32_t vfo_hz;
    uint8_t vfo_mode;
    struct sbx_cp_channel c;
} home;

/* what a page left last for a frequency of its own (cp_tune_leave), and the
 * channel, whole: the radio may refuse that frequency */
static struct {
    uint32_t to;
    int mode;
    struct sbx_cp_channel c;
} gone;

/* the VFO's frequency as a pick begins on it, and its mode (@vfo_mode): never
 * the channel's that a page's leaving has not taken the radio off yet */
static uint32_t base_hz;
static void base_place(void)
{
    struct tx_guard_cp_ch g;

    if (home.have) {
        base_hz = home.vfo_hz;
        vfo_mode = home.vfo_mode;
    } else if (homing) {
        base_hz = home.hz;
        vfo_mode = (uint8_t)radio.mode;
    } else if (!tx_guard_cp_at(radio.hz, &g)) {
        base_hz = radio.hz;
        vfo_mode = (uint8_t)radio.mode;
    } else if (!tx_guard_cp_on(&g)) {   /* asked, on its way */
        base_hz = gone.to;
        vfo_mode = (uint8_t)gone.mode;
    } else {                            /* refused: as before the channel */
        base_hz = vfo.hz;
    }
}

/* settings_update's: what is in force into them, a copy of all into @was,
 * the VFO's back in (a channel's never built on another's) */
static int put_base(struct settings *s, void *arg)
{
    *(int *)arg = 1;
    duplex_store_dir(s);
    s->split_on = txfreq_split() ? TXF_SAVED_ON : 0;
    s->dtx_on = txfreq_dtx() ? TXF_SAVED_ON : 0;
    tone_cfg_store(&radio_tone, &s->tone_mode, &s->tone_ctcss, &s->tone_dcs, &s->tone_dcs_inv);
    dvf_store(&dv_filter, s);
    s->vs_filter[RADIO_FM] = (uint8_t)(radio_mode_filter(RADIO_FM) + 1);
    was = *s;
    if (!vfo_on) {
        was.cp_ch = 0;                  /* one to come back to, not one it is on */
        s->hz = base_hz;
        s->mode = (uint8_t)(vfo_mode + 1);
        vfo = *s;
        vfo.cp_ch = 0;
        vfo.cp_crc = 0;
        vfo_on = 1;
    }
    put_own(s, &vfo);
    return 1;
}

/* the settings' into force, but FM's filter (radio.c's to set) */
static void in_force(const struct settings *s)
{
    tone_cfg_load(&radio_tone, s->tone_mode, s->tone_ctcss, s->tone_dcs, s->tone_dcs_inv);
    dvf_load(&dv_filter, s);
    duplex_load_dir(s->dup_dir);
    txfreq_set_split(s->split_on == TXF_SAVED_ON);
    txfreq_set_dtx(s->dtx_on == TXF_SAVED_ON);
}

/* the VFO's FM filter: 0 the widest unless one was kept */
static int fm_filter(const struct settings *s)
{
    int f = s->vs_filter[RADIO_FM] - 1;

    return f < 0 || !radio_filter_ok(RADIO_FM, f) ? 0 : f;
}

/* settings_update's: @arg's, one of the two above */
static int put_set(struct settings *s, void *arg)
{
    put_own(s, arg);
    vfo_on = arg == &was && was.cp_ch;
    return 1;
}

/* the settings and what is in force back to @f: the VFO's, or those of the
 * channel a failed pick was made from */
static void put_back(const struct settings *f, const struct dr_access *a)
{
    settings_update(put_set, (void *)f);
    in_force(f);
    dr_access_put(a);
    vfo_on = f == &was && was.cp_ch;    /* with the settings held too (a copy loaded, the restart due): off the
                                           channel is off it, or every page would be refused until then */
    turns++;                            /* at the end: until then stay_since refuses, and what another task read half
                                           way through is neither side's */
}

/* the settings file (settings.c, in a critical section): never a channel's
 * values in it, the operator's own with the channel's number, so whatever
 * happens a start has either the channel picked again or his VFO */
static void to_card(struct settings *s)
{
    if (vfo_on) {
        uint16_t ch = s->cp_ch;
        uint32_t crc = s->cp_crc;

        put_own(s, &vfo);
        s->cp_ch = ch;
        s->cp_crc = crc;
    }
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

/* what the pick makes of key-ups there, to tx_guard: the channel's TX and
 * what it sends (@id); receive only if its TX is off or a part is not to
 * be had */
static void to_guard(const struct save *v, uint32_t id)
{
    const struct sbx_cp_channel *c = v->c;
    struct tx_guard_cp_ch g = {
        .hz = c->rx_hz, .tx_hz = c->tx_hz, .id = id, .mode = c->mode, .cc = c->code_a, .back = (uint8_t)(vfo_mode + 1),
        .rx_only = v->tx_off || (v->ns & CPT_N_PARTS), .home = homing,
        .rule = c->tx_rule == SBX_CP_RULE_ALWAYS ? TXG_CP_ALWAYS
              : c->tx_rule == SBX_CP_RULE_CC_FREE && c->mode == RADIO_DMR ? TXG_CP_CC_FREE : TXG_CP_FREE,
    };

    tx_guard_cp_channel(&g);
}

/* settings_update's: everything the pick saves, at once */
static int put_all(struct settings *s, void *arg)
{
    struct save *v = arg;
    uint32_t id = 0;

    v->ran = 1;
    s->cp_ch = v->c->ch;
    s->cp_crc = v->crc;
    s->dup_dir = 0;                     /* DUP, SPLIT and dTX off; the operator's offsets never the channel's */
    s->split_on = s->dtx_on = 0;
    if (v->c->mode == RADIO_FM)
        s->vs_filter[RADIO_FM] = (uint8_t)((v->c->flags & SBX_CP_FLAG_NARROW ? 1 : 0) + 1);
    if (v->tone_set) {
        id = tone_tx_id(&v->tone, (v->c->flags & SBX_CP_FLAG_NARROW) != 0, 0);
        tone_cfg_store(&v->tone, &s->tone_mode, &s->tone_ctcss, &s->tone_dcs, &s->tone_dcs_inv);
    }
    if (v->dv) {
        struct dv_tx_cfg t;
        unsigned no;

        dv_tx_load(&t, s);
        no = dv_apply(v->c, &t);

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
    to_guard(v, id);
    return 1;
}

uint32_t cp_tune_sends(int mode, int src, int look)
{
    static struct settings of[2];       /* 1 KB each, not on a stack: the radio task's, and the GUI task's, which
                                           asks for the TX mark and may do so in the middle of the other */
    struct settings *s = &of[look != 0];

    if (!RADIO_MODE_DV(mode) || src == TXG_SRC_DVREPLY)
        return 0;                       /* a reply goes to its caller's call: never a channel's */
    settings_get(s);
    return mode == RADIO_DV ? dr_id(s->dv_ur, s->dv_r1, s->dv_r2) : dv_tx_sends(mode, s);
}

int cp_tune_sends_cc(void)
{
    static struct settings s;
    struct dv_tx_cfg t;

    settings_get(&s);
    dv_tx_effective(DVTX_DMR, &s, &t);
    return t.dmr_cc;
}

int cp_tune_keying(void)
{
    /* tx_guard's from before radio.c's tx_on, which takes its time, to after tx_off */
    return radio_tx.on || tx_guard_keyed_now() || radio_tx_hold || radio_want_tx > 0 || gen_tx_now() != 0;
}

/* a channel as it was picked: another file's, or one changed in it, is not
 * the one to come back to */
uint32_t cp_tune_crc(const struct sbx_cp_channel *c)
{
    uint32_t w[] = { c->rx_hz, c->tx_hz, c->dest_id, c->ch, c->nac, c->mode, c->flags, c->code_a, c->code_b,
                     c->dest_kind, c->module, c->tx_rule, c->tx_sq_kind, c->tx_sq_value, c->tx_sq_inv,
                     c->rx_sq_kind, c->rx_sq_value, c->rx_sq_inv };
    char t[sizeof w + 64];
    int n = sizeof w;

    memcpy(t, w, sizeof w);
    n += format(t + n, sizeof t - n, "%s|%s|%s|%s", c->name, c->dest_text, c->rpt1, c->rpt2);
    return crc32((const uint8_t *)t, (uint32_t)n);
}

static void left(void);

int cp_tune(const struct sbx_cp_channel *c, unsigned *not_set)
{
    uint32_t hz = c->rx_hz;
    int mode = c->mode, tx_off = (c->flags & SBX_CP_FLAG_TX_OFF) || !c->tx_hz, took = 0, f;
    int narrow = (c->flags & SBX_CP_FLAG_NARROW) != 0;
    struct save v;

    if (not_set)
        *not_set = 0;
    if (cp_tune_keying())
        return -2;                      /* nothing changed under a transmission */
    if ((tx_guard_cp_waiting() && !homing) || tx_guard_cp_away() || tx_guard_cp_failed() || off_now || closing)
        return -3;                      /* the last pick not carried out yet, or a channel being left; or this
                                           program about to end */
    if (!radio_can_tune(hz) || !radio_mode_ok(mode, hz))
        return -1;
    radio_cp_leave = left;
    settings_card = to_card;
    if (!vfo_on)
        base_place();
    /* first: every key-up refused from here until the radio is on the
     * channel, or all of it is put back */
    tx_guard_cp_pick();
    turns++;
    radio_cp_hand = 0;                  /* what was changed before is not a change of this channel */
    dr_access_get(&was_acc);
    was_cur = cur;
    if (!vfo_on)
        vfo_acc = was_acc;
    settings_update(put_base, &took);
    if (!took) {                        /* the settings held (a copy loaded, a restart due): nothing changed */
        if (!homing)                    /* one to come back to: refused still, without a gap */
            tx_guard_cp_drop();
        return -3;
    }
    in_force(&vfo);
    dr_access_put(&vfo_acc);
    memset(&v, 0, sizeof v);
    v.c = c;
    v.crc = cp_tune_crc(c);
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
    if (!v.ran) {                       /* held meanwhile: as above */
        put_back(&was, &was_acc);
        if (!homing)
            tx_guard_cp_drop();
        return -3;
    }
    if (v.tone_set)
        radio_tone = v.tone;            /* in force, as the radio's tone page sets it */
    if (v.dv)
        dv_filter = v.f;                /* the receivers', as SET > DV Modes sets them */
    if (mode == RADIO_DV && v.rpt_set && v.r1[0] && !tx_off)
        dr_access_set(v.r1, hz, (int32_t)(c->tx_hz - hz));  /* chosen, as the DR page chooses it: a simplex
                                                               hotspot sends, a repeater says why not */
    if (tx_off || (v.ns & CPT_N_PARTS))
        v.ns |= CPT_RX_ONLY;
    cur = *c;
    f = mode != RADIO_FM ? fm_filter(&vfo) : radio_filter_count(RADIO_FM) >= 2 ? narrow : 0;
    radio_mode_keep(RADIO_FM, f, -1);   /* FIL2: FM-N; another mode's channel: the operator's own */
    taskENTER_CRITICAL();               /* the request and its number together (tx_guard_cp_asked) */
    radio_request(hz, mode);
    pick_seq = radio_want_seq;
    tx_guard_cp_asked(radio_want_seq);
    if (mode == RADIO_FM && radio_filter_count(RADIO_FM) >= 2)
        radio_want_filter = f;          /* after the mode: the DSP's too, on FM already */
    taskEXIT_CRITICAL();
    if (not_set)
        *not_set = v.ns;
    return 0;
}

/* the VFO's settings in, but the rules of the channel a page left
 * (cp_tune_leave) still there: the radio has not moved off it */
static int left_rules(void)
{
    struct tx_guard_cp_ch g;

    return !vfo_on && gone.c.ch && tx_guard_cp_on(&g) && g.hz == gone.c.rx_hz;
}

/* a page's leaving (cp_tune_leave) the radio did not take: on the channel's
 * frequency still, by its rules, but with the VFO's settings in. Not once a
 * settings copy is loaded with his VFO on that very frequency: the channel
 * cannot be set again before the restart, nor is there anywhere else to go.
 * Its rules stay until he, or a page, tunes away */
static int refused_leave(void)
{
    return left_rules() && !off_now && !home.ch && !(vfo.hz == gone.c.rx_hz && settings_held());
}

/* to the channel in @home (in a critical section): every key-up refused,
 * the request and its number together */
static void go_home(int mode)
{
    tx_guard_cp_pick();
    radio_request(home.hz, mode);
    home.seq = radio_want_seq;
    home.off = home.to_vfo = 0;
}

/* the channel to come back to given up, for where the last request goes.
 * Not here: the radio task may be half way to the channel, or refuse that
 * request. It is asked again, so that it is surely carried out from here on,
 * and left() then sees where the radio is. Every key-up refused until then */
static void let_go(void)
{
    int f;

    taskENTER_CRITICAL();
    f = radio_want_filter;              /* asked together with that request: still after it */
    radio_cp_leave = left;
    home.off = 1;
    tx_guard_cp_pick();
    if (radio_want_hz)
        radio_request(radio_want_hz, radio_want_mode);
    else
        radio_request(home.hz, -1);
    radio_want_filter = f;
    tx_guard_cp_asked(radio_want_seq);  /* no channel named: done is "failed", left()'s */
    taskEXIT_CRITICAL();
    cp_list_one_cancel();
}

/* left()'s end after a failed pick: what the radio is on is in force. A way
 * home asked meanwhile: refused on, without a gap */
static void end_failed(void)
{
    taskENTER_CRITICAL();
    tx_guard_cp_back();
    if (home.ch)
        tx_guard_cp_pick();
    off_now = 0;
    taskEXIT_CRITICAL();
}

/* left()'s, in its critical section: a way home let go. 1 it goes on: the
 * radio is on the channel's frequency, the last request refused (or for it) */
static int still_home(void)
{
    if (home.have && radio.hz == home.hz && !(home.to_vfo && home.hz == home.vfo_hz)) {
        go_home(-1);
        return 1;
    }
    home.ch = home.have = home.off = 0;
    return 0;
}

/* radio.c's radio_cp_leave, the radio task, between two key-ups: the radio
 * is off the channel, or the pick was not carried out. The settings go back
 * as one, before tx_guard lets a key-up be asked again */
static void left(void)
{
    int failed, was_on, given_up, f;
    const struct settings *to;

    taskENTER_CRITICAL();               /* the GUI task may have asked for the channel again since (cp_tune_home) */
    failed = tx_guard_cp_failed();
    given_up = failed && home.off;
    off_now = given_up ? !still_home() : vfo_on && (tx_guard_cp_away() || failed);
    taskEXIT_CRITICAL();
    if (!off_now) {
        if (!vfo_on && !given_up)
            tx_guard_cp_left();         /* his settings are in already: the channel left behind goes too. Else they
                                           are not back, and it stays until they are */
        return;
    }
    if (given_up && (!vfo_on || (cur.ch && radio.hz == cur.rx_hz))) {
        if (!vfo_on)
            cp_tune_forget();           /* on the VFO, its settings in */
        end_failed();                   /* or still on the channel the way home began on, by its rules */
        return;
    }
    was_on = failed && !given_up && was.cp_ch && radio.hz == was_cur.rx_hz;
    to = was_on ? &was : &vfo;
    f = fm_filter(to);
    put_back(to, was_on ? &was_acc : &vfo_acc);
    if (was_on)
        cur = was_cur;
    else
        cur.ch = 0;
    taskENTER_CRITICAL();
    radio_filter_before = -1;           /* one asked on the channel, not taken yet: not the VFO's */
    if (failed && radio_want_seq == pick_seq)
        radio_want_filter = -1;         /* nor the pick's; one asked with the leaving is: set after this */
    taskEXIT_CRITICAL();
    if (radio.mode == RADIO_FM)
        radio_filter(f);                /* the DSP's too */
    else
        radio_mode_keep(RADIO_FM, f, -1);
    tx_guard_cp_left();                 /* they are back: the channel goes, whatever was asked meanwhile (nothing
                                           if the radio is on it: the one before a refused pick) */
    if (failed)
        end_failed();
    off_now = 0;
    LOGI("%s", was_on ? "the pick not carried out: on the channel before it" : "off the channel: the VFO's own settings");
}

int cp_tune_leave(uint32_t hz, int mode)
{
    struct tx_guard_cp_ch c;
    int f;

    if (!vfo_on && !off_now) {
        if ((home.ch && home.have) || refused_leave())
            return -3;                  /* on its way back to a channel */
        if (home.ch && !home.off)
            let_go();                   /* one to come back to after a start: not any more, whatever @hz is */
        return 0;                       /* on the VFO: what is set is his */
    }
    if (cp_tune_keying())
        return -2;                      /* the request waits for its end, and the VFO's settings then go over the page's */
    if (off_now || !tx_guard_cp_on(&c))
        return -3;                      /* a pick under way, or being left: the same */
    if (c.hz == hz)
        return 0;                       /* staying: a change by hand on it */
    if (!radio_can_tune(hz))
        return -1;
    tx_guard_cp_leave();
    gone.to = hz;
    gone.mode = mode;
    gone.c = cur;
    f = fm_filter(&vfo);
    put_back(&vfo, &vfo_acc);
    cur.ch = 0;
    taskENTER_CRITICAL();
    radio_want_filter = radio_filter_before = -1;       /* one asked on the channel, not taken yet: not the VFO's */
    taskEXIT_CRITICAL();
    radio_mode_keep(RADIO_FM, f, -1);   /* at once, FM's by the retune (radio.c set_at): asked with it, one that comes
                                           before the radio's turn would lose it */
    return 0;
}

int cp_tune_stay(void)
{
    struct tx_guard_cp_ch c;

    if (!vfo_on && !off_now && !(home.ch && home.have) && !refused_leave())
        return 0;                       /* on the VFO */
    if (vfo_on && !off_now && tx_guard_cp_on(&c) && (!radio_want_hz || radio_want_hz == c.hz))
        return 0;                       /* on a channel, no retune asked (radio.c: one refused is not asked any more) */
    return cp_tune_keying() ? -2 : -3;
}

/* in a critical section, or the GUI task: cp_tune_stay, and nothing picked
 * or left since cp_tune_now gave @now */
static int stay_since(unsigned now)
{
    int r = cp_tune_stay();

    return r ? r : now != turns ? -3 : 0;
}

unsigned cp_tune_now(void)
{
    return turns;
}

static int put_tone(struct settings *s, void *arg)
{
    tone_cfg_store(arg, &s->tone_mode, &s->tone_ctcss, &s->tone_dcs, &s->tone_dcs_inv);
    return 1;
}

int cp_tune_tone(const struct tone_cfg *c, unsigned now)
{
    int r;

    taskENTER_CRITICAL();               /* no pick and no left() between the look and the last of it */
    if (!(r = stay_since(now))) {
        settings_update(put_tone, (void *)c);
        radio_tone = *c;
        radio_cp_hand = 1;              /* on a code plug channel: its own until the next pick */
    }
    taskEXIT_CRITICAL();
    return r;
}

static int put_dup(struct settings *s, void *arg)
{
    (void)arg;
    duplex_store(s);
    return 1;
}

int cp_tune_dup(int argc, char **argv, unsigned now, int *r)
{
    int n;

    taskENTER_CRITICAL();
    if (!(n = stay_since(now)) && (*r = duplex_cmd(argc, argv)) == DUP_CMD_SET)
        settings_update(put_dup, 0);
    taskEXIT_CRITICAL();
    return n;
}

int cp_tune_dup_once(uint32_t hz, uint32_t off, unsigned now, int *r)
{
    int n;

    taskENTER_CRITICAL();
    if (!(n = stay_since(now)))
        *r = duplex_once(hz, off);
    taskEXIT_CRITICAL();
    return n;
}

int cp_tune_dup_rev(int mode, uint32_t to, int dir, unsigned now)
{
    int n;

    taskENTER_CRITICAL();               /* the two together as well: put_dials saves them at once */
    if (!(n = stay_since(now))) {
        duplex_set_reverse(mode, to, dir);
        radio_request(to, -1);
    }
    taskEXIT_CRITICAL();
    return n;
}

const struct sbx_cp_channel *cp_tune_channel(void)
{
    struct tx_guard_cp_ch c;

    if (tx_guard_cp_on(&c) && cur.ch && c.hz == cur.rx_hz)
        return &cur;
    return left_rules() ? &gone.c : 0;  /* its rules hold: said */
}

/* ---- coming back to a channel */

void cp_tune_load(const struct settings *s, int moved)
{
    if (!s->cp_ch)
        return;
    if (moved) {                        /* an app left the radio elsewhere: off the channel */
        cp_tune_forget();
        return;
    }
    home.crc = s->cp_crc;
    home.have = home.off = home.to_vfo = 0;
    home.seq = radio_want_seq;
    home.hz = radio_want_hz ? radio_want_hz : s->hz;
    tx_guard_cp_pick();                 /* nothing keys until it is on the channel, or known not to be */
    home.ch = s->cp_ch;
}

static int put_none(struct settings *s, void *arg)
{
    (void)arg;
    s->cp_ch = 0;
    s->cp_crc = 0;
    return 1;
}

void cp_tune_forget(void)
{
    settings_update(put_none, 0);
}

/* on a channel of @hz, or a pick of one under way */
static int picked_at(uint32_t hz)
{
    struct tx_guard_cp_ch g;
    int r;

    taskENTER_CRITICAL();
    r = vfo_on && (tx_guard_cp_on(&g) ? g.hz == hz
                   : tx_guard_cp_waiting() && !tx_guard_cp_failed() && cur.ch && cur.rx_hz == hz);
    taskEXIT_CRITICAL();
    return r;
}

int cp_tune_home(const struct cp_tune_way *w, uint32_t hz, int mode)
{
    if (w->to && hz == w->at) {         /* a channel's frequency, but on its way off it */
        radio_request(w->to, w->to_mode);
        return 1;
    }
    if (!w->c.ch && picked_at(hz)) {    /* begun on the VFO, and a channel picked there since: it stays, the mode as
                                           it is on it. The VFO's from before is not one chosen by hand on it */
        radio_request(hz, -1);
        return 1;
    }
    if (!w->c.ch || (hz != w->c.rx_hz && (!w->at || hz != w->at)))
        return 0;
    /* wherever the radio is by now, on the channel still or half way off it
     * too: a plain request here would have the VFO on the channel's
     * frequency, a receive-only one's as well */
    taskENTER_CRITICAL();               /* one step, for the GUI task's cp_tune_home_poll and left() */
    if (home.ch) {                      /* another page's way home not done yet: that one. The radio may be on its
                                           frequency already, and this one's could be refused there */
        if (home.ch != w->c.ch)
            mode = home.have ? home.c.mode : -1;
        if (!tx_guard_cp_failed() || home.off)
            go_home(mode);              /* else left() is under way: asked already */
    } else if (vfo_on && tx_guard_cp_waiting() && !tx_guard_cp_failed()) {
        radio_request(cur.rx_hz, cur.mode);     /* a pick under way: to that one, for the same reason */
        pick_seq = radio_want_seq;
        tx_guard_cp_asked(radio_want_seq);
    } else {
        home.c = w->c;
        home.crc = w->crc;
        home.vfo_hz = w->vfo_hz;
        home.vfo_mode = w->vfo_mode;
        home.hz = w->c.rx_hz;
        home.have = !w->unread;
        home.ch = w->c.ch;
        if (tx_guard_cp_failed()) {     /* what a failed pick set is put back first, and refused until then: left()
                                           goes on from there (end_failed) */
            radio_request(home.hz, mode);
            home.seq = radio_want_seq;
            home.off = home.to_vfo = 0;
        } else {
            go_home(mode);
        }
    }
    taskEXIT_CRITICAL();
    return 1;
}

void cp_tune_from(struct cp_tune_way *w)
{
    const struct sbx_cp_channel *c;
    struct tx_guard_cp_ch g;

    taskENTER_CRITICAL();               /* the reference check's task asks too: no pick half way through this */
    c = cp_tune_channel();
    w->hz = radio.hz;
    w->mode = radio.mode;
    w->at = w->to = 0;
    w->unread = 0;
    w->vfo_hz = vfo.hz;
    w->vfo_mode = vfo_mode;
    if (!c && home.off && radio.hz == radio_want_hz && !(home.have && radio.hz == home.hz)) {
        if (cur.ch && radio.hz == cur.rx_hz && tx_guard_cp_at(radio.hz, &g))
            c = &cur;                   /* let go, and the radio still on the channel it began on (refused, or asked
                                           for that again): that one's, as left() will have it */
    } else if (!c && home.off && (!home.have || radio_want_hz != home.hz)) {
                                        /* being let go for this; not once it was refused */
        w->at = radio.hz;
        w->to = radio_want_hz;
        w->to_mode = radio_want_mode;
    } else if (!c && home.ch && home.have) {    /* on its way back to one */
        c = &home.c;
        w->at = radio.hz;
        w->vfo_hz = home.vfo_hz;
        w->vfo_mode = home.vfo_mode;
    } else if (!c && home.ch) {         /* to the one after a start, not read from the card yet: its number */
        w->c.rx_hz = home.hz;
        w->crc = home.crc;
        w->unread = 1;
        w->at = radio.hz;
    } else if (!c && vfo_on && tx_guard_cp_waiting()) { /* a pick under way: to it, or if it was refused back
                                                           to the channel before it */
        c = !tx_guard_cp_failed() ? &cur : was.cp_ch && radio.hz == was_cur.rx_hz ? &was_cur : 0;
        w->at = radio.hz;
    } else if (!c && tx_guard_cp_at(radio.hz, &g) && !tx_guard_cp_on(&g)) {     /* cp_tune_leave's request not
                                                           carried out yet */
        w->at = radio.hz;
        w->to = gone.to;
        w->to_mode = gone.mode;
    }
    if (!c && !w->to && !w->unread && gone.c.ch && radio.hz == gone.c.rx_hz && tx_guard_cp_at(radio.hz, &g))
        c = &gone.c;                    /* a leaving the radio did not take, or a pick after it neither: that
                                           channel's still, by its rules */
    if (c)
        w->c = *c;
    else
        w->c.ch = w->unread ? home.ch : 0;
    taskEXIT_CRITICAL();
}

int cp_tune_homing(void)
{
    return home.ch;
}

/* a channel not in the code plug any more, or not to be tuned: his VFO, or
 * the channel the radio had not left yet when it was asked for, on it still
 * or off it by way of left() */
static void home_off(void)
{
    home.ch = home.have = 0;
    tx_guard_cp_drop();
    if (!vfo_on)
        cp_tune_forget();
}

int cp_tune_home_poll(void)
{
    struct sbx_cp_channel c;
    int r = CPL_DONE;

    if (!radio.rx || cp_tune_keying() || tx_guard_cp_failed() || off_now)
        return CPT_HOME_NONE;           /* or left() under way: the radio task's */
    if (refused_leave() && radio_want_hz == gone.c.rx_hz) {     /* on the channel still, his VFO's settings in:
                                                                   picked again */
        taskENTER_CRITICAL();
        home.c = gone.c;
        home.vfo_hz = vfo.hz;
        home.vfo_mode = vfo_mode;
        home.hz = gone.c.rx_hz;
        home.have = 1;
        home.ch = gone.c.ch;
        go_home(-1);
        taskEXIT_CRITICAL();
    }
    if (!home.ch || home.off)
        return CPT_HOME_NONE;
    if (radio_want_seq != home.seq && radio_want_hz != home.hz) {    /* the operator tuned first: his VFO */
        let_go();
        return CPT_HOME_NONE;
    }
    if (home.have)
        c = home.c;
    else if ((r = cp_list_one(home.ch, &c)) == CPL_BUSY)
        return CPT_HOME_NONE;
    if (r == CPL_DONE && (home.have || cp_tune_crc(&c) == home.crc)) {
        homing = 1;
        r = cp_tune(&c, 0);
        homing = 0;
        if (r == -3 && settings_held()) {       /* a copy loaded: no channel until the restart. His VFO, or he would be
                                                   refused until then. The radio there first, asked until it is */
            taskENTER_CRITICAL();
            radio_request(home.have ? home.vfo_hz : home.hz, home.have ? home.vfo_mode : -1);
            home.to_vfo = 1;
            taskEXIT_CRITICAL();
            let_go();
            return CPT_HOME_NONE;
        }
        if (r == -2 || r == -3) {
            tx_guard_cp_pick();         /* still every key-up refused */
            return CPT_HOME_NONE;       /* not now: at the next turn */
        }
        if (!r) {
            home.ch = home.have = 0;
            return CPT_HOME_BACK;
        }
    }
    home_off();
    return CPT_HOME_LOST;
}

/* ---- another program */

void cp_tune_close(void)
{
    closing = 1;
}

void cp_tune_open(void)
{
    closing = 0;
}

int cp_tune_carry(struct launch_cp *o)
{
    struct tx_guard_cp_ch c;

    memset(o, 0, sizeof *o);
    if (tx_guard_cp_vfo())
        return 0;
    if (!tx_guard_cp_on(&c))
        return -1;                      /* one being set, or left */
    o->hz = c.hz;
    o->tx_hz = c.tx_hz;
    o->id = c.id;
    o->mode = c.mode;
    o->rx_only = c.rx_only;
    o->rule = c.rule;
    o->cc = c.cc;
    o->back = c.back;
    o->around = duplex_by_hand();
    o->narrow = radio_mode_filter(RADIO_FM) != 0;
    tone_cfg_store(&radio_tone, &o->tone_mode, &o->tone_ctcss, &o->tone_dcs, &o->tone_dcs_inv);
    return 1;
}
