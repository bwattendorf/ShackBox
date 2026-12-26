/* The one-touch entry card (app/qso_entry.c): one popup, the same from every
 * page, filled in from the radio or the page that opens it, so a contact is
 * saved with one touch (docs/LOGGING_DESIGN.md C1.3, C1.4). CALL, band,
 * frequency, mode, UTC and its source, reports, GRID, STATE, NAME, PATH,
 * power; SAVE, PATH, MORE and the return key. SAVE hands the record to
 * qso_save (the one whole-radio logbook); nothing here keys or tunes.
 *
 * The pure logic is in qso_entry_logic.h (the host test drives it); this
 * header is the LVGL/radio side. The GUI task. */
#ifndef QSO_ENTRY_H
#define QSO_ENTRY_H

#include "qso_entry_logic.h"

/* Zero @d, fill @mode and @hz from the radio now, set the reports to the
 * mode's default and the PATH from what the radio is doing (a repeater
 * shift -> Repeater, Network Terminal -> Internet, else Direct). A page
 * then fills what it knows (call, grid, reports, references) and calls
 * qso_offer. */
void qso_draft_init(struct qso_draft *d);

/* Open the entry card, filled from @d (copied). One at a time; it lies over
 * the page it was opened from, and the return key, a touch outside or EXIT
 * goes back to that page. */
void qso_offer(const struct qso_draft *d);

/* The console's (the remote task: its stack is small and LVGL is the GUI
 * task's): the card opened from @d (copied), or closed with 0, by the GUI
 * task's next qso_entry_poll. 0 while one asked before is still waiting. */
int qso_entry_ask(const struct qso_draft *d);
void qso_entry_poll(void);              /* the GUI task, often (menu_ui_update) */

/* Open the card for a contact made on the main screen (SSB/AM/FM/CW and the
 * DV modes): the draft from the radio now, and for a DV mode the call taken
 * from the last call received (call_log). The call is typed if none. */
void qso_offer_from_radio(void);

int qso_entry_is_open(void);
void qso_entry_close(void);

/* The card on show, a line a field, for the console and the tests:
 * "qso: call=\"K1ABC\"", "qso: mode=\"SSB\" submode=\"USB\"", "qso:
 * path=\"Direct\"", "qso: dupe=\"0\"", ...; "qso: open=\"0\"" when closed. */
void qso_entry_say(void);

#endif
