/* The hotspot's transcoder: see hs_xcode.h. The voc task only (VFP). */
#include "lib.h"
#include "call_rx.h"
#include "vmath.h"
#include "hs_core.h"
#include "hs_relay.h"
#include "hs_air.h"
#include "hs_xcode.h"

const char *hs_xc_err_text(int e)
{
    static const char *const t[HSX_ERR_N] = {
        [HSX_OK] = "", [HSX_PAIR] = "not a transcoded pair", [HSX_MEM] = "no memory for the transcoder",
        [HSX_SLOW] = "transcoding too slow",
    };

    return e >= 0 && e < HSX_ERR_N ? t[e] : "?";
}

/* ------------------------------------------------------------ one codec's encoder and decoder */

static void enc_init(int codec, void *e)
{
    if (codec == HSC_PCM)
        return;                         /* sound as it is */
    if (codec == HSC_C2)
        c2enc_init(e);
    else if (codec == HSC_IMBE)
        imbe_enc_init(e);
    else if (codec == HSC_DSTAR)
        ambe_enc_init_dstar(e);
    else
        ambe_enc_init(e);
}

/* 160 samples in; a frame's length out, or 0 (the look-ahead) */
static int enc_run(int codec, void *e, const int16_t pcm[HS_XC_N], uint8_t *out)
{
    if (codec == HSC_PCM) {
        memcpy(out, pcm, HS_XC_N * sizeof *pcm);
        return (int)(HS_XC_N * sizeof *pcm);
    }
    if (codec == HSC_C2) {
        float x[C2ENC_N];

        for (int h = 0; h < 2; h++) {
            for (int i = 0; i < C2ENC_N; i++)
                x[i] = (float)pcm[h * C2ENC_N + i];
            c2enc_sub(e, x, h);
        }
        c2enc_frame(e, out);
        return 8;
    }
    if (codec == HSC_IMBE)
        return imbe_enc_frame18(e, pcm, out) ? 18 : 0;
    return ambe_enc_frame(e, pcm, out) ? 9 : 0;
}

static int enc_delay(int codec)
{
    return codec == HSC_C2 || codec == HSC_PCM ? 0 : codec == HSC_IMBE ? IMBE_ENC_DELAY : AMBE_ENC_DELAY;
}

static void dec_init(int codec, void *d)
{
    if (codec == HSC_PCM)
        return;                         /* sound as it is */
    if (codec == HSC_C2)
        c2dec_init(d);
    else if (codec == HSC_IMBE)
        imbe_dec_init(d);
    else
        ambe_dec_init(d);
}

static void dec_run(int codec, void *d, const uint8_t *in, int16_t pcm[HS_XC_N])
{
    if (codec == HSC_PCM)
        memcpy(pcm, in, HS_XC_N * sizeof *pcm);
    else if (codec == HSC_C2)
        c2dec_decode(d, in, pcm);
    else if (codec == HSC_IMBE)
        imbe_dec_frame(d, in, pcm);
    else if (codec == HSC_DSTAR)
        ambe_dec_frame_dstar(d, in, pcm);
    else
        ambe_dec_frame(d, in, pcm);
}

/* ------------------------------------------------------------ one transcoder */

int hs_xc_init(struct hs_xc *x, int from, int to)
{
    if (!hs_xc_pair_ok(from, to))
        return HSX_PAIR;
    memset(x, 0, sizeof *x);
    x->from = (uint8_t)from;
    x->to = (uint8_t)to;
    x->dec = (uint8_t *)x + HS_XC_AL(sizeof *x);
    x->enc = (uint8_t *)x->dec + hs_xc_dec_size(from);
    memset(x->dec, 0, hs_xc_dec_size(from));    /* as the statics they were */
    memset(x->enc, 0, hs_xc_enc_size(to));
    dec_init(from, x->dec);
    enc_init(to, x->enc);
    return HSX_OK;
}

