/* The hotspot's framing: see hs_frame.h. */
#include "lib.h"
#include "dmr_l2.h"
#include "ysf_core.h"
#include "m17_core.h"
#include "dstar_core.h"
#include "ysfnet.h"
#include "hs_frame.h"

/* ------------------------------------------------------------ jitter buffer */

void hsj_init(struct hs_jb *j, int frame_len)
{
    memset(j, 0, sizeof *j);
    j->len = (uint8_t)(frame_len > 0 && frame_len <= HS_FRAME_MAX ? frame_len : HS_FRAME_MAX);
}

void hsj_put(struct hs_jb *j, const uint8_t *frame, uint32_t now)
{
    if (!j->active) {
        j->active = 1;
        j->playing = 0;
        j->ended_flag = 0;
        j->rd = j->n = 0;
        j->first_ms = now;
    }
    j->last_in_ms = now;
    j->in++;
    if (j->n >= HSJ_N) {
        j->dropped++;
        return;
    }
    memcpy(j->f[(j->rd + j->n) % HSJ_N], frame, j->len);
    j->n++;
}

void hsj_end(struct hs_jb *j)
{
    if (j->active)
        j->ended_flag = 1;
}

enum hsj_out hsj_tick(struct hs_jb *j, uint32_t now, uint8_t *frame)
{
    if (!j->active)
        return HSJ_NOTHING;
    if (!j->playing) {
        if (j->n < HSJ_PREBUF && now - j->first_ms < HSJ_PREBUF_MS && !j->ended_flag)
            return HSJ_NOTHING;
        j->playing = 1;
        j->next_ms = now;
    }
    if ((int32_t)(now - j->next_ms) < 0)
        return HSJ_NOTHING;
    if (j->n) {
        memcpy(frame, j->f[j->rd], j->len);
        j->rd = (j->rd + 1) % HSJ_N;
        j->n--;
        j->out++;
        j->gaps += j->gap;
        j->gap = 0;
        j->next_ms += HSJ_FRAME_MS;
        return HSJ_PLAY;
    }
    if (j->ended_flag || now - j->last_in_ms >= HSJ_IDLE_MS) {
        j->active = 0;
        j->playing = 0;
        return HSJ_ENDED;
    }
    j->muted++;
    j->gap++;
    j->next_ms += HSJ_FRAME_MS;
    return HSJ_MUTE;
}

int hsj_gaps(const struct hs_jb *j)
{
    uint32_t all = j->out + j->gaps;

    return all < 50 ? -1 : (int)((j->gaps * 100 + all / 2) / all);
}

/* ------------------------------------------------------------ DMR */

void hs_dmr_tx_begin(struct hs_dmr_tx *t, uint32_t src, uint32_t dst, int priv, int cc, uint8_t out[HS_DMR_BURST])
{
    uint8_t full[12];

    memset(t, 0, sizeof *t);
    t->src = src & 0xFFFFFF;
    t->dst = dst & 0xFFFFFF;
    t->priv = priv ? 1 : 0;
    t->cc = (uint8_t)(cc >= 0 && cc <= 15 ? cc : 1);
    dmr_lc_make(t->lc, t->priv ? DMR_FLCO_UNIT : DMR_FLCO_GROUP, 0, t->dst, t->src);
    dmr_emb_lc_make(t->lc, t->frags);
    dmr_full_lc_make(t->lc, DMR_MASK_VOICE_LC_HEADER, full);
    dmr_burst_data(out, full, t->cc, DMR_DT_VOICE_LC_HEADER, DMR_SYNC_BS_DATA);
}

