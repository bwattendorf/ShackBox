/* MENU > DIGITAL > AIS: ships heard on 161.975 MHz (A) or 162.025 MHz
 * (B), as a list (MMSI, name, position, course and speed, age) or on a
 * radar around the GPS's position. RECEIVE ONLY: while the page is open
 * every keying is refused (ais_rx.h's listener). Opening it puts the
 * radio on the digital modes' receive path on the channel; closing it puts
 * the radio back as it was. See docs/AIS.md. */
#ifndef AIS_UI_H
#define AIS_UI_H

#include "lvgl.h"

void ais_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void ais_ui_update(void);
void ais_ui_dial(int steps);             /* MULTI: the ship picked, or the radar's scale */
int ais_ui_back(void);                   /* 1 if the reader was closed */
void ais_ui_closed(void);

#endif
