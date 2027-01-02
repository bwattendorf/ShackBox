/* M17 on the ARM: the receiver and the transmitter that were the SHARC's
 * (dsp/dv/rx_m17.c, tx_m17.c, as OpenDMR's m17_radio.c), now here; the
 * SHARC only filters and demodulates FM, and modulates it
 * (src/dsp/armlink.c). See m17.h.
 *
 * Receiving: the discriminator at 24 kHz into m17_demod.c (soft symbols,
 * 4FSK, 4800 symbols/s), m17_core.c the frames (LSF, LICH, stream frames,
 * their Viterbi); each stream frame's two Codec 2 frames to the vocoder.
 * The calls, as m17_radio.c follows them, without packets (SMS), through
 * SET > DV Modes' CAN (dv_filter.h; any by default):
 *   - a transmission whose LSF has another CAN is held back to its end
 *     (EOS, EoT, or CALL_TIMEOUT without a stream frame); with a CAN set,
 *     a late entry waits for the LSF from the LICH;
 *   - a call starts with an LSF, or late, with a stream frame that looks
 *     right (at most VOICE_METRIC coded bits wrong);
 *   - its voice is played, a frame with more bits wrong as silence, and
 *     nothing of a stream that is not voice (its LSF's TYPE);
 *   - it is over with the last stream frame (EOS), the end of
 *     transmission marker, or no stream frame for CALL_TIMEOUT.
 * The call goes to drivers/call_rx.c as the DSP's callinfo messages did.
 *
 * Transmitting: the transmit audio at 8 kHz (the SHARC's low pass and
 * decimation, Codec 2's rate) through c2enc.c a 10 ms subframe at a time, the frames
 * through a small queue to the stream frames; the preamble (40 ms of
 * +3 -3), the LSF, then a stream frame (two Codec 2 frames, 40 ms) after
 * another; txmod.c's 4FSK, RRC 0.5, +-2400 Hz, at 24 kHz (5 samples a
 * symbol); 3 samples of it for each of the audio, on the SHARC's clock. The queue starts with
 * two silent frames (40 ms): the first stream frame is made as the LSF
 * starts, when the second frame of audio is only just in.
 *
 * The end (tx_stop(), as m17_radio.c): the audio no longer encoded, the
 * frames queued sent, the last stream frame with its end bit (the frame
 * number's top bit) the one that empties the queue, then the EoT frame. */
#include <string.h>
#include "m17.h"
#include "m17_core.h"
#include "m17_demod.h"
#include "c2enc.h"
#include "txmod.h"
#include "call_rx.h"
#include "dv_filter.h"
#include "settings.h"
#include "dv_area.h"
#include "dv_tx.h"
#include "dv_feed.h"
#include "dv_call.h"

void (*dv_voice)(int codec, const uint8_t *b, int n);

#define MODE_M17 0x24           /* dsp/rx.h RX_M17: the call's mode */
#define CI_ALIVE 1              /* call_rx.c's message types */
#define CI_END   2
#define CI_TEXT  4
#define CI_T_SRC 1
#define CI_T_DST 2
#define RATE M17_RATE
#if M17_RATE != M17_DEMOD_RATE
#error the link's rate is the demodulator's
#endif
#define CALL_TIMEOUT (400 * RATE / 1000)       /* 10 frames without a stream frame */
#define ALIVE_EVERY (500 * RATE / 1000)        /* CI_ALIVE again (call_rx.c ends a call after 1.5 s) */
#define VOICE_METRIC 64         /* a stream frame with more coded bits wrong: silence (m17_radio.c:
                                   noise has some 130, a frame has no CRC) */
/* the transmit audio (about +-1 at full FM deviation, int16 Q15 here) to
 * the encoder's int16 scale: as the SHARC's tx_m17.c */
#define PCM_SCALE (8000.0f / 32768.0f)
#define QN 8                    /* the encoder's queue, frames */

struct m17_stats m17_stats;

/* ---- receiving ---- */

static m17_demod *const demod = &dv_area.m17.demod;  /* dv_area.h */
static m17_rx mrx;
static int active;              /* a call is played */
static int muted;               /* ... but its stream is not voice */
static int held;                /* the transmission heard is of another CAN */
static uint32_t held_at;        /* now at its last stream frame */
static uint32_t now;            /* M17_RATE samples */
static uint32_t last_frame, last_alive;
static char sent_src[10], sent_dst[10];

static void post_mode(int type)
{
    uint8_t m = MODE_M17;

    call_rx_post(type, &m, 1);
}

static void post_text(int field, const char *s)
{
    uint8_t p[2 + 9];
    int n = (int)strlen(s);

    if (n > 9)
        n = 9;
    p[0] = MODE_M17;
    p[1] = (uint8_t)field;
    memcpy(p + 2, s, (size_t)n);
    call_rx_post(CI_TEXT, p, n + 2);
    if (dv_call_tap)                    /* the hotspot's relay (dv_call.h) */
        dv_call_tap(DV_TAP_TEXT, field, 0, 0, (const uint8_t *)s, n);
}

