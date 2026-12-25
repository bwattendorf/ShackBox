/* NAVTEX's decoder in its card app: shackbox-modes' (include/
 * shackbox_navtex.h) on the kit's receive audio (rxkit/dig_app.h). As it
 * ran in ShackBox's dig_rx.c, but its state (about 12 kB) is the app's
 * own memory and not the heap's. Receive only. */
#include "FreeRTOS.h"
#include "task.h"
#include "dig_app.h"
#include "dig_tune.h"
#include "kit_radio.h"
#include "log.h"
#include "navtex_rx.h"
#include "shackbox_navtex.h"

#undef LOG_TAG
#define LOG_TAG "navtex"

#define WORK_BYTES (32 * 1024)          /* sbx_navtex_work_size: about 12 kB */

static uint8_t work[WORK_BYTES] __attribute__((aligned(8)));
static int lent;                        /* the library has it */
static int want_center, center;         /* audio Hz between the tones: asked, and the decoder's */
static char msg_text[SBX_NAVTEX_TEXT_MAX];  /* a message's text, taken from the decoder */

void dig_rx_navtex(int center_hz)
{
    taskENTER_CRITICAL();
    want_center = center_hz;
    taskEXIT_CRITICAL();
    dig_app_ask();
}

/* a change of the centre keeps the decoder's list of messages heard (repeats) */
static int navtex_tune(int fresh)
{
    int r;

    if (!lent) {
        r = sbx_navtex_work_init(work, sizeof work);
        if (r) {
            LOGE("the decoder refused its memory (%d; it wants %lu bytes of %u)", r,
                 (unsigned long)sbx_navtex_work_size(), (unsigned)sizeof work);
            return -1;
        }
        lent = 1;
    }
    taskENTER_CRITICAL();
    center = want_center;
    taskEXIT_CRITICAL();
    r = fresh ? sbx_navtex_rx_init(DIG_RATE, center) : sbx_navtex_rx_retune(center);
    if (r)
        LOGW("NAVTEX refused: centre %d Hz", center);
    return r;
}

static void navtex_push(const int16_t *x, int n)
{
    sbx_navtex_rx_push(x, n);
}

/* its text, its finished messages, its state */
static void navtex_turn(struct dig_rx_status *s)
{
    struct sbx_navtex_msg m;
    struct kit_rx rx;
    char b[64];
    int k;

    while ((k = sbx_navtex_rx_read(b, sizeof b)) > 0)
        dig_app_put(b, k);
    kit_rx_get(KIT_RX_MAIN, &rx);
    while (sbx_navtex_msg_take(&m, msg_text, sizeof msg_text))
        navtex_rx_heard(&m, msg_text, rx.mode == KIT_LSB ? rx.hz - (uint32_t)center : rx.hz + (uint32_t)center);
    s->navtex = sbx_navtex_rx_state();
    s->signal = s->navtex & SBX_NAVTEX_PHASED;
    s->afc = sbx_navtex_rx_afc();
    sbx_navtex_rx_counts(&s->counts);
}

const struct dig_app dig_app = { DIG_NAVTEX, navtex_tune, navtex_push, navtex_turn };