static void dmr_voice_burst(struct hs_dmr_tx *t, uint8_t out[HS_DMR_BURST], int *vseq)
{
    static const uint8_t lcss[4] = { DMR_LCSS_FIRST, DMR_LCSS_CONT, DMR_LCSS_CONT, DMR_LCSS_LAST };
    static const uint8_t null_frag[4];
    int v = t->seq % 6;

    if (v == 0)
        dmr_burst_voice_sync(out, (const uint8_t(*)[9])t->q, DMR_SYNC_BS_VOICE);
    else if (v < 5)
        dmr_burst_voice_emb(out, (const uint8_t(*)[9])t->q, t->cc, 0, lcss[v - 1], t->frags[v - 1]);
    else
        dmr_burst_voice_emb(out, (const uint8_t(*)[9])t->q, t->cc, 0, DMR_LCSS_SINGLE, null_frag);
    *vseq = v;
    t->seq++;
    t->q_n = 0;
}

int hs_dmr_tx_frame(struct hs_dmr_tx *t, const uint8_t ambe[9], uint8_t out[HS_DMR_BURST], int *vseq)
{
    memcpy(t->q[t->q_n++], ambe, 9);
    memcpy(t->last, ambe, 9);
    t->have_last = 1;
    if (t->q_n < 3)
        return 0;
    dmr_voice_burst(t, out, vseq);
    return 1;
}

int hs_dmr_tx_end(struct hs_dmr_tx *t, uint8_t voice[HS_DMR_BURST], int *vseq, uint8_t term[HS_DMR_BURST])
{
    uint8_t full[12];
    int made = 0;

    if (t->q_n) {                       /* a partial burst: its last frame again in the gaps */
        while (t->q_n < 3)
            memcpy(t->q[t->q_n++], t->last, 9);
        dmr_voice_burst(t, voice, vseq);
        made = 1;
    }
    dmr_full_lc_make(t->lc, DMR_MASK_TERMINATOR_LC, full);
    dmr_burst_data(term, full, t->cc, DMR_DT_TERMINATOR_LC, DMR_SYNC_BS_DATA);
    return made;
}

/* the LC of a voice LC header or a terminator; 0 not one, or not readable */
static int dmr_lc_in(const uint8_t *burst, int dtype, uint8_t lc[12])
{
    return (dtype == DMR_DT_VOICE_LC_HEADER || dtype == DMR_DT_TERMINATOR_LC) && dmr_bptc196(burst, lc) &&
           dmr_full_lc_check(lc, dtype == DMR_DT_VOICE_LC_HEADER ? DMR_MASK_VOICE_LC_HEADER : DMR_MASK_TERMINATOR_LC);
}

enum hs_dmr_kind hs_dmr_rx(const uint8_t burst[HS_DMR_BURST], int frame_type, int dtype, uint8_t frames[3][9],
                           uint32_t *src, uint32_t *dst, int *group)
{
    uint8_t lc[12];
    dmr_lc_t f;

    if (frame_type == 0 || frame_type == 1) {   /* voice, voice sync (hbp.h HBP_FT_*) */
        dmr_voice_frames(burst, frames);
        return HSD_VOICE;
    }
    if (frame_type != 2 || !dmr_lc_in(burst, dtype, lc))
        return HSD_OTHER;
    dmr_lc_parse(lc, &f);
    *src = f.src;
    *dst = f.dst;
    *group = f.flco == DMR_FLCO_GROUP;
    return dtype == DMR_DT_VOICE_LC_HEADER ? HSD_HEADER : HSD_TERM;
}

void hs_dg_reset(struct hs_dgate *g)
{
    memset(g, 0, sizeof *g);
    g->crypt = -1;
    g->next = -1;
    dmr_emb_lc_reset(&g->emb);
    dmr_emb_cmp_reset(&g->cmp);
}

/* the voice from here on may be another call's: clear has to be said again,
 * and what is held is nobody's */
static void dg_doubt(struct hs_dgate *g)
{
    if (g->crypt == 0)
        g->crypt = -1;
    g->n = g->sus = g->sus_priv = 0;
    g->next = -1;
    dmr_emb_lc_reset(&g->emb);
    dmr_emb_cmp_reset(&g->cmp);
}

