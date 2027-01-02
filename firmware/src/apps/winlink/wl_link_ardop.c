/* ARDOP as the WINLINK page's modem: see wl_link.h. Every frame is keyed by
 * ardop.c's session through ardop_tx.c, with their locks and limits; this
 * file only passes calls on. */
#include "ardop.h"
#include "ardop_tx.h"
#include "dig_cfg2.h"
#include "gen_tx_text.h"
#include "lang.h"
#include "lib.h"
#include "tx_guard.h"
#include "wl_link.h"

_Static_assert((int)WL_LINK_WAIT == ARDOP_LINK_WAIT && (int)WL_LINK_UP == ARDOP_LINK_UP &&
               (int)WL_LINK_ENDED == ARDOP_LINK_ENDED, "the same three states");

/* the bandwidth chosen on the ARDOP page (saved; 500 Hz as it comes) */
static int bandwidth(void)
{
    struct dig_cfg2 c;

    dig_cfg2_load(&c);
    return c.ardop.bw;
}

static int connect(const char *gw)
{
    int why = ardop_connect(gw, bandwidth());   /* the operator's touch: every ARDOP lock */

    return why == TXG_OK ? 0 : why;
}

static const char *refused(int why)
{
    if (why == TXG_LOCKED && ardop_locked())
        return tr(STR_ARDOP_LOCKED);
    if (why == TXG_LOCKED || why == GEN_TX_BUSY || why == GEN_TX_NOT_READY)
        return tr(STR_ARDOP_NOT_NOW);
    return gen_tx_why_tr(why);
}

static void setup(char *out, int size)
{
    format(out, size, "%d Hz", bandwidth());
}

static const char *waiting(void)
{
    struct ardop_status s;

    ardop_status(&s);
    return s.wait == ARDOP_WAIT_BUSY ? tr(STR_ARDOP_ST_IN_USE)
           : s.wait == ARDOP_WAIT_LISTEN ? tr(STR_ARDOP_ST_LISTEN) : 0;
}

static int may_anyway(void)
{
    struct ardop_status s;

    ardop_status(&s);
    return s.may_anyway;
}

static int anyway(void)
{
    int why = ardop_call_anyway();      /* the operator's touch again */

    return why == TXG_OK ? 0 : why;
}

static int speed(void)
{
    struct ardop_status s;

    ardop_status(&s);
    return s.speed;
}

static void why(char *out, int size)
{
    struct ardop_status s;
    const char *t = "no connection";

    ardop_status(&s);
    if (s.why != TXG_OK) {              /* ours: a frame refused, or the hour's limit */
        format(out, size, "not sent: %s", gen_tx_why_text(s.why));
        return;
    }
    switch (s.end) {
    case ARDOP_END_NO_ANSWER:
        t = "no answer";
        break;
    case ARDOP_END_BUSY:
        t = "the gateway is busy";
        break;
    case ARDOP_END_BANDWIDTH:
        t = "the gateway refused the bandwidth";
        break;
    case ARDOP_END_DISC:
        t = "disconnected";
        break;
    case ARDOP_END_TIMED_OUT:
        t = "nothing heard for 2 minutes";
        break;
    case ARDOP_END_CHANNEL:
        t = "not called, the frequency is in use";
        break;
    case ARDOP_END_TX:
        t = "stopped";
        break;
    }
    format(out, size, "%s", t);
}

const struct wl_link wl_modem = {
    .name = "ARDOP",
    .open = ardop_open,
    .close = ardop_close,
    .connect = connect,
    .refused = refused,
    .disconnect = ardop_disconnect,
    .setup = setup,
    .waiting = waiting,
    .may_anyway = may_anyway,
    .anyway = anyway,
    .attach = ardop_data_attach,
    .detach = ardop_data_detach,
    .read = ardop_data_read,
    .write = ardop_data_write,
    .state = ardop_data_link,
    .speed = speed,
    .why = why,
};
