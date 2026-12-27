/* "NXDN heard" with nobody there: what each digital receiver says it heard
 * (a call begun: the hotspot's page, its AUTO, the call line; a code read:
 * SET > DV Modes' "Heard") of what is not that mode's signal, and how soon
 * and how weak it still hears its own.
 *
 * The radio's channel is a limiter-discriminator behind a 12.5 kHz filter:
 * the signal as FM at a complex baseband, noise added there for a given
 * carrier to noise ratio in the filter, then the phase's step (so an empty
 * channel's noise and a weak signal's clicks are as a real one gives them),
 * 24 kHz.
 *   - an empty channel, an FM voice at three levels, and each other mode's
 *     own transmission (its own encoder) at three: no call begun, no code;
 *   - NXDN's own from its start and from anywhere in it: heard as soon as
 *     its first whole frame is in, and at 7 dB still each time.
 * "test_dv_heard N": N times as long; "test_dv_heard 1 o": NXDN's own at
 * more levels, 200 each (the figures in docs/IDEAS.md). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "modes.h"
#include "dv_area.h"
#include "dv_call.h"
#include "dv_filter.h"
#include "settings.h"
#include "call_rx.h"
#include "nxdn.h"
#include "../app/dv_set.h"

struct dv_rx_seen dv_rx_seen;

void settings_get(struct settings *s)
{
    memset(s, 0, sizeof *s);
    memcpy(s->my_call, "Q0TST", 6);
    s->dmr_id = 1234567;
    s->nxdn_id = 1234;
    s->p25_id = 1234;
}
int call_rx_post(int type, const uint8_t *p, int n) { (void)type; (void)p; (void)n; return 0; }
int dv_sql_open(int dsql, const char *ur, const char *my, int flag1)
{
    (void)dsql; (void)ur; (void)my; (void)flag1;
    return 1;
}
void dv_set_read(int *dsql, char my[16]) { *dsql = 0; memset(my, 0, 16); }

static const struct { const struct dv_mode *m; const char *name; int dvf; } md[] = {
    { &dv_p25, "P25", DVF_P25 },       { &dv_dmr, "DMR", DVF_DMR },    { &dv_nxdn96, "NXDN96", DVF_NXDN },
    { &dv_nxdn48, "NXDN48", DVF_NXDN }, { &dv_ysf, "YSF", DVF_YSF },    { &dv_dstar, "D-STAR", -1 },
    { &dv_m17, "M17", DVF_M17 },
};
#define N_MD   ((int)(sizeof md / sizeof md[0]))
#define FS     48000
#define AIR_N  (LINK_RATE * 9)
#define BLK    240

static unsigned long long seed;
static double uni(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return ((seed >> 11) + 0.5) / 9007199254740992.0;
}
static void gauss2(float *a, float *b)
{
    double r = sqrt(-2.0 * log(uni())), p = 2.0 * M_PI * uni();

    *a = (float)(r * cos(p));
    *b = (float)(r * sin(p));
}

/* ---- the channel ---- */

#define TAPS 41
static float fir[TAPS], zi[2 * TAPS], zq[2 * TAPS], noise_sd, last_i, last_q;
static int zat;
static double phase;

static void chan_init(double cnr_db)
{
    double sum = 0, e = 0;

    for (int i = 0; i < TAPS; i++) {    /* +-6.25 kHz of 48 kHz */
        double x = i - TAPS / 2, w = 0.54 + 0.46 * cos(2 * M_PI * x / TAPS);

        fir[i] = (float)((x ? sin(2 * M_PI * 6250.0 / FS * x) / (M_PI * x) : 2 * 6250.0 / FS) * w);
        sum += fir[i];
    }
    for (int i = 0; i < TAPS; i++) {
        fir[i] /= (float)sum;
        e += fir[i] * fir[i];
    }
    /* the noise after the filter: its power e * 2 sd^2, the carrier's 1 */
    noise_sd = (float)sqrt(pow(10.0, -cnr_db / 10.0) / (2.0 * e));
    memset(zi, 0, sizeof zi);
    memset(zq, 0, sizeof zq);
    zat = 0;
    phase = 0;
    last_i = 1;
    last_q = 0;
}

