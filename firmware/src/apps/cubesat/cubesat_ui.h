/* CUBESAT.BIN's page (cubesat_ui.c), a ShackBox page on the kit's shell
 * (apps/kit/kit_page.h): the carrier's state and audio centre, the frames
 * heard as TNC2 text, and a SATELLITES view that tunes the main receiver
 * in USB to a downlink from \IC-705\SAT\SATS.TXT. Keys: SATS, G3RUH, SAVE,
 * CLEAR and EXIT. Receive only: the page never keys the radio. The gui
 * task, all of it. */
#ifndef CUBESAT_UI_H
#define CUBESAT_UI_H

#include "lvgl.h"

void cubesat_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void cubesat_ui_update(void);
void cubesat_ui_closed(void);
void cubesat_ui_main(int steps);        /* MAIN: scroll the frames, or move the pick */
void cubesat_ui_multi(int steps);       /* MULTI: the centre, or move the pick */
void cubesat_ui_push(void);             /* MULTI pushed: the loop bandwidth, or tune */
int cubesat_ui_back(void);              /* EXIT: 1 if the SATELLITES view closed first */

#endif
