/* MENU > MAPS > SCOUT (scout_ui.c): the band watch's page. Receive only.
 *
 * A row a band (FT8's dials): its colour on the map, its name, the
 * decodes this scan, the farthest station placed by its locator (km and
 * call), the slots listened to and when last. A touch on a row ticks or
 * unticks the band (one stays ticked); the band being listened to is
 * highlighted. START / STOP, SLOTS (1..4 a band, a touch steps), MAP (the
 * CLOCK page, where the scan's stations are squares in their band's
 * colour) and the return key (DIGITAL). Under the table: what it does now
 * or how the last scan ended, and why nothing is heard (no UTC, the
 * squelch shut, the work area held by WSPR). Scout runs on with the page
 * closed (scout_run.h). */
#ifndef SCOUT_UI_H
#define SCOUT_UI_H

#include <stdint.h>
#include "lvgl.h"

/* @exit: back where it was opened from; @map: the CLOCK page */
void scout_ui_build(lv_obj_t *root, int top, void (*exit)(void), void (*map)(void));
void scout_ui_update(void);             /* often, while the page is open */
void scout_ui_closed(void);
/* band @i's colour (0xRRGGBB): the page's swatches, the CLOCK map's squares */
uint32_t scout_ui_colour(int i);

#endif
