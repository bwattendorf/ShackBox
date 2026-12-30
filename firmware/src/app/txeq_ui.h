/* The TX EQ page (SET > Tone Control/TBW > TX EQ; tx_eq.h): ten bars, touch
 * one, then its gain, frequency and Q. It changes settings and keys nothing. */
#ifndef TXEQ_UI_H
#define TXEQ_UI_H
#include "lvgl.h"
void txeq_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void txeq_ui_update(void);
void txeq_ui_closed(void);
#endif
