/* PSK31 / PSK63 transmit: see psk_tx.h */
#include "gen_tx.h"
#include "lib.h"
#include "psk_tx.h"
#include "radio.h"
#include "shackbox_psk.h"
#include "tx_guard.h"

static uint8_t sending;

/* the line, kept by the gui task before the start and read by gen_tx's
   poll (main.c's radio loop) at its first poll after it */
static struct {
    uint8_t mode;
    volatile uint8_t bad;               /* the poll: the modulator refused the settings */
    int16_t audio_hz;
    char text[PSK_TX_TEXT];
} l;

/* gen_tx's poll, before anything is fed: the modulator loaded (12 kHz,
   the page's mode and carrier, PSK_TX_LEVEL) with the line and its end,
   then started: fade in, reversals, the queue; then its end once the
   queue is out (carrier tail, fade out). The library is built hard-float:
   the gui task, which has no VFP, never calls it. Settings it refuses
   (checked by psk_tx_send, so not expected) leave nothing to send */
static void start(void)
{
    sbx_psk_tx_stop();                  /* anything left from before: dropped */
    l.bad = sbx_psk_tx_config(l.mode, GEN_TX_RATE, l.audio_hz, PSK_TX_LEVEL) != 0;
    if (l.bad)
        return;
    sbx_psk_tx_send(l.text);
    sbx_psk_tx_send("\n");
    sbx_psk_tx_start();
    sbx_psk_tx_finish();
}

static int audio(int16_t *out, int n)
{
    return l.bad ? 0 : sbx_psk_tx_audio(out, n);
}

static const struct gen_tx_mode psk_mode = {
    .name    = "PSK",
    .kind    = GEN_TX_PSK,
    .src     = TXG_SRC_PSK,
    .carrier = GEN_TX_AUDIO,
    .modes   = 1u << RADIO_USB | 1u << RADIO_LSB,
    .ask_s   = PSK_TX_ASK_S,
    .lead_ms = PSK_TX_LEAD_MS,
    .tail_ms = PSK_TX_TAIL_MS,
    .start   = start,
    .stop    = sbx_psk_tx_stop,
    .audio   = audio,
};

int psk_tx_send(const char *text, int mode, int audio_hz, uint32_t hz, int radio_mode)
{
    int n = text ? (int)strlen(text) : 0, why;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    psk_tx_poll();                      /* the last line over (the page may have been closed) */
    if (n == 0 || n >= PSK_TX_TEXT || (mode != SBX_PSK31 && mode != SBX_PSK63) || audio_hz < 200 ||
        audio_hz > 3000)
        return TXG_LOCKED;
    if (sending)
        return GEN_TX_BUSY;
    why = gen_tx_check(&psk_mode, hz, radio_mode);  /* before arming: a press that cannot send */
    if (why != TXG_OK)                              /* leaves another mode armed (#109 A4) */
        return why;
    if (tx_guard_plan_60m(hz) && (audio_hz < 300 || audio_hz > 2700))
        return TXG_OUT_OF_BAND;         /* 60 m: one thin tone on the filter's slope goes out over the counted
                                           170..2830 Hz (tx_guard.h), however weak */
    why = gen_tx_arm(GEN_TX_PSK);
    if (why != TXG_OK)
        return why;
    /* the audio's carrier where the page has it: LSB puts it below the
       dial, as the receive audio has it there too. The modulator is
       loaded by the mode's start, in gen_tx's poll */
    l.mode = (uint8_t)mode;
    l.audio_hz = (int16_t)audio_hz;
    l.bad = 0;
    memcpy(l.text, text, (unsigned)n + 1);
    why = gen_tx_start(&psk_mode, hz, radio_mode);
    if (why != TXG_OK) {
        gen_tx_disarm(GEN_TX_PSK);
        return why;
    }
    sending = 1;
    return TXG_OK;
}

void psk_tx_poll(void)
{
    if (sending && gen_tx_now() != &psk_mode) {
        sending = 0;
        gen_tx_disarm(GEN_TX_PSK);      /* one OK, one line */
    }
}

void psk_tx_stop(void)
{
    gen_tx_disarm(GEN_TX_PSK);          /* sending: gen_tx lets go at its next poll */
}

int psk_tx_on_air(void)
{
    psk_tx_poll();                      /* over while nobody polled (the page closed): not sending */
    return sending;
}
