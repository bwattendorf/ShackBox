/* The remote (card) task's side of the needed flags (needed_card.c, see
 * docs/cloud/b4-log-needed.md). It keeps BOOK\NEEDED.BIN in step with the
 * logbook: load it, and when it is missing or was built for an older log,
 * rebuild it from BOOK\LOG.ADI -- the newest revision of each contact, a
 * deleted contact left out (the same rule as qso_resolve / crates/logbook)
 * -- and save it. Driven from main.c card_poll, like qso_log_poll.
 *
 * The remote task's stack is 8 kB, so nothing big sits on it: the log and
 * the id table are lent from the heap for the rebuild and freed after. If
 * the heap cannot lend enough (a very large log on a radio low on RAM), the
 * store is left "not indexed" with a logged reason rather than a partial,
 * misleading index. Nothing here keys, tunes or touches the network.
 */
#ifndef NEEDED_CARD_H
#define NEEDED_CARD_H

#include <stdint.h>

/* The remote task, every card poll. Does nothing while the flags are off or
 * the store is already good for the log. */
void needed_card_poll(void);

/* Ask for a load/rebuild at the next poll (the flags were turned on, or a
 * contact was logged and the store should be re-checked). */
void needed_card_recheck(void);

/* The "Awards I flag" page picked a new set of awards (@mask, a bit per
 * SBX_NA_*). The remote task writes BOOK\AWARDS.TXT, tells the engine, and
 * rechecks -- off the GUI task, so a card write never blocks the screen. */
void needed_card_set_awards(uint32_t mask);

/* The awards currently flagged (the engine's mask, or BOOK\AWARDS.TXT, or
 * all when neither is set): what the page shows when it opens. */
uint32_t needed_card_awards(void);

/* Pure core, shared with the host test: fold the winning, non-deleted
 * records of the ADIF journal @log[0..len) into the store, marking it good
 * through @log_id. @slots[0..nslots) is a caller-lent id table (struct
 * qso_rslot); it should hold more than the number of distinct contact ids.
 * Returns 1 if the id table overflowed (a contact may be counted twice;
 * none is ever lost), else 0. The store must be ON (needed_set_on). */
int needed_card_fold(const uint8_t *log, uint32_t len, uint32_t log_id,
                     void *slots, uint32_t nslots);

#endif /* NEEDED_CARD_H */
