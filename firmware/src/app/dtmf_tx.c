/* DTMF send: see dtmf_tx.h */
#include "gen_tx.h"
#include "lib.h"
#include "dtmf_tx.h"
#include "modes.h"
#include "radio.h"
#include "tx_guard.h"

#define PER_MS  (LINK_RATE / 1000)      /* frequency samples a millisecond */
#define DEV_Q   (DTMF_TX_DEV_HZ * 32768 / 4000)         /* the pair's peak, LINK_DEV_FULL's Q15 */
#define CTCSS_Q (DTMF_TX_CTCSS_DEV_HZ * 32768 / 4000)
#define TWIST_K 1259                    /* 10^(DTMF_TX_TWIST_DB / 20) x 1000 */
#define RAMP    (DTMF_TX_RAMP_MS * PER_MS)

#if DTMF_TX_DEV_HZ + DTMF_TX_CTCSS_DEV_HZ >= 4000
#error "DTMF: the deviation must stay under the frequency's full scale (4000 Hz)"
#endif
#if DTMF_TX_TWIST_DB != 2
#error "DTMF: TWIST_K is 10^(2/20)"
#endif

static const int16_t row_hz[4] = { 697, 770, 852, 941 };         /* ITU-T Q.23 */
static const int16_t col_hz[4] = { 1209, 1336, 1477, 1633 };
static const char keys[17] = "123A456B789C*0#D";

/* sin(2 pi i / 256), Q15, and its first point again at the end */
static const int16_t sine[257] = {
    0, 804, 1608, 2410, 3212, 4011, 4808, 5602, 6393, 7179, 7962, 8739,
    9512, 10278, 11039, 11793, 12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530,
    18204, 18868, 19519, 20159, 20787, 21403, 22005, 22594, 23170, 23731, 24279, 24811,
    25329, 25832, 26319, 26790, 27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956,
    30273, 30571, 30852, 31113, 31356, 31580, 31785, 31971, 32137, 32285, 32412, 32521,
    32609, 32678, 32728, 32757, 32767, 32757, 32728, 32678, 32609, 32521, 32412, 32285,
    32137, 31971, 31785, 31580, 31356, 31113, 30852, 30571, 30273, 29956, 29621, 29268,
    28898, 28510, 28105, 27683, 27245, 26790, 26319, 25832, 25329, 24811, 24279, 23731,
    23170, 22594, 22005, 21403, 20787, 20159, 19519, 18868, 18204, 17530, 16846, 16151,
    15446, 14732, 14010, 13279, 12539, 11793, 11039, 10278, 9512, 8739, 7962, 7179,
    6393, 5602, 4808, 4011, 3212, 2410, 1608, 804, 0, -804, -1608, -2410,
    -3212, -4011, -4808, -5602, -6393, -7179, -7962, -8739, -9512, -10278, -11039, -11793,
    -12539, -13279, -14010, -14732, -15446, -16151, -16846, -17530, -18204, -18868, -19519, -20159,
    -20787, -21403, -22005, -22594, -23170, -23731, -24279, -24811, -25329, -25832, -26319, -26790,
    -27245, -27683, -28105, -28510, -28898, -29268, -29621, -29956, -30273, -30571, -30852, -31113,
    -31356, -31580, -31785, -31971, -32137, -32285, -32412, -32521, -32609, -32678, -32728, -32757,
    -32767, -32757, -32728, -32678, -32609, -32521, -32412, -32285, -32137, -31971, -31785, -31580,
    -31356, -31113, -30852, -30571, -30273, -29956, -29621, -29268, -28898, -28510, -28105, -27683,
    -27245, -26790, -26319, -25832, -25329, -24811, -24279, -23731, -23170, -22594, -22005, -21403,
    -20787, -20159, -19519, -18868, -18204, -17530, -16846, -16151, -15446, -14732, -14010, -13279,
    -12539, -11793, -11039, -10278, -9512, -8739, -7962, -7179, -6393, -5602, -4808, -4011,
    -3212, -2410, -1608, -804, 0,
};

/* The code and its timing, kept by the gui task before the start and read
 * by the voc task once keyed (gen_tx_start publishes the mode after
 * them); the generator's own state, the voc task's */
static struct {
    uint8_t sending;                    /* started, until gen_tx has let go */
    uint8_t n;
    char code[DTMF_TX_CODE];
    uint32_t tone, pause;               /* samples */
    uint32_t inc_c;                     /* CTCSS: its phase step, 0 none */
    /* the voc task */
    uint32_t pos, end;
    int cur;                            /* the digit whose tones are set, -1 none */
    uint32_t inc_r, inc_k, ph_r, ph_k, ph_c;
    int32_t amp_r, amp_k;
} t;

int dtmf_tx_pair(int digit, int *rh, int *ch)
{
    for (int i = 0; i < 16; i++)
        if (digit && keys[i] == digit) {
            *rh = row_hz[i / 4];
            *ch = col_hz[i % 4];
            return 1;
        }
    return 0;
}

static uint32_t step_of(uint32_t centi_hz)    /* a phase step for @centi_hz / 100 Hz */
{
    return (uint32_t)(((uint64_t)centi_hz << 32) / (LINK_RATE * 100u));
}

/* sin of a 32-bit phase, Q15: the table, straight lines between */
static int32_t sin_of(uint32_t ph)
{
    int i = (int)(ph >> 24), f = (int)((ph >> 16) & 0xFF);

    return sine[i] + (((int32_t)(sine[i + 1] - sine[i]) * f) >> 8);
}

