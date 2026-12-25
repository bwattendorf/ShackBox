/* The DISPLAY page (display_ui.c), SET > Display, and the gui task's
 * part of its settings (display.h).
 *
 *                            DISPLAY
 *   LCD Backlight     [ AUTO ] [ - ]  50%  [ + ]
 *   Screen Saver      [ OFF | 15min | 30min | 60min ]
 *   Start screen      [ ON ] [ OFF ]
 *   Start-up Morse    [ ON ] [ OFF ] [ HAPPY HOLIDAYS DE W1BAW ]
 *   Theme             [ < ]  Classic  [ > ] [ EDIT ]
 *   Meter Peak Hold   not yet
 *   Opening Message   not yet
 *   Now: 38%, light sensor 312
 *                                               [ return ]
 *
 * AUTO is the stock firmware's automatic backlight (lcd_auto_backlight);
 * - and + leave it for a fixed level, 10 % a step. The screen saver turns
 * the backlight off after that long with no key, dial or touch, never
 * while transmitting; the first input after only lights it again. Both
 * kept in the settings (lcd_light, saver_min). Start-up Morse: the
 * greeting played at power-up from Dec 24 to Jan 1 (app/startup_cw.h), its
 * text a key that opens a keyboard ({MYCALL}: SET > My Station's call). */
#ifndef DISPLAY_UI_H
#define DISPLAY_UI_H

#include "lvgl.h"
#include "input.h"

void display_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void display_ui_update(void);           /* often, while it is open */
void display_ui_closed(void);           /* @root deleted */
/* the theme editor (Theme's EDIT): the MAIN dial changes the colour's
 * channel picked, MULTI picks the role */
void display_ui_dial(int steps);
int display_ui_multi(int counts);       /* 1 if taken (the editor open) */
/* EXIT: Start-up Morse's keyboard closed, 1; 0 if none was open */
int display_ui_back(void);

/* the gui task: every 0.1 s, the backlight as the settings say */
void display_ui_tick(void);
/* the gui task: every input first; 1 when it only woke the screen (drop it) */
int display_ui_input(const struct input_event *e);

#endif