/* the LC @lc says @says (dmr_lc_privacy) */
static void dg_says(struct hs_dgate *g, int says, const uint8_t *lc)
{
    if (says > 0 || (says == 0 && g->crypt < 0))
        g->crypt = (int8_t)says;
    if (says == 0 && lc != g->lc)
        memcpy(g->lc, lc, sizeof g->lc);
    if (says >= 0)
        g->sus = 0;
}

/* fragment @k of the embedded LC of a call that said it is clear, its LC not
 * read whole with it. A call by other IDs has a gate of its own (hs_dg_in),
 * so the one to look for is the same talker's, encrypted: the LC known with
 * the other privacy bit. Anything else says nothing: a talker alias, or a
 * server that fills it with something of its own */
static void dg_watch(struct hs_dgate *g, int k, const uint8_t *frag)
{
    int priv;

    dmr_emb_cmp_add(&g->cmp, g->lc, k, frag);
    priv = dmr_emb_cmp_priv(&g->cmp);
    if (g->crypt == 0 && priv) {
        g->crypt = -1;                  /* held from this burst on, until its LC says it */
        g->sus = 1;
        g->sus_priv = 0;
        g->n = 0;
    } else if (g->sus == 1 && !priv && g->cmp.sn >= 2) {
        g->crypt = 0;                   /* some errors only, or the gap was a stall */
        g->sus = 0;
    }
    g->sus_priv |= g->sus && priv;
    if (g->sus && k == 3) {
        g->sus = 2;                     /* from here on: its LC */
        if (dmr_emb_cmp_same(&g->cmp))
            dg_says(g, 0, g->lc);
    }
}

static void dg_voice(struct hs_dgate *g, const uint8_t *burst, int place)
{
    uint8_t cc, pi, lcss, frag[4], lc[9];
    int says = -1;

    if (g->next >= 0 && place != g->next) {
        /* not the place due (six lost, a superframe, do not show): with no
         * stream number the voice may be another call's */
        if (!g->stream)
            dg_doubt(g);
        dmr_emb_lc_reset(&g->emb);
    }
    g->next = (int8_t)((place + 1) % 6);
    dmr_embedded(burst, frag);
    if (place && dmr_emb(burst, &cc, &pi, &lcss)) {
        if (dmr_emb_lc_add(&g->emb, lcss, frag, lc))
            dg_says(g, says = dmr_lc_privacy(lc), lc);
    } else {
        dmr_emb_lc_reset(&g->emb);      /* a new superframe, or a fragment lost */
    }
    if (says >= 0)
        dmr_emb_cmp_reset(&g->cmp);     /* it has said it */
    else if (place >= 1 && place <= 4 && (g->crypt == 0 || g->sus))
        dg_watch(g, place - 1, frag);
    if (g->bursts < 255)
        g->bursts++;
    if (g->n > HS_DG_HOLD - 3) {        /* full: the oldest go */
        memmove(g->f[0], g->f[3], sizeof g->f[0] * (HS_DG_HOLD - 3));
        g->n = HS_DG_HOLD - 3;
    }
    dmr_voice_frames(burst, &g->f[g->n]);
    g->n += 3;
}

