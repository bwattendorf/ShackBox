/* MENU > DV > CODE PLUG (cp_ui.c; docs/CODEPLUG.md "On the radio"):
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
 * A channel touched is picked: the radio set to it through its own
 * setters (cp_tune.h: frequency, mode, shift, tone, the DV codes and
 * destination, D-STAR's route), what could not be set said, its name,
 * site and comment shown. A channel whose TX is off is receive only
 * while the radio is on it; every other key-up is tx_guard's as ever.
 * Not while transmitting (said). The return key and EXIT go back to where
 * the page was opened from. Nothing is allocated. */
#ifndef CP_UI_H
#define CP_UI_H

#include "lvgl.h"

void cp_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void cp_ui_update(void);                /* often, while the page is open */
void cp_ui_closed(void);                /* the page's @root deleted */
void cp_ui_dial(int steps);             /* MULTI: the row picked */
/* @t under the list, in the place of the status and the channel: up to
 * CP_UI_NOTE - 1 bytes, three lines */
#define CP_UI_NOTE 320
void cp_ui_note(const char *t);

#endif
