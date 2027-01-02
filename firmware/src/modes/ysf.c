/* YSF (System Fusion, C4FM) on the ARM: the receiver that was the
 * SHARC's (dsp/dv/rx_ysf.c, as OpenDMR's ysf_radio.c) and a transmitter.
 *
 * Receiving: the discriminator at 24 kHz into p25_demod.c set up with
 * YSF's 20-symbol sync (the same C4FM as P25: 4800 symbols/s, root raised
 * cosine 0.2), ysf_core.c the frames (FICH, DCH, voice), each AMBE+2
 * frame to the vocoder (modes.h dv_voice, codec 1) as soon as it is in.
 * The calls, through SET > DV Modes' DG-ID (dv_filter.h; 0, the default,
 * all: a frame of another DG-ID is not taken):
 *   - a call starts with a header (HC), or late, with a V/D frame whose
 *     FICH decoded;
 *   - the voice of V/D mode 1 and 2 frames is played (5 AMBE+2 frames
 *     each), a frame too damaged as silence; Voice FR's full-rate voice
 *     (VW) goes to the vocoder's IMBE (codec 3), as P25's;
 *   - it is over with a terminator (TC), or with no frame for
 *     CALL_TIMEOUT.
 *
 * Transmitting, as OpenDMR's ysf_radio.c: TX_LEAD dibits of preamble, a
 * header (HC), then V/D mode 2 frames (FT 6: DCH frames 0..6 in turn, the
 * destination "ALL", our callsign), 5 AMBE+2 frames each, the transmit
 * audio at 8 kHz through vocoder/ambe_enc.c. A frame goes out as far as
 * its voice is encoded: it is built again as each AMBE frame comes; one
 * not there when its dibits are due goes as silence (underruns). The
 * dibits through txmod.c's root raised cosine 0.2, 900 Hz a unit (wide:
 * +-2700 Hz), at 24 kHz. The end (tx_stop(), as ysf_radio.c): the audio
 * no longer encoded, the frames queued sent, the V/D frame finished with
 * silence, then the terminator (TC). */
#include <string.h>
#include "modes.h"
#include "ysf.h"
#include "p25_demod.h"
#include "ysf_core.h"
#include "dv_call.h"
#include "dv_filter.h"
#include "txmod.h"
#include "ambe.h"
#include "imbe.h"
#include "settings.h"
#include "dv_area.h"
#include "dv_tx.h"
#include "dv_feed.h"

#define RATE LINK_RATE
#define CALL_TIMEOUT (350 * (RATE / 1000))     /* samples: 3.5 frames */
#define VOICE_BAD 9             /* V/D mode 2: a voice frame with more of its
                                   27 triplets split is played as silence */
#define VD1_BAD 6               /* V/D mode 1: Golay corrections, more:
                                   silence */

struct ysf_stats ysf_stats;

/* AMBE+2's silence, as DMR sends it (MMDVM's) */
static const uint8_t SILENCE[9] = { 0xB9, 0xE8, 0x81, 0x52, 0x61, 0x73, 0x00, 0x2A, 0x6B };

/* ---- receiving ---- */

/* hunting: 17 of the 20 signs right; the equaliser's middle tap YSF's
 * (p25_demod.h, ysf_radio.c) */
static const p25_demod_sync YSF_DEMOD_SYNC = { YSF_SYNC, YSF_SYNC_DIBITS, 17, 259 };

static p25_demod *const demod = &dv_area.ysf.demod;   /* dv_area.h */
static ysf_rx yrx;
static int active;              /* a call is played */
static int taken;               /* the frame being read belongs to it */
static uint32_t now;            /* samples since the start */
static uint32_t last_frame;     /* now at the call's last frame */
static char call_src[YSF_CALL_LEN + 1], call_dst[YSF_CALL_LEN + 1];   /* sent */

static void call_begin(void)
{
    if (!active) {
        active = 1;
        ysf_stats.calls++;
        dvf_heard_pass(DVF_YSF, 1);
        call_src[0] = call_dst[0] = 0;
        dv_call_begin(DV_MODE_YSF);
    }
    last_frame = now;
}

static void call_end(void)
{
    if (active) {
        active = 0;
        dv_call_end();
    }
}

