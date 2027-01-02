/* dv_send.c as the radio starts it: with its switches at 1 both are open
 * and nothing has to be called first (it was dv_send_init, which nothing
 * called: in rc.1 and rc.2 both stayed locked). Transmit OFF still refuses. */
#include <string.h>
#include "host.h"
#include "radio.h"
#include "tx_guard.h"
#include "call_log.h"
#include "settings.h"

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1, radio_tx_hold, radio_tx_end, radio_tx_digital;
volatile uint32_t radio_want_hz;
int remote_local(void) { return 1; }
void settings_get(struct settings *s) { memset(s, 0, sizeof *s); }
uint32_t call_log_seq(void) { return 0; }
int call_log_count(void) { return 0; }
int call_log_get(int i, struct call_entry *e) { (void)i; (void)e; return 0; }
int call_rx_active(void) { return 0; }
int dv_reply_due(const struct call_entry *e, const char *my) { (void)e; (void)my; return 0; }
int dv_to_me(const char *to, const char *my) { (void)to; (void)my; return 0; }
void radio_tx_ask(int seconds, int src) { (void)seconds; (void)src; CHECK(0); }

#include "chan_air.h"
#include "../app/dv_send.h"

int main(void)
{
    CHECK_EQ(dv_send_locked(DVS_MEM), 0);
    CHECK_EQ(dv_send_locked(DVS_REPLY), 0);
    CHECK_EQ(dv_send_locked(DVS_PIC), !DV_SEND_BENCH_PIC);
    CHECK_EQ(dv_reply_armed(), 0);              /* never ON by itself */
    CHECK_EQ(dv_send_busy(), -1);
    radio.mode = RADIO_DV;
    tx_guard_init();
    tx_guard_operator();
    CHECK_EQ(dv_reply_arm(1), TXG_TX_OFF);
    CHECK_EQ(dv_send_mem_start(8000), TXG_TX_OFF);
    CHECK_EQ(dv_send_unlock(DVS_MEM, 0, 0), 0); /* the console still locks */
    CHECK_EQ(dv_send_locked(DVS_MEM), 1);
    return check_done("test_dv_send_open");
}