enum hs_dmr_kind hs_dg_in(struct hs_dgate *g, const uint8_t burst[HS_DMR_BURST], int frame_type, int dtype,
                          uint32_t stream, uint32_t src, uint32_t dst, int priv, uint32_t now)
{
    int voice = frame_type == 0 || frame_type == 1, says = -1;
    enum hs_dmr_kind k = HSD_VOICE;
    uint8_t lc[12];

    if (!voice) {
        if (frame_type != 2)
            return HSD_OTHER;
        if (dtype == DMR_DT_PI_HEADER) {        /* that it is one says it: its content is not read */
            k = HSD_PI;
            says = 1;
        } else {
            if (!dmr_lc_in(burst, dtype, lc))
                return HSD_OTHER;
            k = dtype == DMR_DT_VOICE_LC_HEADER ? HSD_HEADER : HSD_TERM;
            says = dmr_lc_privacy(lc);
        }
    }
    if (!g->on || g->stream != stream || g->src != src || g->dst != dst || g->priv != !!priv) {
        hs_dg_reset(g);
        g->on = 1;
        g->stream = stream;
        g->src = src;
        g->dst = dst;
        g->priv = !!priv;
    } else if ((!stream && now - g->last_ms >= HS_DG_GAP_MS) || (k == HSD_HEADER && g->bursts)) {
        dg_doubt(g);
    } else if (now - g->last_ms >= HS_DG_GAP_MS && g->crypt == 0) {
        /* a numbered stream stalled: the same call, still clear. Only what
         * comes now waits, for three bursts at most, until a fragment has
         * shown that it is (dg_watch) */
        dg_doubt(g);
        g->sus = 1;
    }
    g->last_ms = now;
    if (voice)
        dg_voice(g, burst, frame_type == 1 ? 0 : dtype % 6);
    else if (k == HSD_TERM && g->sus && !g->sus_priv && !memcmp(lc, g->lc, sizeof g->lc))
        g->crypt = 0;                   /* the known clear call's own end: what waits is its */
    else if (k != HSD_TERM || says > 0)
        dg_says(g, says, lc);           /* (a PI header: says 1, no LC looked at) */
    if (k == HSD_HEADER)
        g->bursts = 0;
    if (g->crypt > 0)
        g->n = 0;
    return k;
}

/* ------------------------------------------------------------ YSF */

#define YSF_TX_FT 6                     /* the V/D mode 2 frames' data channels: 0..6, as the radio's own */

static void ysf_fich(ysf_fich_t *f, int fi, int fn)
{
    memset(f, 0, sizeof *f);
    f->fi = (uint8_t)fi;
    f->cs = 2;
    f->ft = YSF_TX_FT;
    f->fn = (uint8_t)fn;
    f->dt = YSF_DT_VD2;
}

static void ysf_hc_tc(struct hs_ysf_tx *t, int fi, uint8_t out[HS_YSF_FRAME])
{
    uint8_t dib[YSF_FRAME_DIBITS];
    ysf_fich_t f;

    ysf_fich(&f, fi, 0);
    ysf_tx_hc_tc(&f, fi, t->dst, t->src, dib);
    ysfn_pack(dib, out);
}

void hs_ysf_tx_begin(struct hs_ysf_tx *t, const char *src, const char *dst, uint8_t out[HS_YSF_FRAME])
{
    memset(t, 0, sizeof *t);
    format(t->src, sizeof t->src, "%s", src ? src : "");
    format(t->dst, sizeof t->dst, "%s", dst && dst[0] ? dst : "ALL");
    ysf_hc_tc(t, YSF_FI_HC, out);
}

static void ysf_vd2(struct hs_ysf_tx *t, uint8_t out[HS_YSF_FRAME])
{
    uint8_t dib[YSF_FRAME_DIBITS], dch[10];
    ysf_fich_t f;

    ysf_fich(&f, YSF_FI_CC, t->fn);
    ysf_vd2_dch(t->fn, t->dst, t->src, YSF_RADIO_ID, dch);
    ysf_tx_vd2(&f, dch, (const uint8_t(*)[9])t->q, dib);
    ysfn_pack(dib, out);
    t->fn = (t->fn + 1) % (YSF_TX_FT + 1);
    t->q_n = 0;
}

int hs_ysf_tx_frame(struct hs_ysf_tx *t, const uint8_t ambe[9], uint8_t out[HS_YSF_FRAME])
{
    memcpy(t->q[t->q_n++], ambe, 9);
    memcpy(t->last, ambe, 9);
    if (t->q_n < 5)
        return 0;
    ysf_vd2(t, out);
    return 1;
}

int hs_ysf_tx_end(struct hs_ysf_tx *t, uint8_t voice[HS_YSF_FRAME], uint8_t term[HS_YSF_FRAME])
{
    int made = 0;

    if (t->q_n) {
        while (t->q_n < 5)
            memcpy(t->q[t->q_n++], t->last, 9);
        ysf_vd2(t, voice);
        made = 1;
    }
    ysf_hc_tc(t, YSF_FI_TC, term);
    return made;
}

