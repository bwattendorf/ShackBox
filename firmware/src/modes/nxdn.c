/* NXDN on the ARM, NXDN48 (2400 symbols/s, 6.25 kHz) and NXDN96 (4800,
 * 12.5 kHz): the receiver that was the SHARC's (dsp/dv/rx_nxdn.c, as
 * OpenDMR's nxdn_radio.c) and a transmitter.
 *
 * Receiving: the discriminator at 24 kHz into nxdn_core.c (10 samples a
 * symbol NXDN48, 5 NXDN96), which finds the frames and decodes them; the
 * calls without a filter on the unit called, through SET > DV Modes' RAN
 * (dv_filter.h; 0, the default, any): every call of that RAN is played.
 *   - A frame whose SACCH holds another RAN is dropped; with a RAN set, a
 *     call starts only on a SACCH of it (a FACCH1 has no RAN).
 *   - A frame counts when its LICH's parity holds, or, in a call, when it
 *     carries voice (coasting through a bad LICH).
 *   - A call starts, and a RAN is said to be heard, only on what noise,
 *     FM audio and other modes do not give (alone(), a_vcall(), follows()). A CRC that
 *     holds is not enough: the SACCH's is 6 bits, and on an empty channel
 *     one held by chance every 10 s ("NXDN heard" with nobody there,
 *     fixed 2026-12-26; tests/test_dv_heard.c). One frame does when nearly
 *     all of its LICH and SACCH bits are as its content is sent and its
 *     voice is AMBE, or with a VCALL; else a second one that goes with it (follows()). The first
 *     one's voice is then played too.
 *   - Its frames' voice (two halves of two AMBE+2 frames each) goes to
 *     the vocoder (modes.h dv_voice, codec 1).
 *   - It is over with a TX_REL (in a FACCH1 or the SACCH superframe), or
 *     with no voice for CALL_TIMEOUT.
 *
 * Transmitting, as OpenDMR's nxdn_radio.c: TX_LEAD symbols of +3 -3, the
 * preamble and a first frame with the VCALL in both FACCH1s, then frames
 * of 4 AMBE+2 frames (80 ms of voice) with the VCALL in their SACCH
 * superframe; the transmit audio at 8 kHz through vocoder/ambe_enc.c. A
 * frame NXDN48 is 80 ms, the voice's pace; NXDN96's 40 ms, so there each
 * voice frame follows a frame of the VCALL in both FACCH1s (as the
 * commercial repeater OpenDMR heard sends them: voice every other frame).
 * A frame goes out as far as its voice is encoded (built again as each
 * AMBE frame comes); one not there when its symbols are due goes as
 * silence (underruns). The symbols through txmod.c's root raised cosine
 * 0.2 and a one-symbol hold (TS 1-A's transmit filter), 350 Hz a unit
 * NXDN48 (+-1050 Hz), 800 NXDN96 (+-2400), at 24 kHz. RAN TX_RAN, source
 * TX_SRC, group TX_DST. The end (tx_stop(), as nxdn_radio.c): the audio
 * no longer encoded, the frames queued sent, the voice frame finished
 * with silence, then the last frame (nxdn_tx_end(): the TX_REL). */
#include <string.h>
#include "modes.h"
#include "nxdn.h"
#include "nxdn_core.h"
#include "dv_call.h"
#include "dv_filter.h"
#include "txmod.h"
#include "ambe.h"
#include "settings.h"
#include "dv_area.h"
#include "dv_tx.h"
#include "dv_feed.h"

#define RATE LINK_RATE
#define CALL_TIMEOUT (320 * (RATE / 1000))     /* samples: 4 NXDN48 frames */

#if NXDN_FS != LINK_RATE
#error "nxdn_core.c's rate is not the link's"
#endif

struct nxdn_stats nxdn_stats;

static int nxdn96;              /* the mode on: NXDN96, else NXDN48 */

/* ---- receiving ---- */

