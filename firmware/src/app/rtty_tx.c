/* RTTY transmit: see rtty_tx.h */
#include "gen_tx.h"
#include "lib.h"
#include "modes.h"
#include "radio.h"
#include "rtty_tx.h"
#include "shackbox_rtty.h"
#include "tx_guard.h"

/* The line and the page's settings, kept by the gui task before the
 * start and read by the voc task once keyed (gen_tx_start publishes the
 * mode after them) */
static struct {
    uint8_t sending;                    /* started, until gen_tx has let go */
    uint8_t lsb;                        /* the frequencies negated */
    uint8_t baud, reverse;
    int16_t mark, shift;
    char text[RTTY_TX_TEXT];
} t;

/* the voc task, once keyed: the library loaded and started. Anything left
 * from a line that never went out is dropped first; settings it refuses
 * (checked before, so not expected) leave it empty, and an empty
 * transmitter ends at once */
static void start(void)
{
    sbx_rtty_tx_stop();
    if (sbx_rtty_tx_config(t.baud, t.mark, t.shift, t.reverse))
        return;
    sbx_rtty_tx_send(t.text);
    sbx_rtty_tx_send("\r\n");          /* the receiver's line ended */
    sbx_rtty_tx_start();
}

static int freq(int16_t mic, int16_t *out)
{
    int r = sbx_rtty_tx_sample(mic, out);

    if (t.lsb)                          /* LSB: below the dial */
        for (int k = 0; k < LINK_TX_PER; k++)
            out[k] = out[k] == INT16_MIN ? INT16_MAX : (int16_t)-out[k];
    return r;
}

static const struct gen_tx_mode rtty_mode = {
    .name    = "RTTY",
    .kind    = GEN_TX_RTTY,
    .src     = TXG_SRC_RTTY,
    .carrier = GEN_TX_FREQ,
    .modes   = 1u << RADIO_USB | 1u << RADIO_LSB,
    .ask_s   = RTTY_TX_ASK_S,
    .start   = start,
    .stop    = sbx_rtty_tx_stop,
    .freq    = freq,
};

int rtty_tx_send(const char *text, int baud, int mark, int shift, int reverse, uint32_t hz, int mode)
{
    int n, why;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    rtty_tx_poll();                     /* the last line over (the page may have been closed) */
    if (mode != RADIO_USB && mode != RADIO_LSB)
        return TXG_NO_MODE;             /* = !rtty_tx_mode_ok(mode), the page's check */
    if (hz >= RTTY_TX_HF_TOP)
        return TXG_OUT_OF_BAND;
    n = text ? (int)strlen(text) : 0;
    /* the library's own limits (sbx_rtty_tx_config), checked here: the
       voc task loads it */
    if (n == 0 || n >= RTTY_TX_TEXT || baud < 0 || baud > 3 || mark < 0 || mark > 3900 || shift < 20 ||
        shift > 1000)
        return TXG_LOCKED;
    if (t.sending || gen_tx_now() || radio_tx.on)
        return GEN_TX_BUSY;             /* arming now would stop another mode's transmission */
    why = gen_tx_check(&rtty_mode, hz, mode);   /* the rest of the refusals before arming, which */
    if (why != TXG_OK)                  /* disarms every other mode (#109 A4) */
        return why;
    why = gen_tx_arm(GEN_TX_RTTY);
    if (why != TXG_OK)
        return why;
    memcpy(t.text, text, (unsigned)n + 1);
    t.baud = (uint8_t)baud;
    t.mark = (int16_t)mark;
    t.shift = (int16_t)shift;
    t.reverse = reverse != 0;
    t.lsb = mode == RADIO_LSB;
    why = gen_tx_start(&rtty_mode, hz, mode);
    if (why != TXG_OK) {
        gen_tx_disarm(GEN_TX_RTTY);
        return why;
    }
    t.sending = 1;
    return TXG_OK;
}

void rtty_tx_poll(void)
{
    if (t.sending && gen_tx_now() != &rtty_mode) {
        t.sending = 0;
        gen_tx_disarm(GEN_TX_RTTY);     /* one OK, one line */
    }
}

void rtty_tx_stop(void)
{
    if (t.sending)
        gen_tx_disarm(GEN_TX_RTTY);     /* gen_tx ends it at its next poll */
}

int rtty_tx_on_air(void)
{
    return t.sending;
}

int rtty_tx_locked(void)
{
    return gen_tx_locked(GEN_TX_RTTY);
}

int rtty_tx_mode_ok(int mode)
{
    return mode == RADIO_USB || mode == RADIO_LSB;
}
