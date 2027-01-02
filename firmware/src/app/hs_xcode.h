/* The hotspot's transcoder (hs_xcode.c): a call's voice frames from one
 * codec to another through 8 kHz audio, with the vocoders already in the
 * firmware (src/vocoder, modes/c2enc.c). For the pairs the reframing of
 * hs_core.h cannot cross (HSR_TRANSCODE): D-STAR's AMBE, P25's IMBE and
 * M17's Codec 2 to and from each other and AMBE+2 (DMR, YSF V/D, NXDN).
 * Same-codec pairs never come here: they are reframed, untouched.
 * docs/HOTSPOT.md "Transcoding".
 *
 * Per 20 ms frame: codec A's frame decoded to 160 samples (A's own
 * decoder), the samples into codec B's encoder. Every codec here has a
 * 20 ms frame, so the frame count holds; the framing around the frames
 * (D-STAR's slow data, DMR's 3-frame bursts, YSF's 5-frame V/D frames,
 * P25's 9-frame LDUs, M17's 2-frame packets) is the network framer's
 * (nt_tx.h) or the mode transmitter's (dv_feed.h), as for any frame.
 * The AMBE and IMBE encoders lag one frame (their look-ahead): a call's
 * first frame gives nothing, and its end flushes the last (hs_xc_flush).
 *
 * FLOATING POINT: the AMBE vocoder and the Codec 2 encoder use the VFP.
 * Everything in hs_xcode.c runs in the voc task only (it has
 * portTASK_USES_FLOATING_POINT and the encoder's stack); the hotspot task
 * calls nothing of it (hs_xc_size below is an inline, sizes only). By
 * design and review: tools/test_task_fp.py checks only the Rust library's
 * sbx_* calls, not these vocoders. Pure:
 * no OS; the memory and the clock come from the caller (struct hs_xc_env),
 * so the host tests run it all (tests/test_hs_xcode.c).
 *
 * Memory: a transcoder's state (one decoder, one encoder: up to ~23 KB
 * for D-STAR -> AMBE+2) is lent from the heap only while a transcoded call
 * runs, with heap_room() on the radio so the 32 KB floor (HEAP_MARGIN)
 * holds; refused without the room. RF -> network: taken by the voc task
 * at the call's start (hs_xslot). Network -> RF: taken by the hotspot task
 * in hs_air_begin BEFORE it asks to key (integer code: pvPortMalloc),
 * set up here by the voc task (hs_xc_air), given back by the hotspot task
 * after the call (hs_air.h), so no transcoded call keys without it.
 *
 * CPU guard: each frame's time (decode + encode) is measured; a frame
 * longer than HS_XC_HARD_US, or HS_XC_AVG_N frames averaging over
 * HS_XC_AVG_US, ends the transcoding of that call (HSX_SLOW), so a slow
 * transcode never stalls the voc task's other work frame after frame. */
#ifndef HS_XCODE_H
#define HS_XCODE_H

#include <stddef.h>
#include <stdint.h>
#include "ambe.h"
#include "imbe.h"
#include "c2dec.h"
#include "c2enc.h"
#include "hs_core.h"

#define HS_XC_N       160               /* samples a frame, 20 ms at 8 kHz, every codec */
#define HS_XC_MAX     18                /* bytes of the longest frame (IMBE's) */
#define HS_XC_HARD_US 40000             /* one frame longer (two frames' time): stop */
#define HS_XC_AVG_US  14000             /* the average of the last HS_XC_AVG_N above it: stop */
#define HS_XC_AVG_N   8
#define HS_XC_LOST_FADE 2               /* lost frames played again (each at half the level) before silence */

enum hs_xc_err { HSX_OK, HSX_PAIR, HSX_MEM, HSX_SLOW, HSX_ERR_N };
const char *hs_xc_err_text(int e);

/* a codec's frame, bytes: AMBE+2 and D-STAR 9, IMBE 18, Codec 2 8, sound (hs_fm.h) 320; 0 none */
static inline int hs_xc_bytes(int codec)
{
    return codec == HSC_AMBE2 || codec == HSC_DSTAR ? 9 : codec == HSC_IMBE ? 18 : codec == HSC_C2 ? 8 :
           codec == HSC_PCM ? 2 * HS_XC_N : 0;
}

/* a pair this transcoder does: two known codecs, not the same; sound in
 * (hs_fm.h) or out (hs_fm_out.h, 320 bytes: never the tap's, whose network
 * is never sound) */
static inline int hs_xc_pair_ok(int from, int to)
{
    return hs_xc_bytes(from) && hs_xc_bytes(to) && from != to;
}

