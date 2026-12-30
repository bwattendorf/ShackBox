/* The hotspot's FM OUT: see hs_fm_out.h. The voc task only (VFP). */
#include "lib.h"
#include "hs_air.h"
#include "hs_fm_out.h"

#define RATE     48000
#define DIT      (RATE * 6 / 100)       /* 20 words a minute */
#define TONE_C   0.994521895f           /* 800 Hz at 48 kHz: cos, sin of a sample's step */
#define TONE_S   0.104528463f
#define TONE_AMP 10000.0f               /* 800 Hz: about 0.8 kHz of deviation, under the voice */
#define RAMP     (1.0f / 240)           /* 5 ms */
#define PEAK_TO  22000.0f               /* the voice's peaks are brought to here ... */
#define GAIN_MAX 4.0f                   /* ... by no more than this */
#define QUIET    600.0f                 /* a frame under it is a pause, not a voice to turn up */
#define ROOF     30000.0f

const char *hs_fmo_morse(char c)
{
    static const char *const az[26] = {
        ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---", "-.-", ".-..", "--",
        "-.", "---", ".--.", "--.-", ".-.", "...", "-", "..-", "...-", ".--", "-..-", "-.--", "--..",
    };
    static const char *const d09[10] = {
        "-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...", "---..", "----.",
    };

    if (c >= 'A' && c <= 'Z')
        return az[c - 'A'];
    if (c >= 'a' && c <= 'z')
        return az[c - 'a'];
    if (c >= '0' && c <= '9')
        return d09[c - '0'];
    return c == '/' ? "-..-." : "";
}

/* 8 to 48 kHz: a low-pass at 3.65 kHz (72 taps, Kaiser), a row a phase */
static const float up[HS_FMO_UP][HS_FMO_TAPS] = {
    { -0.00109292f, 0.00741474f, -0.02268071f, 0.04958309f, -0.08964851f, 0.16043537f,
      0.90284659f, 0.00970071f, -0.03379733f, 0.02731532f, -0.01494959f, 0.00531844f },
    { -0.00123092f, 0.00801626f, -0.02654845f, 0.06493213f, -0.13830052f, 0.34074747f,
      0.83208689f, -0.09705490f, 0.01607278f, 0.00462371f, -0.00618295f, 0.00277825f },
    { -0.00073731f, 0.00614817f, -0.02395153f, 0.06691333f, -0.16454568f, 0.52930351f,
      0.70116926f, -0.15413848f, 0.05094415f, -0.01341022f, 0.00130502f, 0.00061484f },
    { 0.00061484f, 0.00130502f, -0.01341022f, 0.05094415f, -0.15413848f, 0.70116926f,
      0.52930351f, -0.16454568f, 0.06691333f, -0.02395153f, 0.00614817f, -0.00073731f },
    { 0.00277825f, -0.00618295f, 0.00462371f, 0.01607278f, -0.09705490f, 0.83208689f,
      0.34074747f, -0.13830052f, 0.06493213f, -0.02654845f, 0.00801626f, -0.00123092f },
    { 0.00531844f, -0.01494959f, 0.02731532f, -0.03379733f, 0.00970071f, 0.90284659f,
      0.16043537f, -0.08964851f, 0.04958309f, -0.02268071f, 0.00741474f, -0.00109292f },
};

void hs_fmo_init(struct hs_fmo *o)
{
    memset(o, 0, sizeof *o);
    o->gain = 1.0f;
}

static int16_t s16(float x)
{
    return (int16_t)(x > ROOF ? ROOF : x < -ROOF ? -ROOF : x);
}

/* o->in at an even level, at 48 kHz, into o->out */
static void voice(struct hs_fmo *o)
{
    float pk = 0, want, step;

    for (int i = 0; i < HS_FMO_N; i++) {
        float v = o->in[i] < 0 ? -(float)o->in[i] : (float)o->in[i];

        if (v > pk)
            pk = v;
    }
    o->peak = pk > o->peak ? pk : o->peak * 0.99f;      /* falls by half in 1.4 s */
    want = o->peak > QUIET ? PEAK_TO / o->peak : o->gain;
    want = want > GAIN_MAX ? GAIN_MAX : want;
    if (want > o->gain)
        want = o->gain + (want - o->gain) * 0.1f;       /* up slowly, down at once */
    step = (want - o->gain) / HS_FMO_N;
    for (int i = 0; i < HS_FMO_N; i++) {
        o->gain += step;
        for (int k = HS_FMO_TAPS - 1; k > 0; k--)
            o->h[k] = o->h[k - 1];
        o->h[0] = (float)o->in[i] * o->gain;
        for (int p = 0; p < HS_FMO_UP; p++) {
            float y = 0;

            for (int k = 0; k < HS_FMO_TAPS; k++)
                y += up[p][k] * o->h[k];
            o->out[i * HS_FMO_UP + p] = s16(y);
        }
    }
}