/* a sample at 24 kHz of the frequency @hz (@on 0: no carrier) */
static int16_t chan(double hz, int on)
{
    double sum = 0;

    for (int k = 0; k < FS / LINK_RATE; k++) {
        float a, b, i = 0, q = 0;

        gauss2(&a, &b);
        phase += 2 * M_PI * hz / FS;
        if (phase > M_PI)
            phase -= 2 * M_PI;
        else if (phase < -M_PI)
            phase += 2 * M_PI;
        a = a * noise_sd + (on ? (float)cos(phase) : 0);
        b = b * noise_sd + (on ? (float)sin(phase) : 0);
        zi[zat] = zi[zat + TAPS] = a;
        zq[zat] = zq[zat + TAPS] = b;
        zat = (zat + 1) % TAPS;
        for (int j = 0; j < TAPS; j++) {
            i += fir[j] * zi[zat + j];
            q += fir[j] * zq[zat + j];
        }
        sum += atan2(q * last_i - i * last_q, i * last_i + q * last_q);
        last_i = i;
        last_q = q;
    }
    sum = sum / (2 * M_PI) * LINK_RATE * LINK_DISC_PER_HZ;
    return (int16_t)(sum > 32767 ? 32767 : sum < -32767 ? -32767 : sum);
}

/* ---- the signals ---- */

static float air[N_MD][AIR_N];          /* each mode's own transmission: Hz */
static int air_n[N_MD];

static int16_t mic(int i)
{
    float t = (float)i / LINK_AUDIO_RATE, env = 0.5f + 0.5f * sinf(2.0f * (float)M_PI * 3.0f * t);

    return (int16_t)(8000.0f * env * (sinf(2.0f * (float)M_PI * 300.0f * t) + 0.5f * sinf(2.0f * (float)M_PI * 1100.0f * t)));
}

static void make(int k)
{
    int16_t o[LINK_TX_PER];
    int n = 0, i, talk = LINK_AUDIO_RATE * 6;

    md[k].m->rx_start();
    md[k].m->tx_start();
    for (i = 0; n + LINK_TX_PER <= AIR_N; i++) {
        if (i == talk)
            md[k].m->tx_stop();
        /* half of it speech, half silence: frames that repeat */
        if (!md[k].m->tx_sample(i < talk / 2 ? mic(i) : 0, o))
            break;
        for (int j = 0; j < LINK_TX_PER; j++)
            air[k][n++] = (float)o[j] * (LINK_DEV_FULL / 32767.0f);
    }
    air_n[k] = n;
    CHECK(n > LINK_RATE * 5 && n < AIR_N);
}

static double voice_hz(uint32_t n)      /* an FM voice: tones, a syllable rhythm, CTCSS */
{
    double t = (double)n / LINK_RATE, env = 0.5 + 0.5 * sin(2 * M_PI * 4 * t), f = 180 + 40 * sin(2 * M_PI * 0.7 * t);

    return 3000 * env * (0.5 * sin(2 * M_PI * f * t) + 0.3 * sin(2 * M_PI * 3 * f * t + 1) + 0.2 * sin(2 * M_PI * 9.3 * f * t)) +
           400 * sin(2 * M_PI * 100 * t);
}

/* ---- what is said ---- */

static uint32_t begun, begun_at, fed;
static int voiced;

static void tap(int type, int a, uint32_t src, uint32_t dst, const uint8_t *d, int n)
{
    (void)a; (void)src; (void)dst; (void)d; (void)n;
    if (type == DV_TAP_BEGIN && !begun++)
        begun_at = fed;
}
static void on_voice(int codec, const uint8_t *b, int n) { (void)codec; (void)b; (void)n; voiced++; }

static uint32_t codes(int k) { return md[k].dvf < 0 ? 0 : dv_heard[md[k].dvf].codes; }

static int16_t *rec;                    /* a source as every receiver gets it */
static long rec_n;

/* @sec of source @src (-2 an empty channel, -1 the FM voice, else a mode's
 * signal over and over) at @cnr into rec */
static void record(int src, double cnr, int sec)
{
    rec_n = (long)sec * LINK_RATE;
    rec = malloc((size_t)rec_n * sizeof *rec);
    CHECK(rec != 0);
    chan_init(src == -2 ? 0 : cnr);
    for (long n = 0; rec && n < rec_n; n++)
        rec[n] = chan(src == -2 ? 0 : src == -1 ? voice_hz((uint32_t)n) : air[src][n % air_n[src]], src != -2);
}

