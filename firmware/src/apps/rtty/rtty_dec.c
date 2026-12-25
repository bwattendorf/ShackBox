/* RTTY's decoder in its card app: shackbox-modes' (include/shackbox_rtty.h)
 * on the kit's receive audio (rxkit/dig_app.h), as it ran in ShackBox's
 * dig_rx.c. Receive only: rtty_tx.c sends. */
#include "FreeRTOS.h"
#include "task.h"
#include "dig_app.h"
#include "dig_tune.h"
#include "log.h"
#include "shackbox_rtty.h"

#undef LOG_TAG
#define LOG_TAG "rtty"

static struct dig_rtty_cfg asked;

void dig_rx_rtty(const struct dig_rtty_cfg *c)
{
    taskENTER_CRITICAL();
    asked = *c;
    taskEXIT_CRITICAL();
    dig_app_ask();
}

static int rtty_tune(int fresh)
{
    struct dig_rtty_cfg c;
    int bad;

    (void)fresh;
    taskENTER_CRITICAL();
    c = asked;
    taskEXIT_CRITICAL();
    bad = sbx_rtty_rx_init(DIG_RATE, c.baud, c.mark_hz, c.shift_hz, c.reverse) != 0;
    sbx_rtty_rx_set_usos(c.usos);
    if (bad)
        LOGW("RTTY refused: baud %d, mark %d, shift %d", c.baud, c.mark_hz, c.shift_hz);
    return bad;
}

static void rtty_push(const int16_t *x, int n)
{
    sbx_rtty_rx_push(x, n);
}

static void rtty_turn(struct dig_rx_status *s)
{
    char b[64];
    int k;

    while ((k = sbx_rtty_rx_read(b, sizeof b)) > 0)
        dig_app_put(b, k);
    s->signal = sbx_rtty_rx_signal();
}

const struct dig_app dig_app = { DIG_RTTY, rtty_tune, rtty_push, rtty_turn };
