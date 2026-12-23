/* Olivia transmit: see olivia_tx.h */
#include "gen_tx.h"
#include "lib.h"
#include "modes.h"
#include "olivia_rx.h"
#include "olivia_tx.h"
#include "radio.h"
#include "shackbox_olivia.h"
#include "tx_guard.h"

/* The line and its settings, kept by the gui task before the start and
 * read by the voc task once keyed (gen_tx_start publishes the mode after) */
static struct {
    uint8_t sending;                    /* started, until gen_tx has let go */
    volatile uint8_t bad;               /* the voc task: the library refused the settings */
    uint8_t tones;
    uint16_t bw;
    int16_t centre;
    char text[OLIVIA_TX_TEXT];
} t;

int olivia_tx_fits(int mode_i, int centre_hz)
{
    int half;

    if (mode_i < 0 || mode_i >= OLIVIA_MODES)
        return -1;
    half = olivia_modes[mode_i].bw_hz / 2;
    return centre_hz - half < OLIVIA_TX_LOW_HZ || centre_hz + half > OLIVIA_TX_HIGH_HZ ? -1 : 0;
}

/* the voc task, once keyed: the transmitter loaded with the line and told
 * to end after it. Anything left from before is dropped first; settings it
 * refuses (checked before, so not expected) end it at once */
static void start(void)
{
    sbx_olivia_tx_stop();
    t.bad = sbx_olivia_tx_config(t.tones, t.bw, OLIVIA_TX_RATE, t.centre, OLIVIA_TX_LEVEL) != 0 ||
            sbx_olivia_tx_send(t.text) <= 0;
    if (t.bad)
        return;
    sbx_olivia_tx_start();
    sbx_olivia_tx_finish();
}

static int freq(int16_t mic, int16_t *out)
{
    int n = 0;

    (void)mic;
    if (!t.bad)
        n = sbx_olivia_tx_freq(out, LINK_TX_PER);
    for (int k = n < 0 ? 0 : n; k < LINK_TX_PER; k++)
        out[k] = 0;                     /* the end: the carrier at the dial's offset 0 */
    return n == LINK_TX_PER;
}

static const struct gen_tx_mode olivia_mode = {
    .name    = "Olivia",
    .kind    = GEN_TX_OLIVIA,
    .src     = TXG_SRC_OLIVIA,
    .carrier = GEN_TX_FREQ,
    .modes   = 1u << RADIO_USB,
    .ask_s   = OLIVIA_TX_ASK_S,
    .start   = start,
    .stop    = sbx_olivia_tx_stop,
    .freq    = freq,
};

int olivia_tx_send(const char *text, int mode_i, int centre_hz, uint32_t hz, int radio_mode)
{
    int n, why;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    olivia_tx_poll();                   /* the last line over (the page may have been closed) */
    if (radio_mode != RADIO_USB)
        return TXG_NO_MODE;
    if (hz >= OLIVIA_TX_HF_TOP)
        return TXG_OUT_OF_BAND;
    n = text ? (int)strlen(text) : 0;
    if (n == 0 || n >= OLIVIA_TX_TEXT || olivia_tx_fits(mode_i, centre_hz))
        return TXG_LOCKED;
    for (int i = 0; i < n; i++)
        if (text[i] < ' ' || text[i] > '~')
            return TXG_LOCKED;
    if (t.sending || gen_tx_now() || radio_tx.on)
        return GEN_TX_BUSY;             /* arming now would stop another mode's transmission */
    why = gen_tx_check(&olivia_mode, hz, radio_mode);   /* the rest of the refusals before arming, which */
    if (why != TXG_OK)                  /* disarms every other mode (#109 A4) */
        return why;
    why = gen_tx_arm(GEN_TX_OLIVIA);
    if (why != TXG_OK)
        return why;
    memcpy(t.text, text, (unsigned)n + 1);
    t.tones = olivia_modes[mode_i].tones;
    t.bw = olivia_modes[mode_i].bw_hz;
    t.centre = (int16_t)centre_hz;
    t.bad = 0;
    why = gen_tx_start(&olivia_mode, hz, radio_mode);
    if (why != TXG_OK) {
        gen_tx_disarm(GEN_TX_OLIVIA);
        return why;
    }
    t.sending = 1;
    return TXG_OK;
}

void olivia_tx_poll(void)
{
    if (t.sending && gen_tx_now() != &olivia_mode) {
        t.sending = 0;
        gen_tx_disarm(GEN_TX_OLIVIA);   /* one OK, one line */
    }
}

void olivia_tx_stop(void)
{
    if (t.sending)
        gen_tx_disarm(GEN_TX_OLIVIA);   /* gen_tx ends it at its next poll */
}

int olivia_tx_on_air(void)
{
    return t.sending;
}

int olivia_tx_refused(void)
{
    return t.bad;
}

int olivia_tx_locked(void)
{
    return gen_tx_locked(GEN_TX_OLIVIA);
}
