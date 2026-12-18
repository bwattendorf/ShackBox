/* MENU > DIGITAL > FIELD DAY (fd_ui.c): a log shared by every station in
 * the tent over Wi-Fi (fd_net.h, docs/FIELDDAY.md). Receive only: the page
 * reads the radio's frequency and mode to log a contact, and never tunes
 * or keys the radio.
 *
 *   NODE 3   14.025 CW   ready / waiting for the others / no network
 *   QSOs 12  CW 5  PH 6  DG 1  dupes 2  struck 1  points 18
 *   3-12  14.025 CW  K1ABC 2A CT        the newest first
 *   ...
 *
 * Keys:
 *   NODE    this station's number, 1..255, each station its own; set it
 *           first. Setting it again starts the log over (the others send
 *           it back)
 *   CHECK   a call: a dupe on this band and mode or not
 *   LOG     a call, then "class section" ("2A CT"): logged with the
 *           radio's frequency and mode, GPS time
 *   STRIKE  strikes out this station's newest contact (a VOID entry)
 * The network runs while the page is open; closed, the others' contacts
 * are fetched again when it opens. The log is in RAM only: a station that
 * restarts gets it back from the others. */
#ifndef FD_UI_H
#define FD_UI_H

#include "lvgl.h"

void fd_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void fd_ui_update(void);                /* often, while the page is open */
void fd_ui_closed(void);                /* the page's @root deleted: the network closed */

#endif
