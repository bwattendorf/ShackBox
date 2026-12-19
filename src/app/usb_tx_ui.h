/* MENU > DIGITAL > PC TX (usb_tx_ui.c, app/usb_tx.h): the PC's sound
 * through the radio's USB sound card on the air. TRANSMIT (the
 * operator's touch, Transmit ON, USB or LSB) keys one transmission: it
 * ends when the PC goes quiet, at full scale, with no level to watch, on
 * STOP (the same key) or when the page closes. Shows on the air or not,
 * the PC's level, and the bench lock. NOT BENCH-TESTED, locked, and off
 * at compile time with the ARM's transmit audio (usb_tx.h). */
#ifndef USB_TX_UI_H
#define USB_TX_UI_H

#include "lvgl.h"

void usb_tx_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void usb_tx_ui_update(void);
void usb_tx_ui_closed(void);

#endif
