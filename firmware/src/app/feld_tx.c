/* Feld Hell transmit: see feld_tx.h */
#include "gen_tx.h"
#include "lib.h"
#include "feld_tx.h"
#include "radio.h"
#include "shackbox_hell.h"
#include "tx_guard.h"

#define PIECE 64                        /* 12 kHz samples a pull from the library at most */

static uint8_t sending;

/* the line, kept by the gui task before the start and read by gen_tx's
   poll (main.c's radio loop) at its first poll after it (as psk_tx.c's) */
static struct {
    volatile uint8_t bad;               /* the poll: the transmitter refused the settings or the text */
    int16_t tone_hz;
    char text[FELD_TX_TEXT];
} l;

/* gen_tx's poll, before anything is fed: the transmitter loaded with the
   page's tone and the line, then started (the queue sent, then it ends).
   The library is built hard-float: the gui task, which has no VFP, never
   calls it. Settings or text it refuses (checked by feld_tx_send, so not
   expected) leave nothing to send */
static void start(void)
{
    int n = (int)strlen(l.text);

    sbx_hell_tx_stop();                 /* anything left from a line that never went out */
    l.bad = sbx_hell_tx_config(l.tone_hz) != 0 || sbx_hell_tx_send(l.text) != n;
    if (l.bad) {
        sbx_hell_tx_stop();
        return;
    }
    sbx_hell_tx_start();
}

/* @n samples at 12 kHz: the library's 24 kHz in pairs, averaged, at our
 * level; fewer than @n only at its end (the radio task, gen_tx_poll) */
static int audio(int16_t *out, int n)
{
    int16_t b[2 * PIECE];
    int done = 0;

    if (l.bad)
        return 0;                       /* nothing loaded: the end at once */
    while (done < n) {
        int want = n - done > PIECE ? PIECE : n - done, got = sbx_hell_tx_audio(b, 2 * want), k;

        if (got < 0)
            got = 0;
        for (k = 0; k < got / 2; k++) {
            int32_t v = ((int32_t)b[2 * k] + b[2 * k + 1]) * FELD_TX_LEVEL / (2 * FELD_TX_LIB_PEAK);

            out[done + k] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
        done += k;
        if (got < 2 * want)
            break;                      /* the end (an odd last sample dropped: silence) */
    }
    return done;
}

static const struct gen_tx_mode feld_mode = {
    .name    = "Feld Hell",
    .kind    = GEN_TX_FELD,
    .src     = TXG_SRC_FELD,
    .carrier = GEN_TX_AUDIO,
    .modes   = 1u << RADIO_USB | 1u << RADIO_LSB,
    .ask_s   = FELD_TX_ASK_S,
    .lead_ms = FELD_TX_LEAD_MS,
    .tail_ms = FELD_TX_TAIL_MS,
    .start   = start,
    .stop    = sbx_hell_tx_stop,
    .audio   = audio,
};

int feld_tx_send(const char *text, int tone_hz, uint32_t hz, int radio_mode)
{
    int n = text ? (int)strlen(text) : 0, why;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    feld_tx_poll();                     /* the last line over (the page may have been closed) */
    if (n == 0 || n >= FELD_TX_TEXT || tone_hz < FELD_TX_TONE_MIN || tone_hz > FELD_TX_TONE_MAX)
        return TXG_LOCKED;
    if (sending || gen_tx_now() || radio_tx.on)
        return GEN_TX_BUSY;             /* arming now would stop another mode's transmission */
    why = gen_tx_check(&feld_mode, hz, radio_mode);   /* the rest of the refusals before arming, which */
    if (why != TXG_OK)                  /* disarms every other mode (#109 A4) */
        return why;
    why = gen_tx_arm(GEN_TX_FELD);
    if (why != TXG_OK)
        return why;
    /* the transmitter is loaded by the mode's start, in gen_tx's poll */
    l.tone_hz = (int16_t)tone_hz;
    l.bad = 0;
    memcpy(l.text, text, (unsigned)n + 1);
    why = gen_tx_start(&feld_mode, hz, radio_mode);
    if (why != TXG_OK) {
        gen_tx_disarm(GEN_TX_FELD);
        return why;
    }
    sending = 1;
    return TXG_OK;
}

void feld_tx_poll(void)
{
    if (sending && gen_tx_now() != &feld_mode) {
        sending = 0;
        gen_tx_disarm(GEN_TX_FELD);     /* one OK, one line */
    }
}

void feld_tx_stop(void)
{
    gen_tx_disarm(GEN_TX_FELD);         /* sending: gen_tx lets go at its next poll */
}

int feld_tx_on_air(void)
{
    return sending;
}

int feld_tx_locked(void)
{
    return gen_tx_locked(GEN_TX_FELD);
}