/* a callsign of the call (10 bytes, space padded) to the display, if new */
static void call_sign(int field, char *sent, const uint8_t *in)
{
    char c[YSF_CALL_LEN + 1];

    ysf_callsign(in, c);
    if (!c[0] || !strcmp(c, sent))
        return;
    strcpy(sent, c);
    dv_call_text(field, c, (int)strlen(c));
    dvf_heard_call(DVF_YSF, field == DV_T_DST, c);
}

/* the frame's data channel: the callsigns, as OpenDMR's ysf_radio.c reads
 * them (the header's CSD1 the destination and the caller; V/D mode 2
 * frame 0 the destination, frame 1 the caller; V/D mode 1 frame 0 CSD1) */
static void call_signs(void)
{
    const ysf_fich_t *f = &yrx.fich;

    if (!active || !yrx.dch_n || !yrx.dch_ok[0] || (f->fi != YSF_FI_HC && !taken))
        return;
    if (f->fi == YSF_FI_HC || (f->dt == YSF_DT_VD1 && f->fn == 0)) {
        call_sign(DV_T_DST, call_dst, yrx.dch[0]);
        call_sign(DV_T_SRC, call_src, yrx.dch[0] + YSF_CALL_LEN);
    } else if (f->dt == YSF_DT_VD2 && f->fn == 0) {
        call_sign(DV_T_DST, call_dst, yrx.dch[0]);
    } else if (f->dt == YSF_DT_VD2 && f->fn == 1) {
        call_sign(DV_T_SRC, call_src, yrx.dch[0]);
    }
}

/* a voice segment: played, or silence when too damaged */
static void voice(int j)
{
    int bad = yrx.fich.dt == YSF_DT_VD1 ? yrx.voice_err[j] > VD1_BAD
                                        : yrx.voice_err[j] > VOICE_BAD;

    if (!taken)
        return;
    last_frame = now;
    if (bad)
        ysf_stats.voice_bad++;
    if (dv_voice)
        dv_voice(1, bad ? SILENCE : yrx.voice[j], 9);
    ysf_stats.voice++;
}

/* a Voice FR voice frame: as it is, the vocoder bridges a damaged one */
static void voice_fr(void)
{
    uint8_t u[88];
    imbe_errors e;

    if (!taken)
        return;
    last_frame = now;
    imbe_decode_frame(yrx.imbe, u, &e);     /* only for the count: a wrong bit order would show there */
    ysf_stats.vfr_err += (uint32_t)e.etotal;
    ysf_stats.vfr++;
    if (dv_voice)
        dv_voice(3, yrx.imbe, 18);
}

/* a frame's FICH in: the call begins or ends now, not at the frame's end */
static void on_fich(void)
{
    const ysf_fich_t *f = &yrx.fich;
    int vd = f->dt == YSF_DT_VD1 || f->dt == YSF_DT_VD2 || f->dt == YSF_DT_VFR;

    taken = 0;
    ysf_stats.fichs++;
    if (!yrx.fich_ok)
        ysf_stats.fich_bad++;
    ysf_stats.last_fich = (uint32_t)(f->dt << 8 | f->fi << 4 | (yrx.sync_wrong & 15));
    if (yrx.fich_ok) {
        dvf_heard_code(DVF_YSF, f->sc);
        if (!dvf_ysf_ok(&dv_filter, f->sc)) {
            dvf_heard_pass(DVF_YSF, 0);
            return;                     /* another DG-ID: not taken, its TC neither */
        }
    }
    if (f->fi == YSF_FI_TC) {
        call_end();
        return;
    }
    if (f->fi != YSF_FI_HC && f->fi != YSF_FI_CC)
        return;
    if (!active && !yrx.fich_ok)        /* late entry only on a FICH that decoded */
        return;
    call_begin();
    taken = vd;                         /* data: not played */
}

static void on_dibit(void *ctx, int d)
{
    (void)ctx;
    if (d == P25_DEMOD_LOST) {
        ysf_rx_reset(&yrx);
        return;
    }
    switch (ysf_rx_dibit(&yrx, (uint8_t)d)) {
    case YSF_RX_FICH:
        on_fich();
        break;
    case YSF_RX_VOICE:
        voice(yrx.voice_j);
        break;
    case YSF_RX_VFR:
        voice_fr();
        break;
    case YSF_RX_FRAME:
        if (yrx.voices == 5)            /* the last voice segment: in with the end */
            voice(4);
        if (yrx.vfr)
            voice_fr();
        call_signs();
        break;
    default:
        break;
    }
}