static nxdn_rx *const nxr = &dv_area.nxdn.rx;         /* dv_area.h */
static nxdn_sacch_super super;  /* the SACCH superframe being gathered */
static int active;              /* a call is played */
static uint32_t now;            /* samples since the start */
static uint32_t last_voice;     /* now at the last voice frame */
static int ran = -1;            /* the RAN of the call's last good SACCH; -1 none */
static nxdn_frame_t held;       /* no call yet: a frame with a good SACCH, not enough alone */
static int have_held;

static void call_begin(void)
{
    if (!active) {
        active = 1;
        last_voice = now;
        nxdn_stats.calls++;
        dvf_heard_pass(DVF_NXDN, 1);
        dv_call_begin(nxdn96 ? DV_MODE_NXDN96 : DV_MODE_NXDN48);
    }
}

static void call_end(void)
{
    memset(&super, 0, sizeof super);
    have_held = 0;
    ran = -1;
    if (active) {
        active = 0;
        dv_call_end();
    }
}

/* @f, its SACCH's CRC holding, is a real frame by itself: of its LICH's and
 * SACCH's 68 bits few are not as its content is sent, and its voice is AMBE
 * (the bits its four frames' eight Golay codes corrected are few). Measured
 * (tests/test_dv_heard.c's channel, 2026-12-26), a CRC held by chance 480
 * times on an empty channel, an FM voice and P25: 8 bits or more, 4 of them
 * under 9, and 19 corrected or more, most 22 to 24; real ones at 7 dB in
 * 12.5 kHz: 0 to 5, and 0 to 15 */
#define FSW_SURE 3891                   /* 0.95: the FSW's correlation, Q12 */

static int alone(const nxdn_frame_t *f)
{
    uint8_t d49[49];
    int bad = 0;

    if (f->wrong > 11)
        return 0;
    if (f->halves != 3)                 /* no whole frame of voice: its FSW good as well */
        return f->wrong <= 6 || (f->wrong <= 8 && f->fsw_corr >= FSW_SURE);
    for (int k = 0; k < 4; k++)
        bad += ambe_decode_frame(f->vch[k], d49);
    return bad <= (f->wrong <= 6 ? 21 : f->wrong <= 8 ? 19 : 16);
}

/* @f is a frame of the transmission @held is one of, both together: to the
 * symbol a whole number of frames later (*@frames), both of a voice call's
 * SACCH superframe, this part of it the one due (voice may be in every other
 * frame: NXDN96), which another mode's frames, repeating, are not; and
 *   - a good SACCH with the same RAN, within FOLLOW frames; or
 *   - its SACCH damaged, but the bits of its part and RAN nearly all as
 *     due, the same LICH and a clear FSW, within NEAR. A weak signal needs
 *     this one: at 5 dB its SACCH's CRC holds in one frame of two */
#define FOLLOW   16
#define NEAR     4
#define FSW_SEEN 3072                   /* 0.75; nxdn_core.c hunting takes 0.85, but here it is due */

static int follows(const nxdn_frame_t *f, uint32_t *frames)
{
    uint32_t sym = nxdn96 ? 5 : 10, len = NXDN_FRAME_SYMS * sym, d = f->at - held.at, n = (d + len / 2) / len;
    uint32_t off = d - n * len;

    *frames = n;
    if (n < 1 || n > FOLLOW || off + sym > 2 * sym || NXDN_LICH_FUNC(held.lich) != 2 || !f->lich_ok ||
        NXDN_LICH_FUNC(f->lich) != 2)
        return 0;
    for (uint32_t step = n; ; step = n / 2) {
        uint8_t sr = (uint8_t)((held.sacch_sr & 0x3F) | (((uint32_t)(held.sacch_sr >> 6) - step) & 3u) << 6);

        if (f->sacch_ok ? f->sacch_sr == sr :
            n <= NEAR && f->lich == held.lich && f->fsw_corr >= FSW_SEEN && nxdn_sr_wrong(f, sr) <= 3)
            return 1;
        if (step != n || (n & 1))
            return 0;
    }
}