struct hs_ysf_rx {
    ysf_rx r;
};
static struct hs_ysf_rx ysf_rx_one;

struct hs_ysf_rx *hs_ysf_rx_get(void)
{
    return &ysf_rx_one;
}

void hs_ysf_rx_reset(struct hs_ysf_rx *r)
{
    ysf_rx_init(&r->r);
}

int hs_ysf_rx(struct hs_ysf_rx *r, const uint8_t frame[HS_YSF_FRAME], uint8_t voice[5][9], char src[11],
              int *header, int *term)
{
    uint8_t dib[YSF_FRAME_DIBITS];
    int got = 0;

    *header = *term = 0;
    src[0] = 0;
    ysfn_unpack(frame, dib);
    /* each packet holds one whole frame from its sync: the receiver starts
     * hunting at each, so a lost packet costs only its own frame */
    ysf_rx_reset(&r->r);
    for (int i = 0; i < YSF_FRAME_DIBITS; i++) {
        ysf_rx_event_t e = ysf_rx_dibit(&r->r, dib[i]);

        if (e != YSF_RX_FRAME)
            continue;
        if (!r->r.fich_ok)
            break;
        if (r->r.fich.fi == YSF_FI_HC || r->r.fich.fi == YSF_FI_TC) {
            *header = r->r.fich.fi == YSF_FI_HC;
            *term = r->r.fich.fi == YSF_FI_TC;
            if (r->r.dch_n && r->r.dch_ok[0])
                ysf_callsign(r->r.dch[0] + 10, src);    /* CSD1: destination 10, source 10 */
        } else if (r->r.voices == 5) {
            memcpy(voice, r->r.voice, sizeof r->r.voice);
            got = 5;
            if (r->r.fich.dt == YSF_DT_VD2 && r->r.fich.fn == 1 && r->r.dch_n && r->r.dch_ok[0])
                ysf_callsign(r->r.dch[0], src);         /* V/D 2's FN 1: the source */
        }
        break;
    }
    return got;
}

/* ------------------------------------------------------------ M17 */

void hs_m17_tx_begin(struct hs_m17_tx *t, const char *dst, const char *src)
{
    uint8_t lsf[M17_LSF_BYTES];

    memset(t, 0, sizeof *t);
    m17_lsf_make(lsf, dst && dst[0] ? dst : "", src ? src : "", 0);
    memcpy(t->lich, lsf, sizeof t->lich);
}

int hs_m17_tx_frame(struct hs_m17_tx *t, const uint8_t c2[8], uint8_t payload[16], uint16_t *fn)
{
    if (!t->have_half) {
        memcpy(t->half, c2, 8);
        t->have_half = 1;
        return 0;
    }
    memcpy(payload, t->half, 8);
    memcpy(payload + 8, c2, 8);
    t->have_half = 0;
    *fn = t->fn;
    t->fn = (uint16_t)((t->fn + 1) & 0x7FFF);
    return 1;
}

int hs_m17_tx_end(struct hs_m17_tx *t, uint8_t payload[16], uint16_t *fn)
{
    if (!t->have_half)
        return 0;
    return hs_m17_tx_frame(t, t->half, payload, fn);
}

void hs_m17_src(const uint8_t lich[28], char out[10])
{
    m17_address(lich + 6, out);
}

/* ------------------------------------------------------------ D-STAR */

void hs_dstar_tx_begin(struct hs_dstar_tx *t, const uint8_t hdr41[41], const char *msg)
{
    memset(t, 0, sizeof *t);
    memcpy(t->hdr, hdr41, sizeof t->hdr);
    format(t->msg, sizeof t->msg, "%s", msg ? msg : "");
}

int hs_dstar_tx_frame(struct hs_dstar_tx *t, uint8_t slow[3])
{
    int seq = (int)(t->n % 21);

    dstar_tx_slow_data(t->hdr, t->msg, t->n, slow);
    t->n++;
    return seq;
}
