/* The station page (stn_ui.c): one page about one station, opened from any
 * callsign on any page. Over the page it was opened from; EXIT, the return
 * key or a touch outside goes back to that page as it was.
 *
 *   NAME, PLACE, WHERE (grid, distance, bearing), IDs, HEARD (by the page
 *   that opened it, else the RX HISTORY and the map), LOGS (past
 *   contacts), ONLINE (a saved answer), each with its source and age;
 *   under them each source and what it had.
 *   LOOK UP: an online look-up, or why there is none (stn_text.h).
 *   SAVED: every saved online answer as it was given; again: back.
 *
 * It shows; it never tunes, never keys and changes nothing. The card is
 * read by the remote task (stn_card.h). docs/LOOKUPS.md. The GUI task. */
#ifndef STN_UI_H
#define STN_UI_H

#include "stn_text.h"

/* @o copied; a call that is not one still opens, and says so. With the
 * radio sending or a sender armed (stn_guard.h) it does not open: a short
 * note says so; and it closes when one starts */
void stn_ui_open(const struct stn_open *o);
void stn_ui_close(void);
int stn_ui_is_open(void);
/* the page on show, for the console and the tests, a line a row: "station:
 * call="K1ABC"", "station: name="TEXT|SOURCE"", ... and the radio's hz and
 * mode; call="-" and no more when closed */
void stn_ui_say(void);

/* Who fills in what the opening page does not know (when and where it was
 * heard, a position it sent): ShackBox's own is stn_heard.c; a card app
 * without one shows what its page gave. */
void stn_ui_heard_from(void (*fill)(struct stn_open *o));

/* our own place, millionths of a degree: the GPS's fix, else SET > My
 * Station's grid: 1, or 0 neither */
int stn_own_place(int32_t *lat_e6, int32_t *lon_e6);

#endif
