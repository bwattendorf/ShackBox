/* The "needed" line on the entry card (docs/LOGGING_DESIGN.md C1.3, the
 * fourth line): a short answer for exactly what will be saved, e.g.
 * "NEW STATE on 20M Digital" or "Via repeater: counts for no award". It
 * changes as the PATH or the mode changes, so the card calls it again each
 * time it redraws. app/qso_needed.c asks the NEEDED engine (needed.h). */
#ifndef QSO_NEEDED_H
#define QSO_NEEDED_H

#include "shackbox_logj.h"

/* Fill @out (at most @cap bytes, always NUL-terminated when @cap > 0) with
 * the needed line for the record @e about to be saved, and return its
 * length (0 = no line, the card shows nothing there: also with the marks off). */
int qso_needed_line(const struct sbx_logj_entry *e, char *out, int cap);

/* the ADIF band of @hz ("20M"), 0 none; enum needed_path of a PROP_MODE */
const char *qso_needed_band(uint32_t hz);
int qso_needed_path(const char *prop);

#endif
