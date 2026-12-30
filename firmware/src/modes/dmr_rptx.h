/* One over of DMR through a repeater, from the PTT down to the last burst:
 * dmr_rpt.c's rules put to work between two tasks. The radio task asks what
 * to do (dmr_rptx_poll); the voc task tells what the receiver hears and asks
 * when each burst goes out (modes/dmr.c). Keys nothing itself: the radio
 * task keys, through tx_guard as ever.
 *
 * Times: samples at 24 kHz on the one clock of both serial lines, the
 * receiver's words and the transmitter's (drivers/scope_rx.h scope_clock),
 * so that our slot is counted in the FPGA's samples, not in the ARM's time.
 * No OS, no hardware: tests/test_dmr_rptx.c. firmware/docs/DMR_REPEATER.md */
#ifndef DMR_RPTX_H
#define DMR_RPTX_H
#include <stdint.h>

/* 0 until the dummy-load bench of DMR_REPEATER.md passed: DMR on a repeater
 * channel stays refused (tx_guard TXG_DMR_RPT). The USB console's
 * "dmrrpt unlock" (not saved) opens it for that bench. */
#ifndef DMR_RPT_TX_BENCHED
#define DMR_RPT_TX_BENCHED 0
#endif

/* The antenna to a receive word, and a transmit word to the antenna, added:
 * AN ESTIMATE (the SHARC's rings 2 x 4.7 ms, the filters 0.8 ms), to be
 * measured on the bench; the standard leaves 1 ms for everything. */
#define DMR_RPTX_DELAY   245
#define DMR_RPTX_DELAY_MAX 960
/* The longest over: the clock is held while we send. At 2.5 ppm between the
 * repeater's clock and ours, 180 s are 0.45 ms. */
#define DMR_RPTX_OVER    (180u * 24000u)

enum { DMR_RPTX_DIRECT, DMR_RPTX_WAKE, DMR_RPTX_VOICE };        /* what a key-up in DMR sends */
enum { DMR_RPTX_NOTHING, DMR_RPTX_KEY, DMR_RPTX_UNKEY };

/* -- the lock */
int dmr_rptx_locked(void);
int dmr_rptx_unlock(int on, int allowed);       /* as dv_tx_unlock: 0 done, -1 refused */
int dmr_rptx_delay(void);
int dmr_rptx_set_delay(int samples);            /* the bench's; not saved; 0, or -1 out of range */

/* -- the radio task */
/* the PTT down on a repeater channel; @ts 0 or 1 */
void dmr_rptx_press(uint8_t cc, uint8_t ts, uint32_t now);
void dmr_rptx_release(void);                    /* the PTT up, or the over cut: at once */
int dmr_rptx_active(void);
/* every poll while active: @epoch the clock's (it changes when the clock
 * started again), @carrier a signal is on the channel, @keyed the transmitter
 * is on, @hold the mode still sends (radio_tx_hold). KEY: key now, for
 * dmr_rptx_kind(); UNKEY: the transmitter off, its terminator first */
int dmr_rptx_poll(uint32_t now, uint32_t epoch, int carrier, int keyed, int hold);
const char *dmr_rptx_why(void);                 /* why the last one ended without an over, or 0 */
const char *dmr_rptx_state(void);               /* for the console */

/* -- the voc task */
void dmr_rptx_burst(uint32_t t, int tact, uint8_t at, uint8_t tc, int cc);
int dmr_rptx_kind(void);                        /* at the mode's tx_start */
/* the start of our next burst's 132 symbols, in the transmit words' time, at
 * @from or later: 1, or 0 there is no slot (then nothing is sent) */
int dmr_rptx_slot(uint32_t from, uint32_t *t);

#endif
