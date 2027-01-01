/* The HOME page (home_ui.c), MENU > TOOLS > HOME: DTMF codes heard on
 * the receive audio set off home-automation actions over Wi-Fi (home.h).
 *
 * The state (OFF; ON listening; ON but not on HOME.CSV's #freq; LOCKED
 * and for how long), the last digits heard (the PIN's as x), the last
 * action and what came of it (or what is wrong with HOME.CSV), the codes'
 * names (a touch picks one for TEST), the last attempts, and the warning
 * that DTMF goes out in the clear. Keys: ON/OFF (off at power-on, not
 * kept), TEST (the picked code's action now, without DTMF: the network
 * part at the bench), RELOAD (HOME.CSV read again), return.
 *
 * Opening the page the first time takes the memory and reads HOME.CSV;
 * the task starts at the first ON or TEST. ON goes on with the page
 * closed. Receive only. */
#ifndef HOME_UI_H
#define HOME_UI_H

#include "lvgl.h"

void home_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void home_ui_update(void);              /* often, while the page is open */
void home_ui_closed(void);              /* the page's @root deleted (listening goes on if ON) */

#endif
