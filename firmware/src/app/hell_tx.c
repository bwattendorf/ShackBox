/* FSK Hell transmit: see hell_tx.h */
#include "gen_tx.h"
#include "hell_rx.h"
#include "hell_tx.h"
#include "lib.h"
#include "modes.h"
#include "radio.h"
#include "shackbox_fmhell.h"
#include "tx_guard.h"

/* The line and its pair, kept by the gui task before the start and read
 * by the voc task once keyed (gen_tx_start publishes the mode after) */
static struct {
    uint8_t sending;                    /* started, until gen_tx has let go */
    uint8_t lsb, ink_low;
    int16_t centre;
    char text[HELL_TX_TEXT];
} t;

int hell_tx_pair(int mode, int tone_hz, int *centre_hz, int *ink_low)
{
    int blank;

    if (mode == HELL_FSK)
        blank = tone_hz + HELL_FSK_SHIFT;
    else if (mode == HELL_FSKR)
        blank = tone_hz - HELL_FSK_SHIFT;
    else
        return -1;                      /* Feld Hell: on-off keyed, AUDIO only */
    if (tone_hz < HELL_TX_LOW_HZ || tone_hz > HELL_TX_HIGH_HZ || blank < HELL_TX_LOW_HZ || blank > HELL_TX_HIGH_HZ)
        return -1;
    *centre_hz = (tone_hz + blank) / 2;
    *ink_low = mode == HELL_FSK;
    return 0;
}

/* the voc task, once keyed: the modulator loaded and started. Anything
 * left from a line that never went out is dropped first; settings it
 * refuses (checked before, so not expected) leave it empty, and an empty
 * modulator ends at once */
static void start(void)
{
    sbx_fmhell_tx_stop();
    if (sbx_fmhell_tx_config(HELL_FSK_SHIFT, t.centre) || sbx_fmhell_tx_polarity(t.ink_low))
        return;
    sbx_fmhell_tx_send(t.text);
    sbx_fmhell_tx_start();
}

static int freq(int16_t mic, int16_t *out)
{
    int r = sbx_fmhell_tx_sample(mic, out);

    if (t.lsb)                          /* LSB: below the dial */
        for (int k = 0; k < LINK_TX_PER; k++)
            out[k] = out[k] == INT16_MIN ? INT16_MAX : (int16_t)-out[k];
    return r;
}

static const struct gen_tx_mode hell_mode = {
    .name    = "FSK Hell",
    .kind    = GEN_TX_FSKHELL,
    .src     = TXG_SRC_HELL,
    .carrier = GEN_TX_FREQ,
    .modes   = 1u << RADIO_USB | 1u << RADIO_LSB,
    .ask_s   = HELL_TX_ASK_S,
    .start   = start,
    .stop    = sbx_fmhell_tx_stop,
    .freq    = freq,
};

int hell_tx_send(const char *text, int mode, int tone_hz, uint32_t hz, int radio_mode)
{
    int n, why, centre, ink_low;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    hell_tx_poll();                     /* the last line over (the page may have been closed) */
    if (radio_mode != RADIO_USB && radio_mode != RADIO_LSB)
        return TXG_NO_MODE;
    if (hz >= HELL_TX_HF_TOP)
        return TXG_OUT_OF_BAND;
    n = text ? (int)strlen(text) : 0;
    if (n == 0 || n >= HELL_TX_TEXT || hell_tx_pair(mode, tone_hz, &centre, &ink_low))
        return TXG_LOCKED;
    if (t.sending || gen_tx_now() || radio_tx.on)
        return GEN_TX_BUSY;             /* arming now would stop another mode's transmission */
    why = gen_tx_check(&hell_mode, hz, radio_mode);   /* the rest of the refusals before arming, which */
    if (why != TXG_OK)                  /* disarms every other mode (#109 A4) */
        return why;
    why = gen_tx_arm(GEN_TX_FSKHELL);
    if (why != TXG_OK)
        return why;
    memcpy(t.text, text, (unsigned)n + 1);
    t.centre = (int16_t)centre;
    t.ink_low = (uint8_t)ink_low;
    t.lsb = radio_mode == RADIO_LSB;
    why = gen_tx_start(&hell_mode, hz, radio_mode);
    if (why != TXG_OK) {
        gen_tx_disarm(GEN_TX_FSKHELL);
        return why;
    }
    t.sending = 1;
    return TXG_OK;
}

void hell_tx_poll(void)
{
    if (t.sending && gen_tx_now() != &hell_mode) {
        t.sending = 0;
        gen_tx_disarm(GEN_TX_FSKHELL);  /* one OK, one line */
    }
}

void hell_tx_stop(void)
{
    if (t.sending)
        gen_tx_disarm(GEN_TX_FSKHELL);  /* gen_tx ends it at its next poll */
}

int hell_tx_on_air(void)
{
    return t.sending;
}

int hell_tx_locked(void)
{
    return gen_tx_locked(GEN_TX_FSKHELL);
}
