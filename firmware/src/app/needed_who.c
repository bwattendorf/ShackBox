/* See needed_who.h. */
#include "needed_who.h"

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "dxcc.h"
#include "needed.h"
#include "stn_card.h"

#define AGAIN_MS 500
#define WAS_MASK ((2u << SBX_NA_WAS_5BAND) - (1u << SBX_NA_WAS_MIXED))

static int waiting;
static TickType_t asked_at;

static int us_state_of(uint16_t dxcc) { return dxcc == DXCC_USA || dxcc == 6 || dxcc == 110; }

void needed_who(struct needed_extra *x, const char *call, char st[3])
{
    struct dxcc_info d;
    struct stn_info i;
    struct stn_q q;

    st[0] = 0;
    if (!call || strchr(call, '/') || !needed_is_indexed() || !dxcc_of(call, x->grid, &d))
        return;
    if (d.sure && !(us_state_of(d.dxcc) && needed_awards_mask() & WAS_MASK))
        return;                         /* nothing a record could add */
    memset(&q, 0, sizeof q);
    memcpy(q.call, call, strlen(call) + 1);     /* (dxcc_of took it: 15 at most) */
    if (!stn_ask(&q, STN_ASK_LIST, &i)) {
        waiting = 1;
        asked_at = xTaskGetTickCount();
    }
    if (x->grid && x->grid[0] && i.has_pos && i.pos_from.src == STN_S_ONLINE && memcmp(i.grid, x->grid, 4))
        return;                         /* not at home now */
    if (!d.sure && i.dxcc && !x->dxcc)
        d.dxcc = x->dxcc = i.dxcc;
    if (i.place_from.src == STN_S_ONLINE && us_state_of(d.dxcc) && (d.sure || x->dxcc) && i.state[0] >= 'A' &&
        i.state[0] <= 'Z' && i.state[1] >= 'A' && i.state[1] <= 'Z' && !i.state[2]) {
        memcpy(st, i.state, 3);
        x->state = st;
        x->state_sure = 1;
    }
}

int needed_who_due(void)
{
    if (!waiting || xTaskGetTickCount() - asked_at < pdMS_TO_TICKS(AGAIN_MS))
        return 0;
    waiting = 0;
    return 1;
}
