/* ARDOP transmit: see ardop_tx.h */
#include "ardop_tx.h"
#include "gen_tx.h"
#include "lib.h"
#include "radio.h"
#include "shackbox_ardop.h"
#include "tx_guard.h"

static struct {
    uint8_t sending;                    /* a frame with gen_tx, until it has let go */
    volatile uint8_t stop_req;          /* ardop_tx_stop: the session ended at the next poll */
    int frames;                         /* sbx_ardop_rx_frames as last seen */
    int why;                            /* the last refusal */
} a;

static void start(void)
{
}

static void stop(void)
{
}

static const struct gen_tx_mode ardop_mode = {
    .name    = "ARDOP",
    .kind    = GEN_TX_ARDOP,
    .src     = TXG_SRC_ARDOP,
    .carrier = GEN_TX_AUDIO,
    .modes   = 1u << RADIO_USB | 1u << RADIO_LSB,
    .ask_s   = ARDOP_TX_ASK_S,
    .lead_ms = ARDOP_TX_LEAD_MS,
    .tail_ms = ARDOP_TX_TAIL_MS,
    .start   = start,
    .stop    = stop,
    .audio   = sbx_ardop_tx_audio,
};

int ardop_tx_arm(void)
{
    int why;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    why = gen_tx_arm(GEN_TX_ARDOP);
    if (why == TXG_OK) {
        a.why = TXG_OK;
        a.stop_req = 0;
    }
    return why;
}

/* the session's transmit over: its frame dropped, no more keyed */
static void give_up(uint32_t now_ms, int why)
{
    a.why = why;
    sbx_ardop_tx_done(now_ms);
    sbx_ardop_abort();
    gen_tx_disarm(GEN_TX_ARDOP);
}

void ardop_tx_poll(uint32_t now_ms)
{
    int n = sbx_ardop_rx_frames(), why;

    if (n != a.frames) {                /* the far station heard: its tries start again */
        a.frames = n;
        tx_guard_auto_reply(TXG_SRC_ARDOP);
    }
    if (a.sending) {
        if (gen_tx_now() == &ardop_mode)
            return;                     /* on the air (ardop_tx_stop disarmed it: gen_tx ends it) */
        a.sending = 0;
        if (gen_tx_result() == GEN_TX_DONE && gen_tx_armed(GEN_TX_ARDOP))
            sbx_ardop_tx_done(now_ms);  /* out and unkeyed: listening again */
        else {                          /* refused, cut, or stopped (the operator's: no refusal) */
            give_up(now_ms, a.stop_req ? TXG_OK : TXG_LOCKED);
            a.stop_req = 0;
        }
        return;
    }
    if (a.stop_req) {                   /* the operator's stop: the session over, said once */
        a.stop_req = 0;
        give_up(now_ms, TXG_OK);
        return;
    }
    if (!gen_tx_armed(GEN_TX_ARDOP) || gen_tx_now() || radio_tx.on)
        return;                         /* not armed, or the transmitter someone else's */
    if (sbx_ardop_tx_poll(now_ms) != 1)
        return;
    why = gen_tx_start(&ardop_mode, radio.hz, radio.mode);
    if (why != TXG_OK) {
        give_up(now_ms, why);
        return;
    }
    a.sending = 1;
}

void ardop_tx_stop(void)
{
    gen_tx_disarm(GEN_TX_ARDOP);
    a.stop_req = 1;
}

int ardop_tx_on_air(void)
{
    return a.sending;
}

int ardop_tx_why(void)
{
    return a.why;
}

int ardop_tx_locked(void)
{
    return gen_tx_locked(GEN_TX_ARDOP);
}
