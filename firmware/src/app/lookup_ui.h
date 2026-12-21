/* The LOOKUP popup (lookup_ui.c): a heard station's cached call lookups,
 * from the card's \SHACKBOX\CONFIG\LOOKUP.BIN only (lookup_view.h). Opened
 * from a page that lists stations heard: a row of the FT8 page held.
 *
 * Read only and receive only: it fetches nothing, logs in nowhere, names
 * no credential, writes nothing to the card and changes no setting; it
 * never tunes or keys (tools/test_tx_paths.py). The file is read into
 * memory lent from the heap only until its lines are made (page_mem.h),
 * then given back; refused, the popup says so. */
#ifndef LOOKUP_UI_H
#define LOOKUP_UI_H

/* the GUI task: the popup for @call (as the page shows it), over the page */
void lookup_ui_open(const char *call);
/* the GUI task, often while the page that opened it is open: the card's
 * answer into the popup's lines */
void lookup_ui_update(void);
/* the GUI task, the page that opened it closing: the popup closed with it */
void lookup_ui_close(void);

#endif
