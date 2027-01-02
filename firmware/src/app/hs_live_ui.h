/* DV GW > LIVE (#289): the hotspot watched on one page, over DV GW's own
 * (hotspot_ui.c):
 *
 *   [ saved setups, a touch takes one        ] [SAVED]
 *   map: day and night, us, the callers        UTC, local time
 *   (the one on now with a line to us)         a line a network
 *   what the hotspot does now                  the last calls
 *   CALL   name, place
 *          mode, talk group, network, time, loss
 *   [ RADIO | TERMINAL | HOTSPOT ]  [RPT DIR]  [return]
 *
 * The mode key (hs_live.h) sets LINK and TERM through the functions DV GW's
 * own keys use, RELAY and RF TX in RAM until LINK goes off. HOTSPOT asks first: its frequency, mode
 * and power, and what is missing; START then tunes the radio there, as RPT
 * DIR tunes to a repeater, and leaving HOTSPOT puts back the frequency,
 * mode, shift and tone of before, unless the operator tuned meanwhile.
 * Nothing here asks for a transmission: hs_air.h does, under every rule it
 * had. Opening the page, a call coming in and a setup touched change no
 * switch. */
#ifndef HS_LIVE_UI_H
#define HS_LIVE_UI_H
#include "lvgl.h"
void hs_live_ui_open(lv_obj_t *root, int top, int h);
int hs_live_ui_update(void);            /* the page's tick: 1 it is open (and covers the page under it) */
void hs_live_ui_dial(int steps);        /* the MAIN dial: RPT DIR's list */
int hs_live_ui_back(void);              /* EXIT: 1 it was open: its own list or question closed, else the page */
void hs_live_ui_closed(void);           /* the page under it goes */
const char *hs_live_ui_name(void);      /* "LIVE", for the key that opens it */
#endif
