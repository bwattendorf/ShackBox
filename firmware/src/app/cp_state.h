/* A code plug's receive-only locks and channels (drivers/tx_guard.h "A
 * code plug channel picked") on the card, \IC-705\CPLOCKS.BIN: every one
 * of them, with a CRC-32. ShackBox writes it as soon as they change
 * (cp_tune_watch, the remote task's every turn) and tries again until the
 * card takes it; ShackBox and every app read it at the start.
 *
 * A file that cannot be read, a missing one the settings say was there
 * (settings.h cp_mark), one older than the newest the settings know of
 * (cp_seq), or no card: what was receive only is not known, so
 * tx_guard_cp_hold() refuses every key-up until the operator's UNLOCK, and
 * the main screen says so as long as it does. No file and no mark: no
 * channel was ever picked, nothing refused.
 *
 * The number (seq) goes up at every write. The settings get it after the
 * file is written, so the power going between the two leaves a file newer
 * than they say, which is good. A write the card refuses puts the number
 * that is missing in the settings, at once: the file still there is then
 * the older one at the next start. The settings refused as well: nothing
 * on the card says so. The main screen does until it is off
 * (cp_state_unsaved); after a restart the last pick's lock is not there,
 * Transmit OFF as at every start.
 *
 *   magic 8 "SBXCPLK2"  size 4 (the rest's)  crc 4 (the rest's CRC-32)
 *   seq 4  struct tx_guard_cp_saved, little-endian */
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

/* any task: the card did not take the last change yet (tried again every
 * CP_STATE_RETRY_MS): the main screen says so */
int cp_state_unsaved(void);
/* any task: why every key-up was refused at the start, 0 it was not */
const char *cp_state_trouble(void);

#endif
