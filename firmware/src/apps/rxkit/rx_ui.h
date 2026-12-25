/* The receive-only card apps' screen parts (rx_ui.c): the style of XARA's
 * and HamClock's (apps/xara/xara_app.c): a title line, lines of text, a
 * row of keys along the bottom, on the kit's dark screen. Pure LVGL. */
#ifndef RXKIT_RX_UI_H
#define RXKIT_RX_UI_H

#include "lvgl.h"

#define RX_UI_W     480
#define RX_UI_H     272
#define RX_UI_KEY_H 40
#define RX_UI_KEYS_Y (RX_UI_H - RX_UI_KEY_H - 4)

#define RX_UI_FG    0xE8ECF4                    /* text */
#define RX_UI_DIM   0x8890A0                    /* second lines, notes */
#define RX_UI_CYAN  0x7FD1FF                    /* state */
#define RX_UI_GREEN 0x60FF80                    /* RX */
#define RX_UI_AMBER 0xFFD060                    /* an alert, a warning */

/* a label on @p in @font and @colour at @x, @y; @w > 0 its width, cut with dots */
lv_obj_t *rx_ui_label(lv_obj_t *p, const lv_font_t *font, uint32_t colour, int x, int y, int w);
/* @n keys along the bottom of @scr, @names; @cb with the key's index as user data;
 * the keys into @out (n of them) */
void rx_ui_keys(lv_obj_t *scr, const char *const *names, int n, lv_event_cb_t cb, lv_obj_t **out);
/* key @k's text */
void rx_ui_key_text(lv_obj_t *k, const char *t);

#endif