/* the state's parts, each 8-aligned */
#define HS_XC_AL(n) (((n) + 7u) & ~(size_t)7u)
static inline size_t hs_xc_dec_size(int codec)
{
    return codec == HSC_PCM ? 0 : codec == HSC_IMBE ? HS_XC_AL(sizeof(imbe_decoder)) :
           codec == HSC_C2 ? HS_XC_AL(sizeof(c2dec_t)) : HS_XC_AL(sizeof(ambe_decoder));
}
static inline size_t hs_xc_enc_size(int codec)
{
    return codec == HSC_PCM ? 0 : codec == HSC_IMBE ? HS_XC_AL(sizeof(imbe_encoder)) :
           codec == HSC_C2 ? HS_XC_AL(sizeof(struct c2enc)) : HS_XC_AL(sizeof(ambe_encoder));
}

/* ------------------------------------------------------------ one transcoder */
struct hs_xc {
    uint8_t from, to;                   /* HSC_* */
    uint8_t flushed;                    /* look-ahead frames pushed at the end */
    uint8_t lost_run;                   /* frames lost in a row */
    void *dec, *enc;                    /* into the memory after this struct */
    int16_t last[HS_XC_N];              /* the last frame's sound (a lost frame plays it again, fading) */
    uint32_t in, out, lost;             /* frames: in, out, lost (in) */
    /* the CPU guard (hs_xc_time) */
    uint32_t us_win[HS_XC_AVG_N];
    uint32_t us_n, us_max, us_total;
};

/* bytes for a transcoder @from -> @to (struct and both states); 0 not a pair */
static inline size_t hs_xc_size(int from, int to)
{
    if (!hs_xc_pair_ok(from, to))
        return 0;
    return HS_XC_AL(sizeof(struct hs_xc)) + hs_xc_dec_size(from) + hs_xc_enc_size(to);
}

/* @x has hs_xc_size(from, to) bytes, 8-aligned: HSX_OK, or HSX_PAIR */
int hs_xc_init(struct hs_xc *x, int from, int to);
/* a frame of @from (@n bytes; @in 0 or @n too short: a lost frame) -> a
 * frame of @to in @out (HS_XC_MAX bytes): its length, or 0 (the encoder's
 * look-ahead: nothing yet) */
int hs_xc_frame(struct hs_xc *x, const uint8_t *in, int n, uint8_t *out);
/* the call's end: the encoder's look-ahead, a frame a call: its length, 0
 * when all are out */
int hs_xc_flush(struct hs_xc *x, uint8_t *out);
/* a frame's time, us, into the guard: HSX_OK or HSX_SLOW */
int hs_xc_time(struct hs_xc *x, uint32_t us);

/* ------------------------------------------------------------ the memory and the clock */
struct hs_xc_env {
    void *(*alloc)(size_t n);           /* heap_room + pvPortMalloc on the radio; 0: no room */
    void (*release)(void *p);
    uint32_t (*us)(void);               /* a free-running counter wrapping at 2^32; 0: no guard */
    uint32_t per_us;                    /* its counts a microsecond (the radio's ticks: 6); 0 or 1: microseconds */
};
/* microseconds since @t0 (a count of env->us): the difference first, so a
 * counter that wraps between the two reads gives the right time */
static inline uint32_t hs_xc_us_since(const struct hs_xc_env *env, uint32_t t0)
{
    return (env->us() - t0) / (env->per_us > 1 ? env->per_us : 1);
}

/* A transcoder lent for one call: hs_xslot_start takes the memory (and
 * gives back any it had), _stop gives it back. */
struct hs_xslot {
    struct hs_xc *x;                    /* 0: none lent */
    uint32_t id;                        /* the call it is for (the caller's number) */
    uint8_t why;                        /* HSX_* the last start or frame stopped on */
    uint8_t ended;                      /* flushed to the end */
    uint32_t last_ms;                   /* the caller's clock at its last frame */
    size_t lent;                        /* bytes lent now */
    uint32_t calls, refused, slow;
};

void hs_xslot_init(struct hs_xslot *s);
/* lend a transcoder @from -> @to for call @id: HSX_OK, HSX_PAIR or HSX_MEM */
int hs_xslot_start(struct hs_xslot *s, const struct hs_xc_env *env, int from, int to, uint32_t id);
/* a frame through it, timed: its length, 0 none yet, -1 stopped (s->why;
 * the memory given back) */
int hs_xslot_frame(struct hs_xslot *s, const struct hs_xc_env *env, const uint8_t *in, int n, uint8_t *out);
/* the end: a look-ahead frame (its length), 0 none left */
int hs_xslot_flush(struct hs_xslot *s, const struct hs_xc_env *env, uint8_t *out);
void hs_xslot_stop(struct hs_xslot *s, const struct hs_xc_env *env);

/* ------------------------------------------------------------ RF -> network: the tap
 * The voc task's copy of an RF call (dv_call.h DV_TAP_*, hs_relay.h
 * HSE_*), its frames transcoded on the way into the relay's ring when the
 * hotspot asks for it (@want: hs_xtap_want()). A call whose codec is the
 * network's goes through untouched. The transcoder is lent with the call's
 * first frame, not its begin. When the transcoder can not be lent,
 * or is too slow, or the call turns out encrypted (HSE_IDS with
 * CALL_CRYPT), an HSE_XFAIL event (a: hs_core.h HSW_XC_MEM, HSW_XC_SLOW or
 * HSW_CRYPT) tells the relay, which refuses or ends the call. A call the
 * relay refused for its own reasons stops through stop_id. The tap numbers
 * each call: its HSE_BEGIN's src (hs_relay.h tap_id). */
