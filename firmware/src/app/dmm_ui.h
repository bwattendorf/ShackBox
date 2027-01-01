/* The DMM page (dmm_ui.c), MENU > TOOLS > DMM: a Bluetooth multimeter
 * read through a Wi-Fi bridge (dmm.h, docs/DMM.md). Receive only.
 *
 *                               DMM
 *   VDC   OW18E   AUTO                               [ HOLD  ]
 *    12.345 V                                        [ RESET ]
 *                                                    [ LOG   ]
 *   Bridge 192.168.4.1:7060: OK                      [ ALARM ]
 *   MIN 12.01 V  MAX 12.40 V  AVG 12.20 V  n 812     [HI][LO ]
 *   ALARM ON  HI 13.80 V  LO 11.50 V
 *   LOG ON  \IC-705\DMM\20261216.CSV  120 rows
 *   +--------------------------------------------+   [return ]
 *   | the last 2 minutes                          |
 *   +--------------------------------------------+
 *
 * HOLD freezes what is shown (the poll, the log and the alarm go on);
 * RESET starts min/max/mean again; LOG writes a row a second to the
 * card; ALARM on or off; HI or LO picks the limit the MAIN dial moves
 * (set to the reading when it had none), a touch again or EXIT lets it
 * go, a long touch clears it. The alarm rings on the way out: the
 * readout flashes red and a note says so; with the page closed, a
 * bubble over the scope. */
#ifndef DMM_UI_H
#define DMM_UI_H

#include "lvgl.h"

/* the page in @root (under its title bar, @top high); @exit for its
 * return key */
void dmm_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void dmm_ui_update(void);               /* often, while it is open */
void dmm_ui_closed(void);               /* @root deleted */
void dmm_ui_dial(int steps);            /* MAIN: the limit picked */
int dmm_ui_back(void);                  /* EXIT: 1 if it let a limit go (the page stays) */
/* often, page open or not: the alarm's bubble over the scope */
void dmm_ui_tick(void);

#endif
