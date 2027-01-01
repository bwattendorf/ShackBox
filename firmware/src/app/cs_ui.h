/* MENU > DV > CS (cs_ui.c): D-STAR's call signs for a call, as stock's CS
 * screen: UR (who for: CQCQCQ, a station, a repeater command), R1 (the
 * access repeater and its module), R2 (its gateway), MY and its note.
 * Each EDIT opens a keyboard of capitals, digits, space and '/'; what is
 * typed is checked by dv_cs.h's rules and saved in the settings (dv_*),
 * or refused with a note saying why. A field not set shows what a header
 * would carry in its place, dimmed (CQCQCQ, DIRECT, My Station's call).
 * CQ sets UR to CQCQCQ; RX>CS lists the last D-STAR calls heard (the RX
 * HISTORY), each to take as UR (the station) or as R1/R2 (its repeater);
 * DIRECT clears R1 and R2 (simplex). Nothing here transmits. */
#ifndef CS_UI_H
#define CS_UI_H

#include "lvgl.h"

/* the page under @root's title bar (@top high); @exit on its return key */
void cs_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void cs_ui_update(void);
void cs_ui_closed(void);
/* EXIT: the keyboard or the RX>CS list closed, 1; 0 if none was open */
int cs_ui_back(void);

/* the settings' field @f (DV_CS_*) into @out (DV_CS_LEN + 1 bytes): as
 * saved, "" not set */
void cs_saved(int f, char *out);
/* @v (as dv_cs_take gives it; "" not set) into the settings' field @f */
void cs_save(int f, const char *v);

#endif
