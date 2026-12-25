/* A code plug channel picked (MENU > DIGITAL > CODE PLUG, cp_ui.c;
 * docs/CODEPLUG.md "How a channel sets each mode"): the radio set to it
 * through its own setters, as the operator would on its pages:
 *   - the frequency and mode (radio_request; NFM: FM's narrow filter);
 *   - the shift: DUP- / DUP+ (duplex_set) with the channel's own offset,
 *     only while the radio is on the channel (duplex_set_channel: the
 *     operator's band offsets never change from a pick, and no Auto
 *     Repeater shift there); else SPLIT on the TX
 *     frequency (txfreq_set_split_hz, txfreq_set_split); else simplex;
 *   - FM: the tone (TONE, TSQL or DTCS);
 *   - DMR colour code, slot and talk group or contact; YSF DG-ID sent and
 *     listened for; P25 NAC and talk group; NXDN RAN and group; M17 CAN
 *     and destination (dv_tx_set / dv_tx_set_text, dv_tx_store; the
 *     receive filters dv_filter, dvf_store), each only in the radio's own
 *     range;
 *   - D-STAR UR, RPT1 and RPT2 (dv_cs_take, dv_cs_pair).
 * Everything saved at once (settings_update). Nothing else changes.
 *
 * TRANSMIT: a code plug only ever narrows (tx_guard.h "A code plug channel
 * picked"). From the pick until the radio is on the channel every key-up
 * is refused. A channel is receive only if its TX is off (its TX OFF flag,
 * or no TX frequency), or if any part of it could not be set (its shift,
 * tone, a DV code or destination, D-STAR's route, FM narrow): then
 * tx_guard refuses every key-up on its frequency, whatever tunes the
 * radio there, after a restart too, until a later pick is carried out or
 * the operator lets it go (cp_tune_unlock). Any other channel is held to
 * everything tx_guard holds a key-up to (the band plan on the transmit
 * frequency, the power cap, Transmit ON/OFF, which this never turns on).
 * A pick is refused while the radio transmits or a transmission is asked
 * or under way (cp_tune_keying). */
#ifndef CP_TUNE_H
#define CP_TUNE_H

#include <stdint.h>
#include "settings.h"
#include "shackbox_codeplug.h"

/* what could not be set, as the radio has it (cp_tune's *not_set) */
#define CPT_N_SHIFT  0x01               /* the shift or split */
#define CPT_N_TONE   0x02               /* a tone or DCS code the radio does not have */
#define CPT_N_DV     0x04               /* a DV code, talk group or destination out of the radio's range */
#define CPT_N_ROUTE  0x08               /* D-STAR's UR, RPT1, RPT2 */
#define CPT_N_NARROW 0x10               /* FM narrow (no FM filter to choose) */
#define CPT_N_PARTS  0x1F               /* any of those: the channel receive only */
#define CPT_RX_ONLY  0x100              /* receive only (its TX off, or a part not set) */
#define CPT_STILL    0x200              /* TX on, but on a receive-only lock's frequency: it stays */

/* the GUI task: the radio set to @c. 0 tuned (*@not_set CPT_*); nothing
 * changed: -1 the radio cannot receive it, -2 the radio transmits (or is
 * about to), -3 the last pick still under way */
int cp_tune(const struct sbx_cp_channel *c, unsigned *not_set);

/* a transmission under way or asked: no pick then (any task) */
int cp_tune_keying(void);

/* CODE PLUG's UNLOCK key touched: the receive-only lock let go by the
 * operator, never by one touch, nor by a run of quick ones (a slip from
 * the MORE key above it): a second touch CP_UNLOCK_MIN_MS to
 * CP_UNLOCK_MAX_MS after the last, for the same lock. @u: the page's,
 * zeroed at anything else touched there; @u->hz: the lock asked about.
 * @now_ms: any running ms count. CPU_* */
#define CP_UNLOCK_MIN_MS 700
#define CP_UNLOCK_MAX_MS 5000
struct cp_unlock {
    uint32_t at, hz;
};
enum { CPU_NONE,                        /* no lock */
       CPU_AGAIN,                       /* asked: touch it again */
       CPU_DONE,                        /* let go */
       CPU_BUSY };                      /* a pick under way: not now */
int cp_tune_unlock(struct cp_unlock *u, uint32_t now_ms);

/* the remote task, at the start (main.c card_ready): the saved lock */
void cp_tune_load(const struct settings *s);

/* the remote task, every turn: the settings' lock kept as tx_guard's */
void cp_tune_watch(void);

#endif