int hs_xc_frame(struct hs_xc *x, const uint8_t *in, int n, uint8_t *out)
{
    int16_t pcm[HS_XC_N];
    int r;

    x->in++;
    if (!in || n < hs_xc_bytes(x->from)) {      /* lost: the last sound again, fading, then silence */
        x->lost++;
        if (x->lost_run < 255)
            x->lost_run++;
        for (int i = 0; i < HS_XC_N; i++)
            x->last[i] = x->lost_run <= HS_XC_LOST_FADE ? (int16_t)(x->last[i] / 2) : 0;
        memcpy(pcm, x->last, sizeof pcm);
    } else {
        x->lost_run = 0;
        dec_run(x->from, x->dec, in, pcm);
        memcpy(x->last, pcm, sizeof pcm);
    }
    r = enc_run(x->to, x->enc, pcm, out);
    if (r)
        x->out++;
    return r;
}

int hs_xc_flush(struct hs_xc *x, uint8_t *out)
{
    int16_t zero[HS_XC_N];

    memset(zero, 0, sizeof zero);
    while (x->flushed < enc_delay(x->to)) {
        int r;

        x->flushed++;
        if ((r = enc_run(x->to, x->enc, zero, out)) != 0) {
            x->out++;
            return r;
        }
    }
    return 0;
}

int hs_xc_time(struct hs_xc *x, uint32_t us)
{
    uint32_t sum = 0;

    x->us_win[x->us_n % HS_XC_AVG_N] = us;
    x->us_n++;
    x->us_total += us;
    if (us > x->us_max)
        x->us_max = us;
    if (us > HS_XC_HARD_US)
        return HSX_SLOW;
    if (x->us_n < HS_XC_AVG_N)
        return HSX_OK;
    for (int i = 0; i < HS_XC_AVG_N; i++)
        sum += x->us_win[i];
    return sum / HS_XC_AVG_N > HS_XC_AVG_US ? HSX_SLOW : HSX_OK;
}

/* ------------------------------------------------------------ lent for a call */

void hs_xslot_init(struct hs_xslot *s)
{
    memset(s, 0, sizeof *s);
}

void hs_xslot_stop(struct hs_xslot *s, const struct hs_xc_env *env)
{
    if (s->x && env->release)
        env->release(s->x);
    s->x = 0;
    s->lent = 0;
}

int hs_xslot_start(struct hs_xslot *s, const struct hs_xc_env *env, int from, int to, uint32_t id)
{
    size_t n = hs_xc_size(from, to);
    void *p;

    hs_xslot_stop(s, env);
    s->id = id;
    s->ended = 0;
    s->calls++;
    if (!n) {
        s->why = HSX_PAIR;
        return HSX_PAIR;
    }
    p = env->alloc ? env->alloc(n) : 0;
    if (!p) {
        s->why = HSX_MEM;
        s->refused++;
        return HSX_MEM;
    }
    s->x = p;
    s->lent = n;
    s->why = HSX_OK;
    return hs_xc_init(s->x, from, to);
}

int hs_xslot_frame(struct hs_xslot *s, const struct hs_xc_env *env, const uint8_t *in, int n, uint8_t *out)
{
    uint32_t t0 = 0;
    int r;

    if (!s->x)
        return -1;
    if (env->us)
        t0 = env->us();
    r = hs_xc_frame(s->x, in, n, out);
    if (env->us && hs_xc_time(s->x, hs_xc_us_since(env, t0)) != HSX_OK) {
        s->why = HSX_SLOW;
        s->slow++;
        hs_xslot_stop(s, env);          /* never frame after frame too slow */
        return -1;
    }
    return r;
}

int hs_xslot_flush(struct hs_xslot *s, const struct hs_xc_env *env, uint8_t *out)
{
    int r;

    (void)env;
    if (!s->x || s->ended)
        return 0;
    if ((r = hs_xc_flush(s->x, out)) == 0)
        s->ended = 1;
    return r;
}

/* ------------------------------------------------------------ RF -> network: the tap */

void hs_xtap_init(struct hs_xtap *t)
{
    memset(t, 0, sizeof *t);
    t->mode = -1;
}

static void tap_fail(struct hs_xtap *t, const struct hs_xc_env *env, int why, hs_xtap_put_fn put, void *arg)
{
    hs_xslot_stop(&t->slot, env);
    t->to = 0;
    t->failed = 1;
    put(arg, HSE_XFAIL, why, 0, 0, 0, 0);
}