typedef int (*hs_xtap_put_fn)(void *arg, int type, int a, uint32_t src, uint32_t dst, const uint8_t *d, int n);

struct hs_xtap {
    struct hs_xslot slot;
    int8_t mode;                        /* HSM_* of the call now; -1 none */
    uint8_t to;                         /* HSC_* it is transcoded to; 0 not */
    uint8_t failed;                     /* HSE_XFAIL sent: the rest of the call dropped */
    uint32_t ids;                       /* calls seen (the slot's id; HSE_BEGIN's src to the relay) */
    /* the hotspot task's word: the call the relay refused (hs_relay_tap_stop);
       a call of that number being transcoded stops at its next frame */
    volatile uint32_t stop_id;
};

/* what the hotspot task publishes for the tap: the network's codec when RF
 * calls may be transcoded (hotspot on, RELAY on, XCODE on, linked), and the
 * RF modes it answers; 0: none. HS_XTAP_ON: hotspot, RELAY and XCODE on,
 * whatever the link: without it a call being transcoded stops at its next
 * frame (XCODE turned off during it); a codec of 0 alone (the link or the
 * network busy for a moment, or the radio off SETUP's FREQ: the relay then
 * stops the call itself) only keeps a NEW call from being transcoded. */
#define HS_XTAP_ON (1u << 16)
static inline uint32_t hs_xtap_want(const struct hs_cfg *c, int linked)
{
    int net = hs_net_voice(c->net, HS_TO_NET);

    if (!c->on || c->relay != 1 || c->xcode != 1)
        return 0;
    if (!linked || net < 0 || c->off_freq)
        return HS_XTAP_ON;
    return HS_XTAP_ON | (uint32_t)hs_codec_of(net) | (uint32_t)c->rf_modes << 8;
}

void hs_xtap_init(struct hs_xtap *t);
/* an event of the tap, at @now_ms, with @want (hs_xtap_want): what goes on
 * to the ring through @put */
void hs_xtap_event(struct hs_xtap *t, const struct hs_xc_env *env, uint32_t want, uint32_t now_ms, int type, int a,
                   uint32_t src, uint32_t dst, const uint8_t *d, int n, hs_xtap_put_fn put, void *arg);
/* every few ms (the voc task): a call with no frame for HS_FLOOR_LOST_MS
 * gives its transcoder back; its next frame, if one comes, gets another */
void hs_xtap_tick(struct hs_xtap *t, const struct hs_xc_env *env, uint32_t now_ms);

/* ------------------------------------------------------------ network -> RF (hs_air.h)
 * The voc task's side of a transcoded network call: hs_air_begin (the
 * hotspot task) took the memory (a->xc_mem, hs_xc_size(net codec, radio
 * codec) bytes) before asking to key, and gives it back after the call;
 * here it is set up at the call's first frame (a new a->calls) and used.
 * hotspot.c's hs_air hook is this call with its clock. */
struct hs_air;
struct hs_xair {
    struct hs_xc *x;                    /* the memory it set up last (a->xc_mem) */
    uint32_t id;                        /* for call a->calls */
    uint8_t ended;                      /* flushed to the end */
    uint32_t calls, slow;
};
void hs_xair_init(struct hs_xair *l);
/* a frame of the network's codec @in (@n bytes; shorter than the codec's
 * frame: lost, never read past @n; @in 0: the end, flush) -> one of the
 * radio's codec in @out: its length, 0 none yet, -HSA_XC_MEM (no memory)
 * or -HSA_XC_SLOW (the CPU guard) */
int hs_xc_air(struct hs_xair *l, const struct hs_xc_env *env, struct hs_air *a, const uint8_t *in, int n,
              uint8_t *out);

/* ------------------------------------------------------------ the bench ("voc xbench")
 * Built only in bench builds (make XBENCH=1: HS_XC_BENCH; the PC test
 * always), to keep its code out of the radio's RAM otherwise. */
#if HS_XC_BENCH
struct hs_xc_bench {
    int frames;                         /* frames timed */
    int out;                            /* frames out */
    uint32_t total_us, max_us;          /* decode + encode */
    uint8_t why;                        /* HSX_*: HSX_MEM without the room */
};
/* @frames frames of a made-up voice encoded in @from (not timed), then
 * through a transcoder @from -> @to, each frame timed with env->us */
void hs_xc_bench_pair(const struct hs_xc_env *env, int from, int to, int frames, struct hs_xc_bench *r);
/* frame @k of the bench's made-up voice (8 kHz) */
void hs_xc_voice(long k, int16_t pcm[HS_XC_N]);
#endif

#endif
