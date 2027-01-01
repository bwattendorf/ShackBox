/* The BBS page (bbs_ui.c), MENU > PACKET > BBS. Opening it the first
 * time starts the BBS's monitor and mailbox (bbs.h); nothing before that.
 * Transmit is locked: the BBS's ON switch is greyed, "TX locked (bench
 * check first)". The title's line shows the view on the left; under it
 * the BBS call (My Call with the SSID, SSID cycling it) and the band
 * lock: whether the dial frequency is one the BBS may answer on unattended
 * and why not. VIEW goes round three lists, newest first:
 *   - HEARD: every frame's TNC2 line, those to our BBS call amber;
 *   - CONNECTS: the connect requests to our BBS call, each caller's
 *     retries counted, and whether the BBS would have answered;
 *   - MAIL: the messages kept (on the card, \IC-705\BBS); READ (or a
 *     second touch, or MULTI pushed) opens the one picked, BACK returns;
 *     DEL twice deletes it, its file too.
 * MON switches the monitor off and on. MULTI moves the pick or scrolls. */
#ifndef BBS_UI_H
#define BBS_UI_H

#include "lvgl.h"

void bbs_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void bbs_ui_update(void);               /* often, while the page is open */
void bbs_ui_closed(void);               /* the page's @root deleted (the monitor goes on) */
void bbs_ui_dial(int steps);            /* MULTI turned */
void bbs_ui_push(void);                 /* MULTI pushed: the message picked opened */
void bbs_ui_setup(void);                /* the page, just built, on its SET view (SET > App Settings) */

#endif
