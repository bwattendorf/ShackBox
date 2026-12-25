/* A code plug channel picked (MENU > DIGITAL > CODE PLUG, cp_ui.c;
 * docs/CODEPLUG.md "How a channel sets each mode"): the radio set to it
 * through its own setters only, as the operator would on its pages:
 *   - the frequency and mode (radio_request; NFM: FM's narrow filter);
 *   - the shift: DUP- / DUP+ and the band's offset (duplex_set_offset,
 *     duplex_set), else SPLIT on the TX frequency (txfreq_set_split_hz,
 *     txfreq_set_split), else simplex; saved (duplex_store, txfreq_store);
 *   - FM: the tone (TONE, TSQL or DTCS, radio_ui_tone_save);
 *   - DMR colour code, slot and talk group or contact; YSF DG-ID sent and
 *     listened for; P25 NAC and talk group; NXDN RAN and group; M17 CAN
 *     and destination (dv_tx_set / dv_tx_set_text, dv_tx_store; the
 *     receive filters dv_filter, dvf_store): each only if its value is in
 *     the radio's own range, else left as it was and said;
 *   - D-STAR UR, RPT1 and RPT2 (dv_cs_take, dv_cs_pair, cs_save).
 * Nothing else changes. TRANSMIT: a code plug only ever narrows. A channel
 * whose TX is off (its TX OFF flag, or no TX frequency) is receive only:
 * tx_guard refuses every key-up while the radio is on it
 * (tx_guard_set_cp_rx, TXG_CP_RX_ONLY), set before the radio is tuned
 * there and let go once it is tuned elsewhere (cp_tune_watch). A channel
 * whose TX is on is held to everything tx_guard holds any key-up to, at
 * every key-up (the band plan of the region on the transmit frequency,
 * the power cap, Transmit ON/OFF, which this never turns on): nothing here
 * widens a band edge, the power or a transmit rule. */
#ifndef CP_TUNE_H
#define CP_TUNE_H

#include <stdint.h>
#include "shackbox_codeplug.h"

/* what could not be set, as the radio has it (cp_tune's *not_set) */
#define CPT_N_SHIFT  0x01               /* the shift or split */
#define CPT_N_TONE   0x02               /* a tone or DCS code the radio does not have */
#define CPT_N_DV     0x04               /* a DV code, talk group or destination out of the radio's range */
#define CPT_N_ROUTE  0x08               /* D-STAR's UR, RPT1, RPT2 */
#define CPT_N_NARROW 0x10               /* FM narrow (no FM filter to choose) */
#define CPT_N_AUTO   0x20               /* simplex here, but the Auto Repeater adds a shift (SET > Function) */

/* the GUI task: the radio set to @c. 0 tuned (*@not_set the parts left
 * as they were, CPT_N_*); nothing changed: -1 the radio cannot receive
 * it, -2 the radio is transmitting (a pick waits for the receiver). */
int cp_tune(const struct sbx_cp_channel *c, unsigned *not_set);

/* the remote task, every turn: a receive-only channel's refusal let go
 * once the radio has been asked for another frequency */
void cp_tune_watch(void);

#endif
