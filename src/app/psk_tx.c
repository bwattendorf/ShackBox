/* PSK31 / PSK63 transmit: see psk_tx.h */
#include "gen_tx.h"
#include "lib.h"
#include "psk_tx.h"
#include "radio.h"
#include "shackbox_psk.h"
#include "tx_guard.h"

static uint8_t sending;

/* the modulator's start: fade in, reversals, the queue; then its end
   once the queue is out (carrier tail, fade out) */
static void start(void)
{
    sbx_psk_tx_start();
    sbx_psk_tx_finish();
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
    .audio   = sbx_psk_tx_audio,
};

int psk_tx_send(const char *text, int mode, int audio_hz, uint32_t hz, int radio_mode)
{
    int n = text ? (int)strlen(text) : 0, why;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    if (n == 0 || n >= PSK_TX_TEXT || sending || (mode != SBX_PSK31 && mode != SBX_PSK63) ||
        audio_hz < 200 || audio_hz > 3000)
        return TXG_LOCKED;
    why = gen_tx_arm(GEN_TX_PSK);
    if (why != TXG_OK)
        return why;
    /* the audio's carrier where the page has it: LSB puts it below the
       dial, as the receive audio has it there too */
    if (sbx_psk_tx_config(mode, GEN_TX_RATE, audio_hz, PSK_TX_LEVEL)) {
        gen_tx_disarm(GEN_TX_PSK);
        return TXG_LOCKED;
    }
    sbx_psk_tx_send(text);
    sbx_psk_tx_send("\n");
    why = gen_tx_start(&psk_mode, hz, radio_mode);
    if (why != TXG_OK) {
        sbx_psk_tx_stop();              /* the queue dropped */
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
    return sending;
}
