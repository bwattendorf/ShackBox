/* MENU 2 > DIGITAL > JS8 (js8_go.c): JS8 is a card app, APPS\JS8.BIN
 * (apps/js8/js8_app.c, docs/APPS.md), because its receiver needs 0.2 to
 * 1.6 MB and APP.BIN cannot spare that (measured: JS8 inside APP.BIN left
 * it 50,112 bytes past the end of its RAM). This page says so and START
 * hands the radio over to it, as MENU > DIGITAL > APPS's START does (the
 * file checked whole first; apps.c); EXIT in JS8 brings ShackBox back on
 * this page. Nothing here transmits. */
#ifndef JS8_GO_H
#define JS8_GO_H

#include "lvgl.h"
#include "sd_paths.h"

#define JS8_GO_FILE SDP_APP_JS8         /* in the card's APPS folder */

void js8_go_build(lv_obj_t *root, int top, void (*exit)(void));
void js8_go_update(void);               /* often, while the page is open: a refusal shown */
void js8_go_closed(void);

#endif