void hs_xtap_event(struct hs_xtap *t, const struct hs_xc_env *env, uint32_t want, uint32_t now_ms, int type, int a,
                   uint32_t src, uint32_t dst, const uint8_t *d, int n, hs_xtap_put_fn put, void *arg)
{
    uint8_t out[HS_XC_MAX];
    int r;

    switch (type) {
    case HSE_BEGIN: {
        int to = (int)(want & 0xFF), modes = (int)(want >> 8 & 0xFF);

        hs_xslot_stop(&t->slot, env);   /* one before it with no end */
        t->mode = (int8_t)hs_mode_of_call(a);
        t->to = 0;
        t->failed = 0;
        t->ids++;
        t->slot.last_ms = now_ms;
        (void)src;                      /* dv_call.h's BEGIN carries none: the tap's number instead */
        put(arg, type, a, t->ids, dst, d, n);
        if (t->mode < 0 || !to || !(modes & (int)HSM_BIT(t->mode)) || hs_codec_of(t->mode) == to)
            return;                     /* not transcoded: as it is */
        t->to = (uint8_t)to;            /* its transcoder is lent with its first frame */
        return;
    }
    case HSE_FRAME:
        if (t->failed)
            return;                     /* the call stopped: nothing more of it */
        if (!t->to) {
            put(arg, type, a, src, dst, d, n);
            return;
        }
        t->slot.last_ms = now_ms;
        if (!(want & HS_XTAP_ON)) {     /* XCODE (or RELAY, the hotspot) turned off during it */
            tap_fail(t, env, HSW_CODEC, put, arg);
            return;
        }
        if (t->stop_id == t->ids) {     /* the relay refused it: nothing to transcode for */
            hs_xslot_stop(&t->slot, env);
            t->to = 0;
            t->failed = 1;
            return;
        }
        if (a != hs_codec_of(t->mode))
            return;                     /* not this call's codec */
        /* the first frame, however long after the begin (a DMR call's wait
           until it says it is clear), or the first after a break so long that
           the transcoder went back (hs_xtap_tick) */
        if (!t->slot.x && hs_xslot_start(&t->slot, env, hs_codec_of(t->mode), t->to, t->ids) != HSX_OK) {
            tap_fail(t, env, HSW_XC_MEM, put, arg);
            return;
        }
        if (a == HSC_C2 && n >= 9 && d && !d[8])
            d = 0;                      /* call_rx.h: Codec 2's "not to be played": lost */
        r = hs_xslot_frame(&t->slot, env, d, n, out);
        if (r < 0)
            tap_fail(t, env, HSW_XC_SLOW, put, arg);
        else if (r > 0)
            put(arg, HSE_FRAME, t->to, 0, 0, out, r);
        return;
    case HSE_END:
        if (t->to && t->slot.x)
            while ((r = hs_xslot_flush(&t->slot, env, out)) > 0)
                put(arg, HSE_FRAME, t->to, 0, 0, out, r);
        hs_xslot_stop(&t->slot, env);
        t->to = 0;
        t->mode = -1;
        put(arg, type, a, src, dst, d, n);
        return;
    default:                            /* IDs, text: as they are */
        put(arg, type, a, src, dst, d, n);
        if (type == HSE_IDS && (a & CALL_CRYPT) && t->to && !t->failed)
            tap_fail(t, env, HSW_CRYPT, put, arg);      /* encrypted: its voice is noise once decoded */
        return;
    }
}

void hs_xtap_tick(struct hs_xtap *t, const struct hs_xc_env *env, uint32_t now_ms)
{
    if (t->slot.x && t->to && t->stop_id == t->ids) {
        hs_xslot_stop(&t->slot, env);   /* the relay refused it, no frame since */
        t->to = 0;
        t->failed = 1;
    }
    if (t->slot.x && now_ms - t->slot.last_ms >= HS_FLOOR_LOST_MS) {
        hs_xslot_stop(&t->slot, env);   /* lost, or quiet: the relay ends what it sent (hs_relay_tick).
                                           Frames of the same call may come back: lent again then */
    }
}

/* ------------------------------------------------------------ network -> RF */

void hs_xair_init(struct hs_xair *l)
{
    memset(l, 0, sizeof *l);
}