/* the next mark or space of the call sign: its length, samples; 0 the end */
static int element(struct hs_fmo *o)
{
    const char *m = hs_fmo_morse(o->id[o->ch]);

    if (!o->id[o->ch])
        return 0;
    if (o->key) {                       /* a mark is over: the space after it */
        o->key = 0;
        if (m[++o->el])
            return DIT;
        o->ch++;
        o->el = 0;
        return 3 * DIT;
    }
    while (!m[0]) {                     /* no Morse for it: skipped */
        if (!o->id[++o->ch])
            return 0;
        m = hs_fmo_morse(o->id[o->ch]);
    }
    o->key = 1;
    return m[o->el] == '-' ? 3 * DIT : DIT;
}

/* a frame of the call sign; 0: it was the last */
static int morse(struct hs_fmo *o)
{
    int more = 1;

    for (int i = 0; i < HS_FMO_N * HS_FMO_UP; i++) {
        float c = o->c * TONE_C - o->s * TONE_S;

        o->s = o->s * TONE_C + o->c * TONE_S;
        o->c = c;
        if (more && o->run-- <= 0) {
            o->run = element(o) - 1;
            more = o->run >= 0;
        }
        if (more && o->key)
            o->env = o->env + RAMP > 1.0f ? 1.0f : o->env + RAMP;
        else
            o->env = o->env - RAMP < 0 ? 0 : o->env - RAMP;
        o->out[i] = (int16_t)(TONE_AMP * o->env * o->s);
    }
    {   /* the tone's size kept: rounding would let it drift */
        float k = 1.5f - 0.5f * (o->c * o->c + o->s * o->s);

        o->c *= k;
        o->s *= k;
    }
    return more;
}

static void start(struct hs_fmo *o, struct hs_air *a, const char *me, uint32_t now)
{
    o->call = a->calls;
    o->held = 0;
    o->at = HFO_LEAD;
    o->left = HS_FMO_LEAD;
    o->begin_ms = now;
    o->peak = 0;
    o->gain = 1.0f;
    memset(o->h, 0, sizeof o->h);
    format(o->id, sizeof o->id, "%s", me);
    o->ch = o->el = o->key = 0;
    o->run = 0;
    o->c = 1.0f;
    o->s = o->env = 0;
    o->calls++;
}

static int all_out(const struct hs_air *a)
{
    return a->net_ended && a->rd == a->wr && a->xc_done;
}

/* the next 20 ms into o->out; 0: nothing more to send */
static int block(struct hs_fmo *o, struct hs_air *a, int tot_s, uint32_t now)
{
    if (o->at == HFO_VOICE) {
        if (now - o->begin_ms >= (uint32_t)(tot_s > HS_FMO_END_S ? tot_s - HS_FMO_END_S : 1) * 1000u) {
            o->cut_long++;
            o->at = HFO_GAP;
            o->left = 5;
        } else if (hs_air_take(a, HSC_PCM, (uint8_t *)o->in)) {
            o->frames++;
            voice(o);
            return 1;
        } else if (all_out(a)) {
            o->at = HFO_GAP;
            o->left = 5;
        } else {                        /* late: silence, no click (through the filter) */
            o->gaps++;
            memset(o->in, 0, sizeof o->in);
            voice(o);
            return 1;
        }
    }
    if (o->at == HFO_ID) {
        if (morse(o))
            return 1;
        o->ids++;
        o->id_ever = 1;
        o->id_ms = now;
        o->at = HFO_TAIL;
        o->left = 3;
        return 1;
    }
    if (o->at != HFO_LEAD && o->at != HFO_GAP && o->at != HFO_TAIL)
        return 0;
    memset(o->out, 0, sizeof o->out);
    if (--o->left <= 0) {
        if (o->at == HFO_LEAD) {
            o->at = HFO_VOICE;
        } else if (o->at == HFO_GAP && o->id[0] && (!o->id_ever || now - o->id_ms >= HS_FMO_ID_MS)) {
            o->at = HFO_ID;
        } else if (o->at == HFO_GAP) {
            o->at = HFO_TAIL;
            o->left = 3;
        } else {
            o->at = HFO_DRAIN;
        }
    }
    return 1;
}

void hs_fmo_run(struct hs_fmo *o, struct hs_air *a, const char *me, int tot_s, uint32_t now_ms,
                int (*ahead_ms)(void), int (*put)(const int16_t *s, int n))
{
    if (o->call != a->calls || o->at == HFO_IDLE)
        start(o, a, me, now_ms);
    for (int k = 0; k < 4 && ahead_ms() < HS_FMO_AHEAD; k++) {
        int r;

        if (!o->held && !block(o, a, tot_s, now_ms))
            break;
        r = put(o->out, HS_FMO_N * HS_FMO_UP);
        if (!r && (!o->held || now_ms - o->held_ms < HS_FMO_HOLD_MS)) {
            if (!o->held) {
                o->held = 1;            /* the same again at the next pass */
                o->held_ms = now_ms;
                o->holds++;
            }
            return;
        }
        o->held = 0;
        if (r <= 0) {
            o->at = HFO_DONE;           /* the sound line is not ours, or does not run: let go */
            a->fm_done = 1;
            return;
        }
    }
    if (o->at == HFO_DRAIN && ahead_ms() <= 0) {
        o->at = HFO_DONE;
        a->fm_done = 1;                 /* hs_air_poll lets go */
    }
}