static void ysf_rx_start(void)
{
    p25_demod_init_sync(demod, on_dibit, NULL, &YSF_DEMOD_SYNC);
    ysf_rx_init(&yrx);
    call_end();
    taken = 0;
    now = last_frame = 0;
}

static void ysf_rx_samples(const int16_t *x, int n)
{
    p25_demod_samples(demod, x, n);
    now += (uint32_t)n;
    ysf_stats.syncs = demod->syncs;
    ysf_stats.lost = demod->lost;
    if (active && now - last_frame >= CALL_TIMEOUT)
        call_end();
    dv_call_tick(now / (RATE / 1000));
}

/* ---- transmitting ---- */

static char tx_src[11];        /* our call sign (SET > My Station), at each start */
#define TX_SRC  tx_src
/* the destination: SET > DV Modes' TX settings once YSF's bench lock
   is off (dv_tx.h), else ALL (group / CQ), as always; at each start */
static char tx_dst[11];
#define TX_DST  tx_dst
#define TX_ALL  "**********"
#define TX_LEAD 192             /* the preamble's dibits (40 ms), ysf_radio.c's */
#define TX_FT   6               /* the V/D mode 2 frames' DCH: 0 .. 6 */
#define QN 12                   /* AMBE frames queued at most */

static struct txmod mod;
static ambe_encoder *const enc = &dv_area.ysf.enc;
static ysf_fich_t fich;
static uint8_t frame_d[YSF_FRAME_DIBITS];      /* the frame being sent */
static int frame_i;             /* its next dibit */
static int frame_n;             /* -2 the preamble, -1 the header, then V/D frames */
static int ending, done;        /* tx_stop() asked; the TC sent */
static int tc;                  /* frame_d is the TC */
static uint8_t voice9[5][9];    /* the V/D frame's voice */
static int have;                /* frames of it in voice9 */
static uint8_t silence[9];      /* our encoder's silent frame */
static int16_t pcm[AMBE_N];
static int nin;
static uint8_t queue[QN][9];
static int q_rd, q_n;

/* V/D mode 2 frame being sent: its voice frame j's first dibit (the
 * frame's 5 blocks of 72 dibits after sync and FICH: 20 of the DCH, then
 * 52 of voice) */
#define VOICE_AT(j) (120 + 72 * (j) + 20)

static void vd2_make(void)
{
    uint8_t dch[10];
    int fn = frame_n % (TX_FT + 1);

    fich.fn = (uint8_t)fn;
    ysf_vd2_dch(fn, TX_DST, TX_SRC, YSF_RADIO_ID, dch);
    ysf_tx_vd2(&fich, dch, (const uint8_t(*)[9])voice9, frame_d);
}

/* the next dibit to send; -1 nothing more (the TC sent) */
static int next_dibit(void)
{
    if (done)
        return -1;
    if (tc && frame_i == YSF_FRAME_DIBITS) {            /* the TC was the last */
        done = 1;
        return -1;
    }
    if (ending && frame_n >= 0 && frame_i == YSF_FRAME_DIBITS && !q_n) {
        ysf_tx_hc_tc(&fich, YSF_FI_TC, TX_DST, TX_SRC, frame_d);   /* nothing queued: the end */
        tc = 1;
        frame_i = 0;
    } else if (frame_n == -2 && frame_i == TX_LEAD) {   /* the header */
        ysf_tx_hc_tc(&fich, YSF_FI_HC, TX_DST, TX_SRC, frame_d);
        frame_n = -1;
        frame_i = 0;
    } else if (frame_i == YSF_FRAME_DIBITS) {          /* the next V/D frame */
        frame_n++;
        frame_i = 0;
        have = 0;
        ysf_stats.tx_frames++;
    }
    if (frame_n >= 0 && !tc) {
        int changed = 0;

        /* its voice as it is encoded, in order; a frame still missing
         * when its dibits are due: silence in its place */
        while (have < 5 && q_n) {
            memcpy(voice9[have++], queue[q_rd], 9);
            q_rd = (q_rd + 1) % QN;
            q_n--;
            changed = 1;
        }
        while (have < 5 && frame_i >= VOICE_AT(have)) {
            memcpy(voice9[have++], silence, 9);
            if (!ending)                /* the end's silence is no underrun */
                ysf_stats.underruns++;
            changed = 1;
        }
        if (changed || frame_i == 0) {
            for (int j = have; j < 5; j++)      /* not in yet: built again later */
                memcpy(voice9[j], silence, 9);
            vd2_make();
        }
    }
    return frame_d[frame_i++] & 3;
}

