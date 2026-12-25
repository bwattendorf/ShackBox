/* The station page and the page under it: see stn_guard.h */
#include "dials.h"
#include "gen_tx.h"
#include "keys.h"
#include "radio.h"
#include "stn_guard.h"
#include "stn_ui.h"

static int (*also)(void);
static uint32_t taken;                  /* the keys pressed on the station page, not yet let go */
_Static_assert(KEY_COUNT <= 32, "a bit a key");

void stn_sending_also(int (*fn)(void))
{
    also = fn;
}

int stn_sending(void)
{
    if (radio_tx.on || radio_want_tx > 0 || gen_tx_now())
        return 1;
    for (int k = 0; k < GEN_TX_KINDS; k++)
        if (gen_tx_armed(k))
            return 1;
    return also && also();
}

int stn_ui_input(const struct input_event *e)
{
    uint32_t bit = e->type == INPUT_KEY && e->id < KEY_COUNT ? 1u << e->id : 0;
    int busy;

    if (bit && !e->value) {             /* let go: whose it was when it was pressed */
        if (!(taken & bit))
            return 0;
        taken &= ~bit;
        return 1;
    }
    if (!stn_ui_is_open())
        return 0;
    if ((e->type == INPUT_DIAL && e->id == DIAL_AF) || (e->type == INPUT_KEY && e->id == KEY_AF_PUSH))
        return 0;                       /* the volume: the radio's, on every page */
    if (e->type == INPUT_KEY && e->id == KEY_EXIT) {
        busy = stn_sending();
        stn_ui_close();
        taken |= busy ? 0 : bit;
        return !busy;
    }
    taken |= bit;
    return 1;
}
