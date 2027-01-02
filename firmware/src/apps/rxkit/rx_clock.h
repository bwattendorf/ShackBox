/* The receive-only apps' UTC to the millisecond, for the slotted modes
 * (JT9: JT9.BIN). An app does not read the clock chip: it
 * starts from ShackBox's UTC in the hand-over (lib/handover.h; whole
 * seconds, a few behind: the time BOOT.BIN took to load the app) and takes
 * the GPS's (the last RMC's second and when it came) as soon as its own
 * GPS has the time; if the GPS loses it, the last GPS time runs on.
 * JT9.BIN gives it the network's or the PC's time too (rtos/ontime.h: while it
 * is good enough for a slot; both are "PC" here), used while the GPS has none.
 * Pure: no RTOS, so the host tests run it. */
#ifndef RX_CLOCK_H
#define RX_CLOCK_H

#include <stdint.h>
#include "gps.h"

enum { RX_T_NONE, RX_T_SHACKBOX, RX_T_GPS, RX_T_HELD, RX_T_PC, RX_T_PC_OLD };

struct rx_clock {
    int64_t off_ms;                     /* UTC ms = the task's ms clock + this; 0 none */
    int src;                            /* RX_T_* */
};

/* from ShackBox's @utc (Unix seconds, 0 not known) at @at_ms on the task's ms clock */
void rx_clock_start(struct rx_clock *c, uint32_t utc, uint32_t at_ms);
/* UTC at @now_ms into *@utc_ms (0 if none): the GPS's when it has the
 * time, else as last set; RX_T_* */
int rx_clock_ms(struct rx_clock *c, const struct gps_state *g, uint32_t now_ms, uint64_t *utc_ms);
/* after an rx_clock_ms that was not RX_T_GPS: the PC's time @pc_unix_ms at
 * @now_ms instead, into *@utc_ms; RX_T_PC. Once it is no longer given (too
 * old), rx_clock_ms runs it on and says RX_T_PC_OLD */
int rx_clock_pc(struct rx_clock *c, int64_t pc_unix_ms, uint32_t now_ms, uint64_t *utc_ms);
/* the ms into a period of @period_s seconds (UTC: from the hour) at @utc_ms */
uint32_t rx_clock_into(uint64_t utc_ms, uint32_t period_s);

#endif