static float next_symbol(void)
{
    static const float level[4] = { 1.0f, 3.0f, -1.0f, -3.0f };   /* 00 +1, 01 +3, 10 -1, 11 -3 */
    int d = next_dibit();

    return d < 0 ? 0.0f : level[d];
}

static void ysf_tx_start(void)
{
    struct settings s;
    int n = 0;

    settings_get(&s);
    for (; n < 8 && s.my_call[n]; n++)  /* up to 8, the rest NUL */
        tx_src[n] = s.my_call[n];
    for (; n < 11; n++)
        tx_src[n] = 0;
    struct dv_tx_cfg t;

    dv_tx_effective(DVTX_YSF, &s, &t);
    memcpy(tx_dst, t.ysf_dst[0] ? t.ysf_dst : TX_ALL, sizeof tx_dst);   /* NUL-ended either way */
    if (dv_feed && dv_feed->my[0]) {    /* the hotspot (dv_feed.h): the network's caller */
        memset(tx_src, 0, 11);
        for (n = 0; n < 10 && dv_feed->my[n]; n++)
            tx_src[n] = dv_feed->my[n];
    }
    if (dv_feed)
        memcpy(tx_dst, dv_feed->dst[0] ? dv_feed->dst : TX_ALL, sizeof tx_dst);
    int16_t zero[AMBE_N];

    txmod_rrc(&mod, RATE, 4800, 0.2f, 900.0f);
    memset(&fich, 0, sizeof fich);
    fich.cs = 2;
    fich.ft = TX_FT;
    fich.dt = YSF_DT_VD2;
    fich.sc = t.ysf_dgid;               /* the DG-ID, where our receiver reads it; 0 as always */
    ambe_enc_init(enc);
    memset(zero, 0, sizeof zero);
    for (int i = 0; i <= AMBE_ENC_DELAY; i++)   /* a silent frame, for underruns */
        ambe_enc_frame(enc, zero, silence);
    ambe_enc_init(enc);
    nin = 0;
    q_rd = q_n = 0;
    ysf_tx_preamble(frame_d, TX_LEAD);
    frame_i = 0;
    frame_n = -2;
    have = 0;
    ending = done = tc = 0;
    ysf_stats.tx_starts++;
}

static void ysf_tx_stop(void)
{
    ending = 1;
}

/* a sample of the audio into the encoder; its frames into the queue */
static void encode(int16_t mic)
{
    if (dv_feed) {                      /* the hotspot's frames, not the encoder's (dv_feed.h) */
        uint8_t f[9];

        if (dv_feed_step(&nin, 1, f) && q_n < QN) {
            memcpy(queue[(q_rd + q_n) % QN], f, 9);
            q_n++;
        }
        return;
    }
    pcm[nin++] = mic;
    if (nin == AMBE_N) {
        uint8_t f[9];

        nin = 0;
        if (ambe_enc_frame(enc, pcm, f) && q_n < QN) {
            memcpy(queue[(q_rd + q_n) % QN], f, 9);
            q_n++;
        }
    }
}

static int ysf_tx_sample(int16_t mic, int16_t out[LINK_TX_PER])
{
    int a = mic < 0 ? -mic : mic;

    if (a > ysf_stats.tx_peak)
        ysf_stats.tx_peak = a;
    if (!ending)                        /* the audio after the end: not sent */
        encode(mic);
    for (int i = 0; i < LINK_TX_PER; i++) {
        float hz = txmod_sample(&mod, next_symbol);
        int d = (int)(hz * (32767.0f / LINK_DEV_FULL));

        out[i] = (int16_t)(d > 32767 ? 32767 : d < -32767 ? -32767 : d);
    }
    return !done;
}

const struct dv_mode dv_ysf = {
    "YSF", ysf_rx_start, ysf_rx_samples, ysf_tx_start, ysf_tx_sample, ysf_tx_stop, 0, 0     /* tx_per, tx_step: LINK_TX_PER, LINK_STEP */
};
