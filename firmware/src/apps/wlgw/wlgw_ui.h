/* MENU > PACKET > WL GW (wlgw_ui.c, wlgw_run.h, docs/WINLINK.md):
 * Winlink's gateways, the nearest first (the GPS's position, else your
 * grid), with the distance, the bearing, the mode and the list's age.
 * A row TUNEs the receiver to its dial frequency (USB data, or FM): it
 * never keys. BAND and MODE filter the list. REFRESH fetches it over
 * Wi-Fi with your own Winlink API key; IMPORT reads WLGW.JSN from the
 * card; SETUP types the key (masked, saved in WINLINK.TXT, never shown
 * again) and sets the automatic refresh (OFF by default; then once in
 * REFRESH_HOURS, 24 by default, while this page is open, over Wi-Fi). */
#ifndef WLGW_UI_H
#define WLGW_UI_H

#include "lvgl.h"

void wlgw_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void wlgw_ui_update(void);
void wlgw_ui_closed(void);
int wlgw_ui_back(void);                 /* EXIT: 1 if the key's keyboard or the SETUP view closed first */
const char *wlgw_ui_page_name(void);    /* "WLGW" / "WLGW SETUP" for the self-test (app_def.page_name) */
void wlgw_ui_setup(void);               /* the page on its SETUP view (kit_page.h setup) */
int wlgw_ui_in_setup(void);             /* 1 while it is shown */

#endif