static void falses(int mult)
{
    static const double lv[3] = { 25, 10, 5 };

    for (int src = -2; src < N_MD; src++)
        for (int l = 0; l < (src == -2 ? 1 : 3); l++) {
            record(src, lv[l], (src == -2 ? 300 : 60) * mult);
            for (int k = 0; rec && k < N_MD; k++) {
                uint32_t c0 = codes(k), c;

                if (src == k)
                    continue;
                begun = 0;
                md[k].m->rx_start();
                for (long i = 0; i + BLK <= rec_n; i += BLK)
                    md[k].m->rx_samples(&rec[i], BLK);
                c = codes(k) - c0;
                if (begun || c || mult > 1)
                    printf("%-7s hears %-8s %2.0f dB, %ld s: %u calls, %u codes\n", md[k].name,
                           src == -2 ? "nothing" : src < 0 ? "FM voice" : md[src].name, src == -2 ? 0 : lv[l],
                           rec_n / LINK_RATE, (unsigned)begun, (unsigned)c);
                CHECK_EQ(begun, 0);
                CHECK_EQ(c, 0);
            }
            free(rec);
        }
}

/* receiver @k comes into its own signal at @off samples: 1 when a call is
 * heard within 1 s, its time (ms) to *@ms, the voice frames in that second */
static int own(int k, int off, double cnr, double *ms)
{
    int16_t x[BLK];
    int n = off;

    chan_init(cnr);
    begun = 0;
    fed = 0;
    voiced = 0;
    md[k].m->rx_start();
    for (; fed < LINK_RATE;) {
        for (int i = 0; i < BLK; i++, n++)
            x[i] = chan(n < air_n[k] ? air[k][n] : 0, n < air_n[k]);
        fed += BLK;
        md[k].m->rx_samples(x, BLK);
    }
    *ms = begun_at * 1000.0 / LINK_RATE;
    return begun != 0;
}

/* NXDN's own, strong and at 7 dB: the times are those before the fix too */
static void own_heard(int k, int strong_ms, int weak_ms)
{
    double ms;

    for (int t = 0; t < 40; t++) {
        int off = t & 1 ? LINK_RATE / 2 + (int)(uni() * LINK_RATE * 4) : 0;

        CHECK(own(k, off, 25, &ms) == 1);
        CHECK(ms <= strong_ms);
        CHECK(voiced >= 36);
        CHECK(own(k, off, 7, &ms) == 1);
        CHECK(ms <= weak_ms);
    }
}

static void owns(int k, int tries, const double *lv, int nlv)
{
    for (int late = 0; late < 2; late++)
        for (int l = 0; l < nlv; l++) {
            double sum = 0, ms, worst = 0;
            int got = 0;
            long v = 0;

            for (int t = 0; t < tries; t++)
                if (own(k, late ? LINK_RATE / 2 + (int)(uni() * LINK_RATE * 4) : 0, lv[l], &ms)) {
                    got++;
                    sum += ms;
                    v += voiced;
                    worst = ms > worst ? ms : worst;
                }
            printf("%-7s own %s %4.1f dB: heard %d of %d, %.0f ms (worst %.0f), %.1f voice frames in 1 s\n", md[k].name,
                   late ? "late " : "start", lv[l], got, tries, got ? sum / got : 0, worst, got ? (double)v / got : 0);
        }
}

int main(int argc, char **argv)
{
    static const double lv[] = { 25, 12, 9, 7, 6, 5, 4, 3 };
    int mult = argc > 1 ? atoi(argv[1]) : 1;

    seed = 88172645463325252ull;
    dv_call_tap = tap;
    dv_voice = on_voice;
    for (int k = 0; k < N_MD; k++)
        make(k);
    if (argc < 3 || argv[2][0] != 'o') {
        falses(mult);
        own_heard(2, 90, 170);
        own_heard(3, 170, 330);
    }
    if (argc > 2 && argv[2][0] == 'o') {
        owns(2, 200, lv, 8);
        owns(3, 200, lv, 8);
    }
    return check_done("test_dv_heard");
}