static void call_begin(void)
{
    if (!active) {
        active = 1;
        muted = 0;
        m17_stats.calls++;
        dvf_heard_pass(DVF_M17, 1);
        sent_src[0] = sent_dst[0] = 0;
        if (dv_call_tap)
            dv_call_tap(DV_TAP_BEGIN, MODE_M17, 0, 0, 0, 0);
        post_mode(CI_ALIVE);
        last_alive = now;
    }
    last_frame = now;
}

static void call_end(void)
{
    if (active) {
        active = 0;
        post_mode(CI_END);
        if (dv_call_tap)
            dv_call_tap(DV_TAP_END, 0, 0, 0, 0, 0);
    }
}

/* the LSF's callsigns, when they change */
static void call_lsf(void)
{
    char src[10], dst[10];

    if (!active)
        return;
    m17_address(mrx.lsf + 6, src);
    m17_address(mrx.lsf, dst);
    if (strcmp(src, sent_src)) {
        strcpy(sent_src, src);
        post_text(CI_T_SRC, src);
        dvf_heard_call(DVF_M17, 0, src);
    }
    if (strcmp(dst, sent_dst)) {
        strcpy(sent_dst, dst);
        post_text(CI_T_DST, dst);
        dvf_heard_call(DVF_M17, 1, dst);
    }
}

/* a stream frame's two Codec 2 frames: 8 bytes, then 1 to play it */
static void voice(int good)
{
    uint8_t q[9];

    for (int h = 0; h < 2; h++) {
        memcpy(q, mrx.stream + 8 * h, 8);
        q[8] = (uint8_t)(good && !muted);
        if (dv_voice)
            dv_voice(4, q, 9);
    }
}

/* the LSF's CAN heard; 1 when it is the one listened to, else the
 * transmission held back */
static int can_ok(void)
{
    int can = dvf_m17_can(mrx.lsf);

    dvf_heard_code(DVF_M17, can);
    if (dvf_m17_ok(&dv_filter, can)) {
        held = 0;
        return 1;
    }
    if (!held)
        dvf_heard_pass(DVF_M17, 0);
    held = 1;
    held_at = now;
    return 0;
}

static void on_symbol(void *ctx, int z)
{
    int e;

    (void)ctx;
    if (z == M17_DEMOD_LOST) {
        m17_rx_reset(&mrx);
        return;
    }
    e = m17_rx_symbol(&mrx, (int8_t)z);
    switch (e) {
    case M17_RX_LSF:
        m17_stats.lsfs++;
        if (mrx.packet_mode) {          /* a packet follows: no call */
            mrx.lsf_valid = 0;
            break;
        }
        if (!can_ok()) {
            mrx.lsf_valid = 0;
            break;
        }
        call_begin();
        muted = !m17_lsf_voice(mrx.lsf);
        call_lsf();
        mrx.lsf_valid = 0;
        break;
    case M17_RX_STREAM:
        m17_stats.streams++;
        if (mrx.metric > VOICE_METRIC) {
            m17_stats.stream_bad++;
            if (!active)
                break;                  /* noise taken for a frame */
        }
        if (mrx.lsf_valid && !can_ok())
            mrx.lsf_valid = 0;
        if (held || (!active && dv_filter.m17_can >= 0 && !mrx.lsf_valid)) {
            held_at = now;
            if (mrx.eos)
                held = 0;
            break;                      /* another CAN's, or its CAN not known yet */
        }
        call_begin();
        m17_stats.voice++;
        if (mrx.lsf_valid) {            /* the LSF from the LICH, late entry */
            muted = !m17_lsf_voice(mrx.lsf);
            call_lsf();
            mrx.lsf_valid = 0;
        }
        voice(mrx.metric <= VOICE_METRIC);
        if (mrx.eos)
            call_end();
        break;
    case M17_RX_EOT:
        held = 0;
        call_end();
        break;
    default:
        break;
    }
}

static void m17_rx_start(void)
{
    m17_demod_init(demod, on_symbol, NULL);
    m17_rx_init(&mrx);
    active = muted = held = 0;
    now = last_frame = last_alive = held_at = 0;
}

static void m17_rx_samples(const int16_t *x, int n)
{
    m17_demod_samples(demod, x, n);
    now += (uint32_t)n;
    m17_stats.rx_samples += (uint32_t)n;
    m17_stats.syncs = demod->syncs;
    if (active && now - last_frame >= CALL_TIMEOUT)
        call_end();
    if (held && now - held_at >= CALL_TIMEOUT)
        held = 0;
    if (active && now - last_alive >= ALIVE_EVERY) {
        post_mode(CI_ALIVE);
        last_alive = now;
    }
}

/* ---- transmitting ---- */

static struct txmod mod;
static uint8_t lsf[M17_LSF_BYTES];
static uint8_t cur[M17_FRAME_DIBITS], nxt[M17_FRAME_DIBITS];
static int pos;                 /* the next dibit of cur */
static int kind;                /* what nxt is: 0 preamble, 1 LSF, 2 stream, 3 the
                                   last stream frame, 4 the EoT; 5 nothing more */
