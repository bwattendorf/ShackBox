/* The remote (card) task's side of the needed flags (needed_card.c, see
 * docs/cloud/b4-log-needed.md). It keeps the store and BOOK\NEEDED.BIN in
 * step with the logbook. Driven from main.c card_poll, after qso_log_poll.
 *
 * NEEDED.BIN says how many bytes of LOG.ADI it was built from, and a check
 * value of the last of them. LOG.ADI only ever grows, so a file from the
 * same log is good that far and only what came after is read; from another
 * log, or damaged, or none: the whole log is read again.
 *
 * What the log's writer appends (qso_log_status's written count) is read
 * back from the card and folded in within a poll or two: every kind of
 * record, whoever logged it. A new contact is only added. An edit or a
 * deletion takes something away, which only reading the whole log again can
 * do: once, when the log has been quiet 30 s (5 min at most after the first);
 * until then NEEDED.BIN is not written, so it never claims such a log.
 *
 * The whole log is read twice through an 8 kB window (qso_resolve.h), one
 * window a poll: the first pass notes the edited and deleted contacts, the
 * second folds in the newest revision of each contact, a deleted one left
 * out. The heap lends the window, 12 bytes for each such contact (12 kB at
 * first) and a second store, so the marks stay up meanwhile. A card error or
 * no room leaves the log "not indexed", no marks, with the reason in the
 * log, and it is tried again (10 s, then longer). Nothing here keys, tunes
 * or touches the network.
 */
#ifndef NEEDED_CARD_H
#define NEEDED_CARD_H

#include <stdint.h>

/* The remote task, every card poll. Does nothing while the flags are off or
 * the store is already good for the log. */
void needed_card_poll(void);

/* Any task: SET's switch was turned: act on it at the next poll. */
void needed_card_recheck(void);

/* Any task: the "Awards I flag" page picked a new set of awards (@mask, a
 * bit per SBX_NA_*). The remote task tells the engine at the next poll and
 * writes BOOK\AWARDS.TXT 2 s after the last pick. */
void needed_card_set_awards(uint32_t mask);

/* Any task, never the card: the awards picked, as BOOK\AWARDS.TXT had them
 * when the card was opened; all of them when there is no such file. */
uint32_t needed_card_awards(void);

#endif /* NEEDED_CARD_H */