int hs_xc_air(struct hs_xair *l, const struct hs_xc_env *env, struct hs_air *a, const uint8_t *in, int n,
              uint8_t *out)
{
    struct hs_xc *x = a->xc_mem;
    uint32_t t0 = 0;
    int r;

    if (!x)
        return -HSA_XC_MEM;
    if (l->x != x || l->id != a->calls) {       /* a new call: set up in the memory lent for it */
        if (hs_xc_init(x, a->net_codec, a->codec) != HSX_OK)
            return -HSA_XC_MEM;
        l->x = x;
        l->id = a->calls;
        l->ended = 0;
        l->calls++;
    }
    if (!in) {                          /* the end: the look-ahead */
        if (l->ended)
            return 0;
        if ((r = hs_xc_flush(x, out)) == 0)
            l->ended = 1;
        return r;
    }
    if (env->us)
        t0 = env->us();
    r = hs_xc_frame(x, in, n, out);
    if (env->us && hs_xc_time(x, hs_xc_us_since(env, t0)) != HSX_OK) {
        l->slow++;
        return -HSA_XC_SLOW;            /* hs_air lets go; the memory goes back after the call */
    }
    return r;
}

/* ------------------------------------------------------------ the bench */
#if HS_XC_BENCH

void hs_xc_voice(long k, int16_t pcm[HS_XC_N])
{
    /* each second: a vowel (two formants) on a pitch 110..200 Hz, the
       last 0.2 s silent; deterministic, the same on every machine */
    static const float f1[4] = { 700.0f, 300.0f, 500.0f, 400.0f }, f2[4] = { 1200.0f, 2300.0f, 1800.0f, 900.0f };
    long sec = k / 50;
    int v = (int)(sec % 4);
    float f0 = 110.0f + 30.0f * (float)(sec % 4);

    for (int n = 0; n < HS_XC_N; n++) {
        long t = k * HS_XC_N + n;
        float x = 0.0f, ph = 2.0f * VM_PI * vm_fmod(f0 * (float)t / 8000.0f, 1.0f);

        if (k % 50 >= 40) {
            pcm[n] = 0;
            continue;
        }
        for (int h = 1; (float)h * f0 < 3600.0f; h++) {
            float f = (float)h * f0, d1 = (f - f1[v]) / 120.0f, d2 = (f - f2[v]) / 180.0f;

            x += (1.0f / (1.0f + d1 * d1) + 0.5f / (1.0f + d2 * d2)) * vm_sin((float)h * ph);
        }
        x *= 3000.0f;
        pcm[n] = (int16_t)(x > 32000.0f ? 32000.0f : x < -32000.0f ? -32000.0f : x);
    }
}

void hs_xc_bench_pair(const struct hs_xc_env *env, int from, int to, int frames, struct hs_xc_bench *r)
{
    struct hs_xslot s;
    uint8_t *bits;
    void *e;
    int16_t pcm[HS_XC_N];
    uint8_t out[HS_XC_MAX];
    int nb = hs_xc_bytes(from), have = 0;

    memset(r, 0, sizeof *r);
    if (!hs_xc_pair_ok(from, to) || frames < 1) {
        r->why = HSX_PAIR;
        return;
    }
    /* the voice in @from, not timed: its encoder lent for that only */
    bits = env->alloc ? env->alloc((size_t)frames * HS_XC_MAX) : 0;
    e = bits && env->alloc ? env->alloc(hs_xc_enc_size(from)) : 0;
    if (!e) {
        if (bits)
            env->release(bits);
        r->why = HSX_MEM;
        return;
    }
    memset(e, 0, hs_xc_enc_size(from));
    enc_init(from, e);
    for (long k = 0; have < frames && k < frames + 4; k++) {
        if (k < frames)
            hs_xc_voice(k, pcm);
        else
            memset(pcm, 0, sizeof pcm);
        if (enc_run(from, e, pcm, bits + (size_t)have * HS_XC_MAX))
            have++;
    }
    env->release(e);
    /* then through the transcoder, each frame timed (no guard: all frames) */
    hs_xslot_init(&s);
    if (hs_xslot_start(&s, env, from, to, 1) != HSX_OK) {
        env->release(bits);
        r->why = HSX_MEM;
        return;
    }
    for (int k = 0; k < have; k++) {
        uint32_t t0 = env->us ? env->us() : 0, dt;

        if (hs_xc_frame(s.x, bits + (size_t)k * HS_XC_MAX, nb, out))
            r->out++;
        dt = env->us ? hs_xc_us_since(env, t0) : 0;
        r->total_us += dt;
        if (dt > r->max_us)
            r->max_us = dt;
        r->frames++;
    }
    hs_xslot_stop(&s, env);
    env->release(bits);
}
#endif
