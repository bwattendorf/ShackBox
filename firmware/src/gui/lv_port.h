/* LVGL on the IC-705's LCD (lv_port.c). */
#ifndef LV_PORT_H
#define LV_PORT_H

#include "lvgl.h"

/* lv_init() and the display; then lcd_on((const void *)FB) shows it */
lv_display_t *lv_port_init(void);
uint32_t lv_port_flush_ms(void);        /* time spent copying to the LCD */
/* the touch panel for LVGL, from the app's input events: in the task that
 * calls lv_timer_handler() */
void lv_port_touch(int pressed, int x, int y, int hand);
/* in an LVGL event: the touch it comes from was made on the panel, all of
 * it, by a hand (@hand above); 0 for one from the console, the web page or
 * the network ("ui touch"), or partly so */
int lv_port_hand(void);

#endif
