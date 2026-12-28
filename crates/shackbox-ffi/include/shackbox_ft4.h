/* FT4 receive for ShackBox (shackbox-modes, crates/ft8/src/ft4.rs and
 * crates/shackbox-ffi/src/ft4_if.rs). Receive, and a transmitter of
 * frequency samples (below) that keys nothing itself. As FT8's
 * (shackbox_ft8.h) with 7.5 s cycles: feed 12 kHz signed 16-bit mono audio
 * from the start of each cycle (UTC seconds 0, 7.5, 15, ...); a moment
 * after the cycle ends call finish and read the messages, in FT8's
 * struct sbx_ft8_spot (dt against 0.5 s into the cycle).
 *
 * The receiver (370 kB) is in the receivers' shared work area:
 * sbx_rxmode_claim(SBX_RXMODE_FT4) first (shackbox_rxmode.h); without it
 * start and finish return -1. A cycle's decode costs about 0.4-0.5 of an
 * FT8 slot's on a PC (60 candidates a round, FT8 120); not measured on the
 * ARM. Written from the QEX 2020 description and tested on synthesised
 * signals only: never checked against a real FT4 transmission. */
#ifndef SHACKBOX_FT4_H
#define SHACKBOX_FT4_H

#include <stdint.h>
#include "shackbox_ft8.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_FT4_MAX_SPOTS SBX_FT8_MAX_SPOTS

int      sbx_ft4_start(void);                           /* at the start of a 7.5 s cycle: 0, -1 area not held */
void     sbx_ft4_push(const int16_t *samples, uint32_t n);
uint32_t sbx_ft4_ms(void);                              /* audio taken so far, rounded down to 12 ms */
int      sbx_ft4_finish(void);                          /* number of messages, all rounds; -1 area not held */
int      sbx_ft4_finish_while(int (*go_on)(int n));        /* all rounds while go_on says: see shackbox_ft8.h */
int      sbx_ft4_finish_fast(void);                     /* one round. Call this or finish, once per cycle */
int      sbx_ft4_spot(int i, struct sbx_ft8_spot *out);   /* 0, or -1 */

/* ---- transmit: frequency samples for Open705's 24 kHz path (Q15 of
 * 4000 Hz, 3 a call, struct dv_mode's tx shape), as FT8's. Continuous-
 * phase 4-GFSK, BT 1; the paper's amplitude ramp cannot be made on this
 * path. Samples only: whether they go out is the firmware's transmit
 * check (Transmit OFF by default, the power ceiling, the SWR trip, the
 * watchdog). Never checked against another FT4 program or on the air. */
int      sbx_ft4_set_message(const char *text);         /* FT8's texts; 0, or -1 (previous kept) */
void     sbx_ft4_set_offset_hz(int hz);                 /* lowest tone above the dial, 0..2937 */
uint32_t sbx_ft4_ms_to_cycle(uint32_t ms);              /* ms of the UTC minute/day to the next cycle; send 0.5 s in */
int      sbx_ft4_symbols_sent(void);                    /* 0..105 */
int      sbx_ft4_tx_pending(void);
void     sbx_ft4_tx_start(void);
int      sbx_ft4_tx_sample(int16_t mic, int16_t out[3]);  /* 1 while sending, 0 when done */
void     sbx_ft4_tx_stop(void);

#ifdef __cplusplus
}
#endif
#endif
