/* MENU > DV > DR (dr_ui.c): D-STAR's DR mode, as stock's DR screen.
 *
 *   FROM  N0RPT  B  Club 2m  145.250  -0.6 MHz            (what R1 is now)
 *     DIRECT (simplex)
 *     Club 2m      N0RPT  B   145.2500  -0.600   12 km    (RPT.CSV's DV
 *     ...                                                  repeaters)
 *   [USE] [GW CQ]     TO: [CQ] [CALL] [LINK] [UNLINK] [ECHO] [INFO]
 *   UR CQCQCQ   R1 N0RPT  B   R2 N0RPT  G
 *   RX  K1ABC  via N0RPT  B   145.250   (the last D-STAR call heard)
 *   TX: Transmit OFF (SET > Function > Transmit)
 *
 * FROM: DIRECT or a DV repeater of RPT.CSV (MENU > DV > DV MEMORY's file,
 * rpt_file.h), nearest first with a GPS fix; a touch or MULTI picks a row, USE takes it: R1/R2 set, UR to CQCQCQ, the receiver
 * tuned to its output in DV. TO: CQ (local CQ), GW CQ (gateway CQ to the
 * picked row's repeater), CALL (a station: typed, the last heard
 * offered), LINK (a reflector, typed "REF001C"), UNLINK, ECHO, INFO; each
 * built by the library (sbx_dstar_route) and saved as MENU > DV > CS's fields.
 * Nothing on the page transmits: the mic's PTT does, through tx_guard,
 * and a repeater with an input offset is locked until its bench check (dr.h dr_tx_block):
 * the TX line says so. The view's buffer is lent from the heap while the
 * page is open. */
#ifndef DR_UI_H
#define DR_UI_H

#include "lvgl.h"

void dr_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void dr_ui_update(void);                /* often, while it is open */
void dr_ui_closed(void);                /* @root deleted: the buffer back */
void dr_ui_dial(int steps);             /* MULTI: the row picked */
/* the text for a dr_tx_block() answer (the radio screen's note) */
const char *dr_ui_tx_text(int why);
/* 1 if @s is one of dr_ui_tx_text()'s texts (radio_ui.c shows it whole) */
int dr_ui_is_tx_text(const char *s);
/* radio_tx_check's part for D-STAR (menu_ui_tx_missing): why a call
 * with the saved route may not go at @hz, 0 if it may */
const char *dr_ui_tx_missing(uint32_t hz, int src);

#endif
