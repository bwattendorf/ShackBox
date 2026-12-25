/* PSK31 and PSK63 in their card app: psk_dec.c on the kit's receive audio
 * (rxkit/dig_app.h), as it ran in ShackBox's dig_rx.c. Receive only:
 * psk_tx.c sends. */
#include "FreeRTOS.h"
#include "task.h"
#include "dig_app.h"
#include "dig_tune.h"
#include "log.h"
#include "psk_dec.h"

#undef LOG_TAG
#define LOG_TAG "psk"

static struct dig_psk_cfg asked, on;     /* asked for; as it was set: what a request changes */
static struct psk_dec psk;              /* the receiver (6 kB) */

void dig_rx_psk(const struct dig_psk_cfg *c)
{
    taskENTER_CRITICAL();
    asked = *c;
    taskEXIT_CRITICAL();
    dig_app_ask();
}

/* afresh for a new mode or tuning, else only the AFC and squelch set */
static int psk_tune(int fresh)
{
    struct dig_psk_cfg c;

    taskENTER_CRITICAL();
    c = asked;
    taskEXIT_CRITICAL();
    if (fresh || c.mode != on.mode || c.tune != on.tune) {
        if (psk_dec_init(&psk, DIG_RATE, c.mode, c.hz)) {
            LOGW("PSK refused: mode %d, %d Hz", c.mode, c.hz);
            return 1;
        }
    }
    psk_dec_set_afc(&psk, c.afc);
    psk_dec_set_squelch(&psk, c.squelch);
    on = c;
    return 0;
}

static void psk_text(int c, void *ctx)
{
    char t = (char)c;

    (void)ctx;
    dig_app_put(&t, 1);
}

static void psk_push(const int16_t *x, int n)
{
    psk_dec_push(&psk, x, n, psk_text, 0);
}

static void psk_turn(struct dig_rx_status *s)
{
    psk_dec_recentre(&psk);             /* the AFC's range follows a drift */
    s->signal = psk.open;
    s->psk_quality = psk_dec_quality(&psk);
    s->psk_centihz = psk_dec_freq_centihz(&psk);
    s->psk_imd = psk_dec_imd(&psk, &s->psk_imd10);
}

const struct dig_app dig_app = { DIG_PSK, psk_tune, psk_push, psk_turn };
