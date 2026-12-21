/* SET > DV Modes (dvmode_ui.c): a page for each digital voice mode other
 * than D-STAR, its receive filters (modes/dv_filter.h) and what its
 * receiver last heard. DMR's:
 *
 *                              DMR
 *   Colour Code  [ANY] [-] [  1  ] [+] [USE HEARD]
 *   Time Slot    [ANY] [-] [ BOTH] [+] [USE HEARD]
 *   Talk Group   [ANY] [-] [ ANY ] [+] [USE HEARD]
 *   [ TG 91       ] [ Contact -   ] [ CC 1        ] [RX GRP 2]
 *   TX: bench lock on; a PTT sends the fixed TG 91, contact -, CC 1
 *   Private call filter, data, SMS: not yet
 *   Now: receiving DMR; 4 calls played, 12 held back
 *   Heard: CC 1, TS 2, 1234567 > TG 3100
 *   2311 syncs, 5130 bursts, 12 bad EMB, MSE 30
 *                                                        [ return ]
 *
 * ANY lets everything through (the receivers' way before the filters, and
 * the default); - and + step the value, and the MAIN dial steps the one
 * of the row touched last (amber; the first at the start); USE HEARD takes
 * what the receiver last heard. Each change is saved in the settings
 * (dv_*). The others have one filter row each: YSF the DG-ID, P25 the
 * NAC, NXDN the RAN, M17 the CAN.
 *
 * DMR's RX GRP key (receive side): the RX group list, up to three more
 * talk groups heard besides the Talk Group row's (dv_filter.h), typed in
 * the entry apart by SPACE ("-" or nothing: none); a list that is not
 * taken (a letter, a fourth one, out of 1..16777215) is said and the old
 * one kept. With the Talk Group ANY it is kept but idle (shown faint).
 *
 * Transmit's settings (modes/dv_tx.h) have a key each: DMR's talk group,
 * contact (a private call; "-" none, the group call) and colour code;
 * YSF's DG-ID and destination; P25's NAC (hex) and talk group; NXDN's RAN
 * and group; M17's CAN and destination. A touch opens the entry; a value
 * out of the mode's range is refused and said. The line under them says
 * what a PTT sends now: while the mode's bench lock is on (DV_TX_BENCH_*
 * 0, not unlocked from the USB console) the fixed values upstream always
 * sent, whatever is saved; the saved choice once unlocked (in amber). */
#ifndef DVMODE_UI_H
#define DVMODE_UI_H

#include "lvgl.h"

enum { DVMODE_DMR, DVMODE_YSF, DVMODE_P25, DVMODE_NXDN, DVMODE_M17, DVMODE_N };

struct settings;
/* the remote task, the card open: the filters as saved */
void dvmode_ui_load(const struct settings *s);

const char *dvmode_ui_name(int mode);
/* the list's value for @mode: its filters, "all calls" with none */
void dvmode_ui_summary(int mode, char *t, int size);

void dvmode_ui_build(lv_obj_t *root, int top, int mode, void (*exit)(void));
void dvmode_ui_update(void);            /* often, while it is open */
void dvmode_ui_closed(void);            /* @root deleted */
void dvmode_ui_dial(int steps);         /* the MAIN dial: the value picked */

#endif
