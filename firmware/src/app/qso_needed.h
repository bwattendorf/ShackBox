/* The "needed" line on the entry card (docs/LOGGING_DESIGN.md C1.3, the
 * fourth line): a short answer for exactly what will be saved, e.g.
 * "NEW STATE on 20M Digital" or "Via repeater: counts for no award". It
 * changes as the PATH or the mode changes, so the card calls it again each
 * time it redraws. This header is the seam between the entry card
 * (cloud/b4-log-entry) and the NEEDED engine (cloud/b4-log-needed): the
 * card calls qso_needed_line with the record it is about to save; a weak
 * stub here returns an empty line, and the engine, when it lands, provides
 * the real one (a strong definition that wins at link). */
#ifndef QSO_NEEDED_H
#define QSO_NEEDED_H

#include "shackbox_logj.h"

/* Fill @out (at most @cap bytes, always NUL-terminated when @cap > 0) with
 * the needed line for the record @e about to be saved, and return its
 * length (0 = no line, the card shows nothing there). The stub returns 0. */
int qso_needed_line(const struct sbx_logj_entry *e, char *out, int cap);

#endif
