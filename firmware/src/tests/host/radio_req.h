/* drivers/radio.c's requests, word for word (tools/test_tx_paths.py holds
 * the two together; the barrier alone is left out), for the tests of what
 * asks them: radio.c itself is the radio's hardware. The test has radio,
 * radio_can_tune and radio_mode_ok. */
#ifndef RADIO_REQ_H
#define RADIO_REQ_H

volatile uint32_t radio_want_hz;
volatile int radio_want_mode = -1;
volatile unsigned radio_want_seq;
static volatile unsigned want_done, named_seq, hz_seq;
volatile int radio_want_filter = -1, radio_filter_before = -1;
volatile int radio_cp_hand;             /* a code plug channel changed by hand (radio.h) */

static uint32_t pins_irq_off(void) { return 0; }
static void pins_irq_restore(uint32_t irq) { (void)irq; }

void radio_request(uint32_t hz, int mode)
{
    uint32_t irq = pins_irq_off();      /* one step: two tasks' requests never mixed, nor one read half made */

    if (radio_want_filter >= 0) {       /* asked before: for where the radio was, not for where it goes */
        radio_filter_before = radio_want_filter;
        radio_want_filter = -1;
    }
    radio_want_hz = hz;
    radio_want_mode = mode;
    radio_want_seq++;
    hz_seq = radio_want_seq;
    pins_irq_restore(irq);
}

int radio_request_mode(int mode, int f)
{
    uint32_t irq = pins_irq_off(), hz = radio_want_hz ? radio_want_hz : radio.hz;
    unsigned from = hz_seq;
    int ok = hz && radio_mode_ok(mode, hz);

    if (ok) {
        radio_request(hz, mode);
        named_seq = radio_want_seq;
        hz_seq = from;                  /* still that one's frequency: not possible there, not asked again */
        if (f >= 0) {
            radio_want_filter = f;      /* radio_poll(): after the mode */
            radio_cp_hand = 1;          /* on a code plug channel: its own until the next pick */
        }
    }
    pins_irq_restore(irq);
    return ok;
}

int radio_request_hz(uint32_t hz)
{
    uint32_t irq = pins_irq_off();
    int named = radio_want_seq != want_done && named_seq == radio_want_seq;
    int ok = radio_can_tune(hz) && radio_mode_ok(named ? radio_want_mode : radio.mode, hz);

    if (ok) {
        radio_request(hz, named ? radio_want_mode : -1);
        if (named)
            named_seq = radio_want_seq;
    }
    pins_irq_restore(irq);
    return ok;
}

/* radio_poll()'s turn: the last request taken, the radio there */
__attribute__((unused)) static void req_turn(void)
{
    if (want_done == radio_want_seq)
        return;
    want_done = radio_want_seq;
    radio.hz = radio_want_hz;
    if (radio_want_mode >= 0)
        radio.mode = radio_want_mode;
}

#endif
