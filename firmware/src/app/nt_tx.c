/* Network Terminal mode's transmit framing: see nt_tx.h */
#include "lib.h"
#include "hs_core.h"
#include "hs_frame.h"
#include "hbp.h"
#include "ysfnet.h"
#include "m17net.h"
#include "dextra.h"
#include "dmr_l2.h"
#include "nt_tx.h"

void nt_tx_begin(struct nt_tx *t, const struct nt_tx_ctx *x, uint32_t stream)
{
    memset(t, 0, sizeof *t);
    t->x = *x;
    t->x.call[sizeof t->x.call - 1] = 0;
    t->x.ref[sizeof t->x.ref - 1] = 0;
    t->x.dst_call[sizeof t->x.dst_call - 1] = 0;
    t->x.my[sizeof t->x.my - 1] = 0;
    t->x.my2[sizeof t->x.my2 - 1] = 0;
    t->stream = stream ? stream : 1;
}

/* who speaks: a relayed RF call's speaker, else (Terminal) we do */
static const char *speaker(const struct nt_tx *t)
{
    return t->x.my[0] ? t->x.my : t->x.call;
}

static void out(struct nt_tx *t, int n, nt_send_fn send, void *arg)
{
    if (n > 0) {
        send(arg, t->pkt, n);
        t->packets++;
    }
}

/* ------------------------------------------------------------ DMR */
static void dmrd(struct nt_tx *t, const uint8_t burst[HS_DMR_BURST], int ft, int dtype, nt_send_fn send, void *arg)
{
    struct hbp_dmrd d;

    memset(&d, 0, sizeof d);
    d.seq = t->seq++;
    d.src = t->x.src;
    d.dst = t->x.dst;
    d.rptr = t->x.rptr;
    d.slot = t->x.slot == 1 ? 1 : 2;
    d.priv = t->x.priv == 1;            /* a group call to the talk group; a relayed private call to its ID */
    d.frame_type = (uint8_t)ft;
    d.dtype = (uint8_t)dtype;
    d.stream = t->stream;
    d.burst = burst;
    out(t, hbp_dmrd(t->pkt, &d), send, arg);
}

static void dmr_voice(struct nt_tx *t, int vseq, nt_send_fn send, void *arg)
{
    dmrd(t, t->buf, vseq == 0 ? HBP_FT_VOICE_SYNC : HBP_FT_VOICE, vseq, send, arg);
}

/* ------------------------------------------------------------ YSF */
static void ysfd(struct nt_tx *t, const uint8_t frame[HS_YSF_FRAME], int end, nt_send_fn send, void *arg)
{
    const char *dst = t->x.dst_call[0] ? t->x.dst_call : "ALL";

    out(t, ysfn_data(t->pkt, t->x.call, speaker(t), dst, (uint8_t)(t->seq++ & 0x7F), end, frame), send, arg);
}

/* ------------------------------------------------------------ DExtra */
static void dsvt_voice(struct nt_tx *t, int last, nt_send_fn send, void *arg)
{
    uint8_t slow[3];
    int seq = hs_dstar_tx_frame(&t->f.s, slow);

    out(t, dsvt_voice_packet(t->pkt, (uint16_t)t->stream, seq, last, t->pend, slow), send, arg);
}

/* ------------------------------------------------------------ M17 */
static void m17_packet(struct nt_tx *t, int last, nt_send_fn send, void *arg)
{
    out(t, m17n_stream(t->pkt, (uint16_t)t->stream, t->f.m.lich, t->pend_fn, last, t->pend), send, arg);
}

/* ------------------------------------------------------------ P25 */
int (*nt_tx_p25_build)(int slot, const uint8_t *voice, uint32_t source, uint32_t tg, uint8_t *out, int cap);

/* @what: sbx_p25_build's slot, -1 the start, 18 the end */
static void p25_packet(struct nt_tx *t, int what, const uint8_t *f, nt_send_fn send, void *arg)
{
    if (nt_tx_p25_build)
        out(t, nt_tx_p25_build(what, f, t->x.src, t->x.dst, t->pkt, sizeof t->pkt), send, arg);
}

