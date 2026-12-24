/* MENU > DIGITAL > CODE PLUG (cp_ui.c; docs/CODEPLUG.md "On the radio"):
 * the code plug on the card (CODEPLUG.BIN, cp_card.h) as lists to pick
 * from (cp_list.h):
 *   ZONES  the zones, "all channels" first; a zone touched lists its
 *          channels (CH, name, MHz, mode, shift or "RX only");
 *   SITE   the picked channel's site: every channel of it, one a mode it
 *          carries (FM, DV B, DMR TS2 ...);
 *   CALL   a callsign or its first letters typed: the stations from
 *          there, by callsign (empty: all), paged;
 *   NEAR   the channels nearest the GPS position, with the distance (GPS
 *          off, or no fix: said, nothing listed);
 *   MORE   the next page (after the last: the first again); MULTI moves
 *          the row picked, a page at a time past either end.
 * A channel touched is picked: its name, comment and site shown, and
 * (cp_tune.h) the radio set to it through its own setters. The return key
 * and EXIT go back to the DIGITAL list. Nothing is allocated. */
#ifndef CP_UI_H
#define CP_UI_H

#include "lvgl.h"

void cp_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void cp_ui_update(void);                /* often, while the page is open */
void cp_ui_closed(void);                /* the page's @root deleted */
void cp_ui_dial(int steps);             /* MULTI: the row picked */

#endif
