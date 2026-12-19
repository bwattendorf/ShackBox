/* gen_tx's refusals on the screen, in the language loaded (ui/lang.h):
 * the gui task's, for the pages whose modes are on gen_tx. gen_tx.h's own
 * reasons (GEN_TX_NOT_ARMED ...) from the screen's words, tx_guard's in
 * English as tx_guard_why_text gives them. */
#ifndef GEN_TX_TEXT_H
#define GEN_TX_TEXT_H

#include "gen_tx.h"
#include "lang.h"
#include "tx_guard.h"

/* the screen's word for @why, 0 none of gen_tx's own */
static inline unsigned gen_tx_why_id(int why)
{
    switch (why) {
    case GEN_TX_NOT_ARMED: return STR_GEN_TX_WHY_NOT_ARMED;
    case GEN_TX_NOT_READY: return STR_GEN_TX_WHY_NOT_READY;
    case GEN_TX_BUSY: return STR_GEN_TX_WHY_BUSY;
    case GEN_TX_NO_SOUND: return STR_GEN_TX_WHY_NO_SOUND;
    case TXG_LOCKED: return STR_GEN_TX_WHY_LOCKED;
    case TXG_TX_OFF: return STR_GEN_TX_WHY_TX_OFF;
    default: return 0;
    }
}

static inline const char *gen_tx_why_tr(int why)
{
    unsigned id = gen_tx_why_id(why);

    return id ? tr_id(id) : gen_tx_why_text(why);
}

#endif