/* the first frame's start: the header */
static void start(struct nt_tx *t, nt_send_fn send, void *arg)
{
    t->started = 1;
    switch (t->x.net) {
    case HSN_DMR:
        hs_dmr_tx_begin(&t->f.d, t->x.src, t->x.dst, t->x.priv == 1, t->x.cc, t->buf);
        dmrd(t, t->buf, HBP_FT_DATA_SYNC, DMR_DT_VOICE_LC_HEADER, send, arg);
        break;
    case HSN_YSF:
        hs_ysf_tx_begin(&t->f.y, speaker(t), t->x.dst_call, t->buf);
        ysfd(t, t->buf, 0, send, arg);
        break;
    case HSN_M17:
        hs_m17_tx_begin(&t->f.m, t->x.dst_call, speaker(t));
        break;
    case HSN_P25:
        p25_packet(t, -1, 0, send, arg);
        break;
    case HSN_DEXTRA: {
        char call8[DEXTRA_CALL_LEN + 1];
        uint8_t hdr[41];

        /* RPT1 our call (the gateway); MY1 / MY2 the speaker */
        if (dextra_call8(t->x.call, call8) ||
            dextra_relay_header(hdr, t->x.ref, t->x.mod, call8, t->x.my[0] ? t->x.my : call8, t->x.my2)) {
            t->dead = 1;                /* no header can be made: nothing goes */
            break;
        }
        hs_dstar_tx_begin(&t->f.s, hdr, "");
        out(t, dsvt_header_packet(t->pkt, (uint16_t)t->stream, hdr), send, arg);
        break;
    }
    }
}

void nt_tx_frame(struct nt_tx *t, const uint8_t *f, nt_send_fn send, void *arg)
{
    int v;
    uint16_t fn;

    if (!t->started)
        start(t, send, arg);
    t->frames++;
    switch (t->x.net) {
    case HSN_DMR:
        if (hs_dmr_tx_frame(&t->f.d, f, t->buf, &v))
            dmr_voice(t, v, send, arg);
        break;
    case HSN_YSF:
        if (hs_ysf_tx_frame(&t->f.y, f, t->buf))
            ysfd(t, t->buf, 0, send, arg);
        break;
    case HSN_M17:
        if (hs_m17_tx_frame(&t->f.m, f, t->buf, &fn)) {
            if (t->have_pend)
                m17_packet(t, 0, send, arg);
            memcpy(t->pend, t->buf, M17N_PAYLOAD);
            t->pend_fn = fn;
            t->have_pend = 1;
        }
        break;
    case HSN_DEXTRA:
        if (t->dead)
            break;
        if (t->have_pend)
            dsvt_voice(t, 0, send, arg);
        memcpy(t->pend, f, 9);
        t->have_pend = 1;
        break;
    case HSN_P25:
        p25_packet(t, t->seq, f, send, arg);
        t->seq = (uint8_t)((t->seq + 1) % 18);
        break;
    }
}

void nt_tx_end(struct nt_tx *t, nt_send_fn send, void *arg)
{
    int v;
    uint16_t fn;

    if (!t->started)
        return;                         /* no frame: nothing was sent, nothing to end */
    switch (t->x.net) {
    case HSN_DMR:
        if (hs_dmr_tx_end(&t->f.d, t->buf, &v, t->buf2))
            dmr_voice(t, v, send, arg);
        dmrd(t, t->buf2, HBP_FT_DATA_SYNC, DMR_DT_TERMINATOR_LC, send, arg);
        break;
    case HSN_YSF:
        if (hs_ysf_tx_end(&t->f.y, t->buf, t->buf2))
            ysfd(t, t->buf, 0, send, arg);
        ysfd(t, t->buf2, 1, send, arg);
        break;
    case HSN_M17:
        if (hs_m17_tx_end(&t->f.m, t->buf, &fn)) {
            if (t->have_pend)
                m17_packet(t, 0, send, arg);
            memcpy(t->pend, t->buf, M17N_PAYLOAD);
            t->pend_fn = fn;
            t->have_pend = 1;
        }
        if (t->have_pend)
            m17_packet(t, 1, send, arg);
        break;
    case HSN_DEXTRA:
        if (t->have_pend)
            dsvt_voice(t, 1, send, arg);
        break;
    case HSN_P25:
        p25_packet(t, 18, 0, send, arg);
        break;
    }
    t->have_pend = 0;
    t->started = 0;
}
