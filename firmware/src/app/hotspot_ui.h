/* MENU > DV > DV GW (hotspot_ui.c): the receive-only D-STAR hotspot's page
 * (hotspot.h), MENU > DV's "DV GW" tile.
 *
 *                            HOTSPOT
 *   LINK   LINKED  XRF012 C                         [ LINK ON ]
 *          xrf012.xreflector.net 192.0.2.7          [ XRF012  ]
 *   HEARD  W1AW /ID51            UR CQCQCQ          [ MOD C   ]
 *          RPT1 XRF012 C   RPT2 XRF012 G            [ HOST    ]
 *          MSG hello
 *   RECENT 12:34:56  W1AW        12 s
 *   TX locked (bench check first)
 *   Receive only: ...                               [ return  ]
 *
 * LINK starts and ends the link (it needs My Call, SET > My Station);
 * the reflector key opens a keyboard for "XRF" and three digits; MOD
 * steps the module A..Z; HOST a keyboard for a host name or an IPv4
 * address (empty: the reflector's line in REFLECT.CSV, refl_list.h, else
 * its old xreflector.net name). Nothing on the
 * page transmits: there is no PTT, no reply, no voice sent. */
#ifndef HOTSPOT_UI_H
#define HOTSPOT_UI_H

#include "lvgl.h"

/* the page under @root's title bar (@top high); @exit on its return key */
void hotspot_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void hotspot_ui_update(void);
void hotspot_ui_closed(void);
/* the MAIN dial, @steps detents: SETUP's LIST moves (else nothing) */
void hotspot_ui_dial(int steps);
/* EXIT: the keyboard closed, 1; 0 if none was open */
int hotspot_ui_back(void);
/* the page, just built, on its SETUP (SET > App Settings, DV's SETTINGS:
 * menu_nav.h), and whether SETUP is open (the LIST and a keyboard over it
 * count): the menu leaves the page when it closes */
void hotspot_ui_setup(void);
/* LIVE's line (hs_live_ui.c), in this page's words: the link, Terminal's
 * state with its colour, what goes on the air or why the last call did not */
struct hs_status;
void hotspot_ui_link_line(char *t, int size, const struct hs_status *s);
int hotspot_ui_again_line(char *t, int size, const struct hs_status *s);        /* "REASON; again in 30 s": 1, or 0 not so */
uint32_t hotspot_ui_term_line(char *t, int size, const struct hs_status *s);
void hotspot_ui_rf_line(char *t, int size, const struct hs_status *s, int rf_tx);
int hotspot_ui_in_setup(void);

#endif
