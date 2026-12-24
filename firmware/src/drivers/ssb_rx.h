/* DSB and ISB receive (ssb_rx.c; docs/DSB_ISB.md): what LSB and USB
 * demodulate. Not modes of their own: a choice inside SSB (QUICK MENU in
 * LSB or USB), as DSB and ISB use SSB's front end, its AGC and its band
 * plan, and nothing outside the receiver (memories, CI-V, CHIRP, the
 * band stacking) has a code for them.
 *
 *   SSB   as before: one sideband, the FILTER key's filters
 *   DSB   double sideband, suppressed carrier: both sides at once,
 *         coherently (the SHARC's Costas loop, src/dsp/dsb.c), +-3 kHz
 *   ISB   independent sidebands: the upper and the lower each 300 ..
 *         3000 Hz (src/dsp/isb.c), heard as ISB Listen says: both mixed,
 *         the upper alone or the lower alone (the audio to the jack is
 *         one channel: docs/DSB_ISB.md "Stereo")
 *
 * Transmit: DSB transmits DSB-SC (#115: the SHARC's tx.c in DSB's code,
 * the TBW's passband on both sides of a suppressed carrier, at SSB's PEP,
 * COMP and ALC as SSB's): what is heard is what is sent. tx_guard then
 * counts LSB and USB's emission +-3 kHz on every band and refuses the
 * data modes (TXG_DSB_DATA: voice only). ISB is RECEIVE ONLY: while it is
 * chosen tx_guard refuses every keying in LSB and USB (TXG_RX_ONLY),
 * whoever keys; the SHARC's transmitter makes nothing in its codes
 * anyway (src/dsp/tx.c). The choice needs our SHARC program (stock's
 * has no such receiver), is not saved (SSB at every start), and is not
 * taken while the transmitter is keyed.
 *
 * The logic alone, no hardware: host-tested (tests/test_ssb_rx.c);
 * radio.c asks it for the words. Any task (bytes). */
#ifndef SSB_RX_H
#define SSB_RX_H

#include <stdint.h>

enum { SSBRX_SSB, SSBRX_DSB, SSBRX_ISB, SSBRX_N };
/* ISB Listen */
enum { SSBRX_BOTH, SSBRX_UPPER, SSBRX_LOWER, SSBRX_LISTEN_N };

/* the SHARC's mode codes for them (src/dsp/rx.h RX_DSB ..), ours */
#define SSBRX_CODE_DSB   0x30
#define SSBRX_CODE_ISB   0x31           /* both */
#define SSBRX_CODE_ISB_U 0x32
#define SSBRX_CODE_ISB_L 0x33
/* their passbands, the 20 word (passband.h): DSB -3000 .. +3000 Hz about
 * the carrier (as AM's FIL2), ISB 300 .. 3000 Hz each side */
#define SSBRX_WORD_DSB   0x20019078u
#define SSBRX_WORD_ISB   0x20829878u

int ssb_rx_how(void);                   /* SSBRX_SSB .. SSBRX_ISB */
int ssb_rx_listen(void);                /* SSBRX_BOTH .. SSBRX_LOWER */
/* Choose: @how SSBRX_*, @listen ISB's SSBRX_BOTH .. (-1: as it is).
 * @ours: our SHARC program runs (radio.c dsp_from_sd). 0 done; -1
 * refused, nothing changed: a value out of range, DSB or ISB without our
 * program, or a change while the transmitter is keyed. Into ISB,
 * tx_guard refuses first (tx_guard_set_rx_only(1)), into DSB it counts
 * both sidebands first (tx_guard_set_dsb(1)), then the choice is made;
 * back to SSB the other way round. The caller then has the words
 * sent again (radio_want_passband). */
int ssb_rx_set(int how, int listen, int ours);
/* DSB or ISB demodulates @mode (RADIO_*) now: LSB or USB with our SHARC
 * program (@ours) and DSB or ISB chosen */
int ssb_rx_active(int mode, int ours);
/* the 22 word for @mode: @code (radio.c's, with the TX bandwidth) with
 * DSB's or ISB's mode code in place of the sideband's when active */
uint32_t ssb_rx_code_word(int mode, int ours, uint32_t code);
/* the 20 word for @mode when active (SSBRX_WORD_...), else 0 */
uint32_t ssb_rx_passband_word(int mode, int ours);
/* the name for the screen's mode chip, "DSB", "ISB", "ISB-U", "ISB-L"; 0
 * when not active (the mode's own name) */
const char *ssb_rx_name(int mode, int ours);
/* The QUICK MENU's rows in LSB and USB (menu_ui.c): a touch steps one.
 *   SSBRX_ROW_RX      SSB RX: SSB -> DSB -> ISB -> SSB
 *   SSBRX_ROW_LISTEN  ISB Listen: Both -> USB -> LSB -> Both (kept for
 *                     ISB whatever is chosen)
 * 0 done (the caller then has the words sent again), -1 refused as
 * ssb_rx_set refuses */
enum { SSBRX_ROW_RX, SSBRX_ROW_LISTEN, SSBRX_ROWS };
int ssb_rx_touch(int row, int ours);
/* the power-on state: SSB, both; tx_guard's ISB refusal and DSB rules let go */
void ssb_rx_init(void);

#endif