/* a VCALL of @f that is one: its FACCH1's CRC12 holds by chance as well,
 * about once in 7 hours with the message's type right: something else of the
 * frame with it */
#define FSW_VCALL 3686                  /* 0.90 */

static int a_vcall(const nxdn_frame_t *f)
{
    uint8_t type;
    uint16_t src, dst;

    for (int h = 0; h < 2; h++)
        if ((f->facch_ok & (1u << h)) && (f->facch[h][0] & 0x3F) == NXDN_MSG_VCALL &&
            nxdn_msg_call(f->facch[h], 10, &type, &src, &dst))
            return f->sacch_ok || f->fsw_corr >= FSW_VCALL ||
                   (f->facch_ok == 3 && !memcmp(f->facch[0], f->facch[1], 10));
    return 0;
}

/* a VCALL or a TX_REL, from a FACCH1 or the SACCH superframe; 1 a TX_REL */
static int message(const uint8_t *msg, int len)
{
    uint8_t type;
    uint16_t src, dst;

    if (!nxdn_msg_call(msg, len, &type, &src, &dst))
        return 0;
    if ((msg[0] & 0x3F) == NXDN_MSG_TX_REL) {
        call_end();
        return 1;
    }
    call_begin();
    dvf_heard_ids(DVF_NXDN, type == 1, src, dst);
    dv_call_ids(dv_nxdn_flags(type), src, dst, ran < 0 ? 0 : ran, 0);
    return 0;
}

/* a frame of a call, or one that begins it */
static void take(const nxdn_frame_t *f)
{
    uint8_t msg[9];
    int over = 0, code = f->sacch_ok ? f->sacch_sr & 0x3F : -1;

    /* in a call, another RAN is a SACCH damaged past its CRC, unless it is
     * surely one: the RAN shown stays, the voice goes on */
    if (code >= 0 && active && ran >= 0 && code != ran && dv_filter.nxdn_ran <= 0 && !alone(f))
        code = -1;
    if (code >= 0) {
        dvf_heard_code(DVF_NXDN, code);
        if (!dvf_nxdn_ok(&dv_filter, code)) {
            dvf_heard_pass(DVF_NXDN, 0);
            return;                     /* another RAN */
        }
        ran = code;
        nxdn_stats.sacchs++;
        call_begin();                   /* the call begins now, its VCALL or not */
        if (nxdn_sacch_add(&super, f, msg))
            over |= message(msg, 9);
    } else if (!active && dv_filter.nxdn_ran > 0) {
        return;                         /* a RAN set: a call starts on its SACCH */
    }
    for (int h = 0; h < 2; h++)
        if (f->facch_ok & (1u << h)) {
            nxdn_stats.facchs++;
            over |= message(f->facch[h], 10);
        }
    if (f->halves && !over && (active || code >= 0 || f->facch_ok)) {
        call_begin();
        last_voice = now;
        for (int k = 0; k < 4; k++)
            if (f->halves & (1u << (k / 2))) {
                if (dv_voice)
                    dv_voice(1, f->vch[k], 9);
                nxdn_stats.voice++;
            }
    }
}

static void on_frame(void *ctx, const nxdn_frame_t *f)
{
    (void)ctx;
    nxdn_stats.frames++;
    if (!f->lich_ok) {
        nxdn_stats.lich_bad++;
        if (!active || !f->halves)
            return;
    }
    if (!active) {
        uint32_t n = 0;
        int with = have_held && follows(f, &n);

        if (!with && !a_vcall(f) && !(f->sacch_ok && (f->facch_ok || alone(f)))) {
            if (f->sacch_ok) {          /* may be the first of one */
                held = *f;
                have_held = 1;
            }
            return;
        }
        have_held = 0;
        if (with) {
            if (n > NEAR)               /* its voice is too old to play */
                held.halves = 0;
            take(&held);
        }
    }
    take(f);
}

