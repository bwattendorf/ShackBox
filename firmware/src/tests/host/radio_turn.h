/* Parts of drivers/radio.c radio_poll(), word for word
 * (tools/test_tx_paths.py holds the two together), for test_cp_tune.c's
 * radio_turn(). With radio_req.h; the test has mode_filter, filter_can and
 * filter_now. */
#ifndef RADIO_TURN_H
#define RADIO_TURN_H

static void request_refused(unsigned done)
{
    uint32_t irq = pins_irq_off();      /* no task's request between the look and the values */

    if (radio_want_seq == done) {
        radio_want_hz = radio.hz;       /* not possible: back to what it is */
        radio_want_mode = radio.mode;
    } else if ((int)(done - hz_seq) >= 0) {
        radio_want_hz = radio.hz;       /* a mode asked meanwhile, for where this one went: for where it is */
    }                                   /* else one asked meanwhile: that one next */
    pins_irq_restore(irq);
}

static void filter_take(unsigned done)
{
    uint32_t irq = pins_irq_off();
    int mode = radio.mode, f = -1;

    if (radio_want_seq == done) {
        f = radio_want_filter >= 0 ? radio_want_filter : radio_filter_before;
        radio_want_filter = radio_filter_before = -1;
        if (f >= 0 && filter_can(mode, f))
            mode_filter[mode] = (uint8_t)(f + 1);
        else
            f = -1;
    }
    pins_irq_restore(irq);
    if (f >= 0)
        filter_now(mode, f);
}

static int hand_take(void)
{
    uint32_t irq = pins_irq_off();
    int now = radio_cp_hand && radio_want_seq == want_done && radio_want_filter < 0 && radio_filter_before < 0;

    if (now)
        radio_cp_hand = 0;
    pins_irq_restore(irq);
    return now;
}

#endif