/* a burst's rise and fall: sin^2 over RAMP samples, Q15 */
static int32_t ramp_of(uint32_t k)
{
    int32_t s = sin_of((uint32_t)(((uint64_t)k << 32) / (4u * RAMP)));

    return (s * s) >> 15;
}

/* the voc task, once keyed */
static void start(void)
{
    t.pos = 0;
    t.end = (DTMF_TX_LEAD_MS + DTMF_TX_TAIL_MS) * PER_MS + t.n * (t.tone + t.pause);
    t.cur = -1;
    t.ph_r = t.ph_k = t.ph_c = 0;
}

static void stop(void)
{
    t.end = 0;                          /* the voc task: nothing more */
}

/* the digit @d's tones, its deviations in proportion to the frequency
 * and the column's twisted up */
static void set_digit(int d)
{
    int rh = 0, ch = 0;
    int32_t wr, wk;

    dtmf_tx_pair(t.code[d], &rh, &ch);
    wr = rh * 1000;
    wk = ch * TWIST_K;
    t.amp_r = (int32_t)((int64_t)DEV_Q * wr / (wr + wk));
    t.amp_k = DEV_Q - t.amp_r;
    t.inc_r = step_of((uint32_t)rh * 100u);
    t.inc_k = step_of((uint32_t)ch * 100u);
    t.ph_r = t.ph_k = 0;                /* each burst from zero: its ramp starts it */
    t.cur = d;
}

/* one frequency sample: the carrier's deviation, Q15 of 4000 Hz */
static int16_t sample(void)
{
    int32_t v = 0;
    uint32_t lead = DTMF_TX_LEAD_MS * PER_MS, p = t.pos;

    if (p >= lead && p < lead + t.n * (t.tone + t.pause)) {
        uint32_t d = (p - lead) / (t.tone + t.pause), k = (p - lead) % (t.tone + t.pause);

        if (k < t.tone) {
            int32_t env = k < RAMP ? ramp_of(k) : k >= t.tone - RAMP ? ramp_of(t.tone - k) : 32768;

            if (t.cur != (int)d)
                set_digit((int)d);
            v = (int32_t)(((int64_t)(t.amp_r * sin_of(t.ph_r) + t.amp_k * sin_of(t.ph_k)) * env) >> 30);
            t.ph_r += t.inc_r;
            t.ph_k += t.inc_k;
        }
    }
    if (t.inc_c) {
        v += (CTCSS_Q * sin_of(t.ph_c)) >> 15;
        t.ph_c += t.inc_c;
    }
    t.pos++;
    return (int16_t)v;
}

static int freq(int16_t mic, int16_t *out)
{
    (void)mic;
    for (int k = 0; k < LINK_TX_PER; k++)
        out[k] = t.pos < t.end ? sample() : 0;
    return t.pos < t.end;
}

static const struct gen_tx_mode dtmf_mode = {
    .name    = "DTMF",
    .kind    = GEN_TX_DTMF,
    .src     = TXG_SRC_DTMF,
    .carrier = GEN_TX_FREQ,
    .modes   = 1u << RADIO_FM,
    .ask_s   = DTMF_TX_ASK_S,
    .start   = start,
    .stop    = stop,
    .freq    = freq,
};

int dtmf_tx_send(const char *code, int speed_ms, int ctcss_dhz, uint32_t hz, int radio_mode)
{
    int n = code ? (int)strlen(code) : 0, why, rh, ch;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    dtmf_tx_poll();                     /* the last code over (the page may have been closed) */
    if (n == 0 || n >= DTMF_TX_CODE || speed_ms < DTMF_TX_SPEED_MIN || speed_ms > DTMF_TX_SPEED_MAX ||
        (ctcss_dhz && (ctcss_dhz < DTMF_TX_CTCSS_MIN || ctcss_dhz > DTMF_TX_CTCSS_MAX)) || t.sending ||
        gen_tx_now() || radio_tx.on)
        return TXG_LOCKED;              /* arming now would stop another mode's transmission */
    for (int i = 0; i < n; i++)
        if (!dtmf_tx_pair(code[i], &rh, &ch))
            return TXG_LOCKED;
    why = gen_tx_check(&dtmf_mode, hz, radio_mode);   /* the rest of the refusals before arming, which */
    if (why != TXG_OK)                  /* disarms every other mode (#109 A4) */
        return why;
    why = gen_tx_arm(GEN_TX_DTMF);
    if (why != TXG_OK)
        return why;
    memcpy(t.code, code, (unsigned)n + 1);
    t.n = (uint8_t)n;
    t.tone = t.pause = (uint32_t)speed_ms * PER_MS;
    t.inc_c = ctcss_dhz ? step_of((uint32_t)ctcss_dhz * 10u) : 0;
    why = gen_tx_start(&dtmf_mode, hz, radio_mode);
    if (why != TXG_OK) {
        gen_tx_disarm(GEN_TX_DTMF);
        return why;
    }
    t.sending = 1;
    return TXG_OK;
}

void dtmf_tx_poll(void)
{
    if (t.sending && gen_tx_now() != &dtmf_mode) {
        t.sending = 0;
        gen_tx_disarm(GEN_TX_DTMF);     /* one SEND, one code */
    }
}

void dtmf_tx_stop(void)
{
    if (t.sending)
        gen_tx_disarm(GEN_TX_DTMF);     /* gen_tx ends it at its next poll */
}

int dtmf_tx_on_air(void)
{
    return t.sending;
}

int dtmf_tx_locked(void)
{
    return gen_tx_locked(GEN_TX_DTMF);
}