static void rx_start(int is96)
{
    nxdn96 = is96;
    nxdn_rx_init(nxr, on_frame, NULL, is96 != 0);
    call_end();
    now = last_voice = 0;
}

static void nxdn48_rx_start(void)
{
    rx_start(0);
}

static void nxdn96_rx_start(void)
{
    rx_start(1);
}

static void nxdn_rx_samples_(const int16_t *x, int n)
{
    nxdn_rx_samples(nxr, x, n);
    now += (uint32_t)n;
    nxdn_stats.lost = nxr->lost_sync;
    nxdn_stats.hunts = nxr->hunts;
    if (active && now - last_voice >= CALL_TIMEOUT)
        call_end();
    dv_call_tick(now / (RATE / 1000));
}

/* ---- transmitting ---- */

/* the RAN and the group called, at each start: SET > DV Modes' TX
   settings once NXDN's bench lock is off, else 1 and 1, as always (dv_tx.h) */
static uint8_t tx_ran;
static uint16_t tx_dst;
#define TX_RAN  tx_ran
static uint16_t tx_src;          /* our ID (SET > My Station), at each start */
#define TX_SRC  tx_src
#define TX_DST  tx_dst
#define TX_LEAD 144             /* symbols of +3 -3 before the preamble (nxdn_radio.c's) */
#define QN 12                   /* AMBE frames queued at most */
/* the frames' symbols: the FSW (10), LICH (8) and SACCH (30), then the 4
 * VCHs of 36 */
#define VCH_AT(k) (48 + 36 * (k))

static struct txmod mod;
static ambe_encoder *const enc = &dv_area.nxdn.enc;
static nxdn_tx tx;
static uint8_t syms[TX_LEAD + NXDN_PREAMBLE_SYMS + NXDN_FRAME_SYMS];   /* being sent */
static int sym_n, sym_i;        /* how many, the next */
static int voice_frame;         /* the frame in syms carries voice (built as it comes) */
static uint32_t voice_frames;   /* voice frames begun (the SACCH part) */
static int frames;              /* frames begun after the first */
static int ending, done;        /* tx_stop() asked; the TX_REL sent */
static int rel;                 /* syms is the TX_REL's frame */
static uint8_t vch[4][9];       /* the voice frame's */
static int have;                /* AMBE frames of it in vch */
static uint8_t silence[9];      /* our encoder's silent frame */
static int16_t pcm[AMBE_N];
static int nin;
static uint8_t queue[QN][9];
static int q_rd, q_n;

static void voice_make(void)
{
    tx.frames = voice_frames - 1;       /* its SACCH part: the frame's number */
    nxdn_tx_voice(&tx, (const uint8_t(*)[9])vch, syms);
}

/* a frame of the VCALL in both FACCH1s and the single SACCH (NXDN96,
 * between the voice frames): as nxdn_tx_begin()'s first frame */
static void vcall_make(void)
{
    uint8_t mid[144];
    uint32_t part = 0;

    nxdn_tx_facch1(tx.vcall, mid);
    memcpy(&mid[72], mid, 72);
    for (int i = 0; i < 18; i++)        /* the VCALL's first 18 bits */
        part = part << 1 | ((tx.vcall[i >> 3] >> (7 - (i & 7))) & 1u);
    nxdn_tx_frame(NXDN_LICH_FIRST, tx.ran, part, mid, syms);
}

