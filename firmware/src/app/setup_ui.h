/* SET > Setup Wizard (setup_ui.c): the first-run setup wizard's page, its
 * rules in setup_wiz.h. A screen at a time under the title bar: what it
 * is about, what the radio holds, a key or two to fill in what is
 * missing, and BACK / SKIP / NEXT (FINISH on the last).
 *
 * The call and grid are typed in SET > My Station, the Wi-Fi network and
 * its password in SET > WLAN Set: EDIT and WLAN SET hand over to that
 * page (@open), whose return key (and EXIT) comes back to the wizard's
 * screen (menu_ui.c). The wizard has no text field of its own: no
 * password is typed, shown or logged here, and WIFI.TXT is never read.
 *
 * FINISH, SKIP, and EXIT (back to SET) mark it seen (settings byte 939,
 * SETUP_DONE_SAVED); a hand-over does not. */
#ifndef SETUP_UI_H
#define SETUP_UI_H

#include <stdint.h>
#include "lvgl.h"
#include "menu_nav.h"

/* the page under @root's title bar (@top high). @exit: closed, to the
 * radio's screen (FINISH, SKIP); @open(p): hand over to page @p (P_STATION,
 * P_WLAN). @resume: back from a hand-over, on the screen it left;
 * else from the first screen, with what the radio holds now. */
void setup_ui_build(lv_obj_t *root, int top, void (*exit)(void), void (*open)(enum page p), int resume);
void setup_ui_update(void);
void setup_ui_closed(void);

/* the gui task, every 100 ms (app/main.c): @now ms since the start. Once a
 * power-up: when the radio is up, its region decided and the settings read
 * (setup_wiz_at_start), the wizard opened as `ui open` would; a menu open
 * then is waited for, for SETUP_WAIT_MS at most, then left for the next
 * start. Nothing at all once the wizard was seen. */
#define SETUP_SETTLE_MS 3000            /* after the radio is up: the start screen gone */
#define SETUP_WAIT_MS   120000
void setup_ui_poll(uint32_t now);

#endif