static int ending, done;        /* tx_stop() asked; the EoT sent */
static uint16_t fn;             /* the next stream frame's number */
static float pcm[C2ENC_N];      /* the subframe being filled */
static int nin, half, frame_due;
static struct c2enc *const enc = &dv_area.m17.enc;
static uint8_t queue[QN][8];
static int q_rd, q_n;

static void queue_next(uint8_t *out)
{
    if (!q_n) {
        c2enc_silence(out);
        if (!ending)                    /* the end's silence is no underrun */
            m17_stats.underruns++;
        return;
    }
    memcpy(out, queue[q_rd], 8);
    q_rd = (q_rd + 1) % QN;
    q_n--;
}

static void queue_put(const uint8_t *f)
{
    if (q_n == QN)
        return;                         /* never: the rates are one */
    memcpy(queue[(q_rd + q_n) % QN], f, 8);
    q_n++;
}

static void make_next(void)
{
    uint8_t data[M17_STREAM_BYTES];

    if (kind == 0) {
        m17_tx_lsf(lsf, nxt);
        kind = 1;
    } else if (kind == 3) {
        m17_tx_eot(nxt);
        kind = 4;
    } else if (kind == 4) {
        kind = 5;
    } else {
        int last = ending && q_n <= 2;  /* this frame empties the queue */

        queue_next(data);
        queue_next(data + 8);
        m17_tx_stream(lsf, fn, last, data, nxt);
        fn = (uint16_t)((fn + 1) & 0x7FFF);
        kind = last ? 3 : 2;
        m17_stats.tx_frames++;
    }
}

/* the next symbol for txmod: dibit 0 +1, 1 +3, 2 -1, 3 -3 */
static float next_symbol(void)
{
    static const float level[4] = { 1.0f, 3.0f, -1.0f, -3.0f };

    if (done)
        return 0.0f;
    if (pos == M17_FRAME_DIBITS) {
        if (kind == 5) {                /* the EoT was cur: all sent */
            done = 1;
            return 0.0f;
        }
        memcpy(cur, nxt, sizeof cur);
        pos = 0;
        make_next();
    }
    return level[cur[pos++] & 3];
}

static void m17_tx_start(void)
{
    txmod_rrc(&mod, M17_RATE, 4800, 0.5f, 800.0f);
    {
        struct settings s;              /* who we are: SET > My Station */
        struct dv_tx_cfg t;             /* to whom, the CAN: SET > DV Modes once M17's
                                           bench lock is off, else ALL and 0, as always */

        settings_get(&s);
        dv_tx_effective(DVTX_M17, &s, &t);
        if (dv_feed)                    /* the hotspot (dv_feed.h): the network's caller, to its destination */
            m17_lsf_make(lsf, dv_feed->dst[0] ? dv_feed->dst : 0, dv_feed->my[0] ? dv_feed->my : s.my_call,
                         t.m17_can);
        else
            m17_lsf_make(lsf, t.m17_dst[0] ? t.m17_dst : 0, s.my_call, t.m17_can);
    }
    m17_tx_preamble(cur);
    pos = 0;
    kind = 0;
    fn = 0;
    ending = done = 0;
    nin = half = frame_due = 0;
    c2enc_init(enc);
    q_rd = q_n = 0;
    c2enc_silence(queue[0]);            /* 40 ms of slack */
    queue_put(queue[0]);
    queue_put(queue[0]);
    make_next();                        /* the LSF */
    m17_stats.tx_starts++;
}

static void m17_tx_stop(void)
{
    ending = 1;
}

/* a sample of the audio into the encoder; its frames into the queue */
static void encode(int16_t mic)
{
    if (dv_feed) {                      /* the hotspot's frames, not the encoder's (dv_feed.h) */
        uint8_t f[9];

        if (dv_feed_step(&nin, 4, f))
            queue_put(f);
        return;
    }
    if (frame_due) {                    /* the bits, a sample after the analysis */
        uint8_t f[8];

        frame_due = 0;
        c2enc_frame(enc, f);
        queue_put(f);
    }
    pcm[nin++] = (float)mic * PCM_SCALE;
    if (nin == C2ENC_N) {
        nin = 0;
        c2enc_sub(enc, pcm, half);
        if (half)
            frame_due = 1;
        half ^= 1;
    }
}

static int m17_tx_sample(int16_t mic, int16_t out[LINK_TX_PER])
{
    int a = mic < 0 ? -mic : mic;

    if (a > m17_stats.tx_peak)
        m17_stats.tx_peak = a;
    if (!ending)                        /* the audio after the end: not sent */
        encode(mic);
    for (int i = 0; i < LINK_TX_PER; i++) {
        float hz = txmod_sample(&mod, next_symbol);
        int d = (int)(hz * (32767.0f / LINK_DEV_FULL));

        out[i] = (int16_t)(d > 32767 ? 32767 : d < -32767 ? -32767 : d);
    }
    return !done;
}

const struct dv_mode dv_m17 = {
    "M17", m17_rx_start, m17_rx_samples, m17_tx_start, m17_tx_sample, m17_tx_stop, 0, 0     /* tx_per, tx_step: LINK_TX_PER, LINK_STEP */
};