/* the next symbol (dibit) to send; -1 nothing more (the TX_REL sent) */
static int next_dibit(void)
{
    if (done)
        return -1;
    if (sym_i == sym_n && rel) {        /* the TX_REL was the last */
        done = 1;
        return -1;
    }
    if (sym_i == sym_n && ending && !q_n) {     /* nothing queued: the end */
        sym_n = nxdn_tx_end(&tx, syms);
        sym_i = 0;
        voice_frame = 0;
        rel = 1;
        nxdn_stats.tx_frames++;
    } else if (sym_i == sym_n) {        /* the next frame */
        sym_i = 0;
        sym_n = NXDN_FRAME_SYMS;
        voice_frame = !nxdn96 || (frames & 1);
        frames++;
        nxdn_stats.tx_frames++;
        if (voice_frame) {
            have = 0;
            voice_frames++;
        } else {
            vcall_make();
        }
    }
    if (voice_frame) {
        int changed = 0;

        /* its voice as it is encoded, in order; a frame still missing
         * when its symbols are due: silence in its place */
        while (have < 4 && q_n) {
            memcpy(vch[have++], queue[q_rd], 9);
            q_rd = (q_rd + 1) % QN;
            q_n--;
            changed = 1;
        }
        while (have < 4 && sym_i >= VCH_AT(have)) {
            memcpy(vch[have++], silence, 9);
            if (!ending)                /* the end's silence is no underrun */
                nxdn_stats.underruns++;
            changed = 1;
        }
        if (changed || sym_i == 0) {
            for (int j = have; j < 4; j++)      /* not in yet: built again later */
                memcpy(vch[j], silence, 9);
            voice_make();
        }
    }
    return syms[sym_i++] & 3;
}

static float next_symbol(void)
{
    static const float level[4] = { 1.0f, 3.0f, -1.0f, -3.0f };   /* 00 +1, 01 +3, 10 -1, 11 -3 */
    int d = next_dibit();

    return d < 0 ? 0.0f : level[d];
}

static void tx_start(void)
{
    struct settings s;

    struct dv_tx_cfg t;

    settings_get(&s);
    tx_src = s.nxdn_id;
    dv_tx_effective(DVTX_NXDN, &s, &t);
    tx_ran = t.nxdn_ran;
    tx_dst = t.nxdn_grp;
    int16_t zero[AMBE_N];

    if (nxdn96)
        txmod_rrc_held(&mod, RATE, 4800, 0.2f, 800.0f);
    else
        txmod_rrc_held(&mod, RATE, 2400, 0.2f, 350.0f);
    ambe_enc_init(enc);
    memset(zero, 0, sizeof zero);
    for (int i = 0; i <= AMBE_ENC_DELAY; i++)   /* a silent frame, for underruns */
        ambe_enc_frame(enc, zero, silence);
    ambe_enc_init(enc);
    nin = 0;
    q_rd = q_n = 0;
    for (int i = 0; i < TX_LEAD; i++)
        syms[i] = (i & 1) ? 3 : 1;      /* +3, -3 */
    sym_n = TX_LEAD + nxdn_tx_begin(&tx, TX_SRC, TX_DST, TX_RAN, NXDN_CALL_GROUP, &syms[TX_LEAD]);
    sym_i = 0;
    voice_frame = 0;
    voice_frames = 0;
    frames = 0;
    ending = done = rel = 0;
    nxdn_stats.tx_starts++;
}

static void tx_stop(void)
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

static int tx_sample(int16_t mic, int16_t out[LINK_TX_PER])
{
    int a = mic < 0 ? -mic : mic;

    if (a > nxdn_stats.tx_peak)
        nxdn_stats.tx_peak = a;
    if (!ending)                        /* the audio after the end: not sent */
        encode(mic);
    for (int i = 0; i < LINK_TX_PER; i++) {
        float hz = txmod_sample(&mod, next_symbol);
        int d = (int)(hz * (32767.0f / LINK_DEV_FULL));

        out[i] = (int16_t)(d > 32767 ? 32767 : d < -32767 ? -32767 : d);
    }
    return !done;
}

const struct dv_mode dv_nxdn48 = {
    "NXDN48", nxdn48_rx_start, nxdn_rx_samples_, tx_start, tx_sample, tx_stop, 0, 0
};

const struct dv_mode dv_nxdn96 = {
    "NXDN96", nxdn96_rx_start, nxdn_rx_samples_, tx_start, tx_sample, tx_stop, 0, 0
};
