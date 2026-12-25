/* A code plug's receive-only locks and channels (drivers/tx_guard.h "A
 * code plug channel picked") on the card, \IC-705\CPLOCKS.BIN: every one
 * of them, with a CRC-32. ShackBox writes it as soon as they change
 * (cp_tune_watch, the remote task's every turn) and tries again until the
 * card takes it; ShackBox and every app read it at the start.
 *
 * A file that cannot be read, or a missing one the settings say was there
 * (settings.h cp_mark), or no card: what was receive only is not known, so
 * tx_guard_cp_hold() refuses every key-up until the operator's UNLOCK, and
 * the main screen says so (cp_state_trouble). No file and no mark: no
 * channel was ever picked, nothing refused.
 *
 *   magic 8 "SBXCPLK1"  size 4 (the rest's)  crc 4 (the rest's CRC-32)
 *   struct tx_guard_cp_saved, little-endian */
#ifndef CP_STATE_H
#define CP_STATE_H

#include <stdint.h>
#include "settings.h"

#define CP_STATE_RETRY_MS 2000          /* a write the card did not take: again after */

/* all of them the remote task's, the card's owner */
/* at the start, @s the settings: in force. 0, or 1 every key-up refused
 * (nothing is written then until something changes) */
int cp_state_load(const struct settings *s);
/* written if they changed since; nothing else done */
void cp_state_poll(void);
/* written now if they changed since: 1 the card has them, 0 it does not */
int cp_state_saved(void);

/* any task: why every key-up was refused at the start, 0 it was not */
const char *cp_state_trouble(void);

#endif
