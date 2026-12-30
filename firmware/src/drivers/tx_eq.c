/* TX EQ: tx_eq.h */
#include "settings.h"
#include "tx_eq.h"

/* the DSP's own at its start (dsp/txeq.c txeq_hz), Q 1.4 */
static const uint16_t def_hz[TX_EQ_BANDS] = { 80, 160, 300, 500, 800, 1200, 1800, 2600, 3600, 4700 };
#define DEF_Q 28

/* Craig N6MUD's default profile (705-ESSB-DSP docs/default-eq.md) */
static const struct tx_eq_band n6mud[TX_EQ_BANDS] = {
    { 46, 0, 76 }, { 50, 8, 120 }, { 105, 3, 120 }, { 160, -26, 40 }, { 320, -6, 40 },
    { 520, -4, 40 }, { 1600, 12, 20 }, { 3200, 8, 40 }, { 4500, 10, 40 }, { 6000, 10, 20 },
};

volatile uint32_t tx_eq_word[TX_EQ_WORDS] = { 0x5E000000 };
volatile int tx_eq_n = 1;
volatile int tx_cessb_on;

int tx_cessb_bit(int on)
{
    return TX_CESSB_BENCHED && on ? 0x200 : 0;
}

void tx_eq_profile(struct tx_eq *e, const struct settings *s, int prof)
{
    e->prof = prof == TX_EQ_N6MUD ? TX_EQ_N6MUD : TX_EQ_USER;
    for (int i = 0; i < TX_EQ_BANDS; i++) {
        if (e->prof == TX_EQ_N6MUD) {
            e->b[i] = n6mud[i];
            continue;
        }
        e->b[i].hz = s->tx_eq_hz[i] >= TX_EQ_HZ_LO && s->tx_eq_hz[i] <= TX_EQ_HZ_HI ? s->tx_eq_hz[i] : def_hz[i];
        e->b[i].gain = s->tx_eq_gain[i] >= -TX_EQ_GAIN && s->tx_eq_gain[i] <= TX_EQ_GAIN ? s->tx_eq_gain[i] : 0;
        e->b[i].q = s->tx_eq_q[i] >= 1 && s->tx_eq_q[i] <= TX_EQ_Q_HI ? s->tx_eq_q[i] : DEF_Q;
    }
}

void tx_eq_get(const struct settings *s, struct tx_eq *e)
{
    e->on = s->tx_eq_on == 1;
    tx_eq_profile(e, s, s->tx_eq_prof);
}

void tx_eq_put(struct settings *s, const struct tx_eq *e)
{
    s->tx_eq_on = e->on == 1;
    s->tx_eq_prof = e->prof;
    if (e->prof != TX_EQ_USER)
        return;
    for (int i = 0; i < TX_EQ_BANDS; i++) {
        s->tx_eq_hz[i] = e->b[i].hz == def_hz[i] ? 0 : e->b[i].hz;
        s->tx_eq_gain[i] = e->b[i].gain;
        s->tx_eq_q[i] = e->b[i].q == DEF_Q ? 0 : e->b[i].q;
    }
}

int tx_eq_flat(const struct tx_eq *e)
{
    for (int i = 0; i < TX_EQ_BANDS; i++)
        if (e->b[i].gain)
            return 0;
    return 1;
}

int tx_eq_step(struct tx_eq *e, const struct settings *s, int band, int field, int by)
{
    struct tx_eq_band b;
    int v, d;

    if (band < 0 || band >= TX_EQ_BANDS || !by)
        return 0;
    b = e->b[band];
    d = by > 0 ? 1 : -1;
    if (field == TX_EQ_F_GAIN) {
        v = b.gain + d;
        if (v < -TX_EQ_GAIN || v > TX_EQ_GAIN)
            return 0;
        b.gain = (int8_t)v;
    } else if (field == TX_EQ_F_HZ) {   /* about 3 to 10 % a step, on round numbers */
        int unit = b.hz + (d < 0 ? -1 : 0) < 200 ? 5 : b.hz + (d < 0 ? -1 : 0) < 1000 ? 20 : 100;

        v = d > 0 ? (b.hz / unit + 1) * unit : (b.hz - 1) / unit * unit;
        if (v < TX_EQ_HZ_LO || v > TX_EQ_HZ_HI)
            return 0;
        b.hz = (uint16_t)v;
    } else if (field == TX_EQ_F_Q) {
        int at = b.q + (d < 0 ? -1 : 0), unit = at < 20 ? 1 : at < 60 ? 2 : 10;

        v = d > 0 ? (b.q / unit + 1) * unit : (b.q - 1) / unit * unit;
        if (v < 1 || v > TX_EQ_Q_HI)
            return 0;
        b.q = (uint8_t)v;
    } else
        return 0;
    if (e->prof != TX_EQ_USER) {
        struct tx_eq u;

        tx_eq_profile(&u, s, TX_EQ_USER);
        if (!tx_eq_flat(&u))
            return -1;
        e->prof = TX_EQ_USER;
    }
    e->b[band] = b;
    return 1;
}

int tx_eq_words(const struct tx_eq *e, uint32_t *w)
{
    int n = 1;

    w[0] = 0x5E000000;
    if (!TX_EQ_BENCHED || !e->on)
        return 1;
    w[0] |= 1;
    for (int i = 0; i < TX_EQ_BANDS; i++) {
        w[n++] = 0x5E010000 | (uint32_t)i << 8 | (uint8_t)e->b[i].gain;
        w[n++] = 0x5E200000 | (uint32_t)i << 16 | e->b[i].hz;
        w[n++] = 0x5E300000 | (uint32_t)i << 16 | e->b[i].q;
    }
    return n;
}

void tx_eq_use(const struct tx_eq *e)
{
    uint32_t w[TX_EQ_WORDS];
    int n = tx_eq_words(e, w);

    /* every word is good by itself: a key-up in the middle sends some old
       and some new bands, all within the DSP's ranges */
    for (int i = 0; i < n; i++)
        tx_eq_word[i] = w[i];
    tx_eq_n = n;
}
