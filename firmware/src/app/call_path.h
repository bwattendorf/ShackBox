/* The way a digital voice call was heard (call_path.c): straight from the
 * station, through a repeater, or over a network. One rule for the RX
 * HISTORY's needed marks and for the PATH its LOG key puts on the entry
 * card, so the mark and the record saved say the same.
 *
 * What a call does not carry itself (the repeater shift on its frequency,
 * Network Terminal, the hotspot) is kept in the history's entry when the
 * call is heard: the radio may be anywhere when the list is looked at.
 * Pure: no RTOS, no screen, nothing keys. */
#ifndef CALL_PATH_H
#define CALL_PATH_H

#include "call_log.h"

/* call_entry.flags beside call_rx.h's CALL_GROUP ..: bits no entry had
 * before (a history file from then has them 0: not kept) */
#define CALL_P_KEPT 0x10                /* the two below were noted when it was heard */
#define CALL_P_RPT  0x20                /* a repeater shift was on for its frequency and mode */
#define CALL_P_NET  0x40                /* it came over a network, or through our own hotspot */

/* @e as heard now: @shift the repeater shift is on for its frequency and
 * mode (duplex_dir_at), @net Network Terminal, the hotspot's network, or a
 * hotspot user on RF */
void call_path_keep(struct call_entry *e, int shift, int net);

/* QSO_PATH_* (qso_entry_logic.h) of @e: a network first; then D-STAR's own
 * word, the RPT1 and RPT2 its header names (a callsign: a repeater;
 * "DIRECT": none); then the shift. @shift_now stands in for an entry from a
 * file that did not keep it. */
int call_path_of(const struct call_entry *e, int shift_now);

#endif
