/* PROP's page (prop_ui.c): a band-by-hour propagation estimate from the
 * operator's grid to a region (or a typed grid), drawn as a grid of
 * coloured cells (one row a band, one column a UTC hour). An ESTIMATE from
 * crates/propagation (sbx_prop_*, shackbox_prop.h), never measured data:
 * the page says so. The solar numbers (SFI, Kp) are typed in and shown
 * with their age. Receive only: nothing here tunes a transmitter or asks
 * gen_tx; the test tools/test_tx_paths.py stays as strict.
 *
 * On the kit's page shell (apps/kit/kit_page.h): prop_ui_build once, then
 * prop_ui_update every pass of the gui task, prop_ui_closed at the end.
 * The names are what src/apps/pages.mk's PROP_CALLS default expects. */
#ifndef PROP_UI_H
#define PROP_UI_H

#include "lvgl.h"

void prop_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void prop_ui_update(void);
void prop_ui_closed(void);
void prop_ui_main_dial(int steps);      /* MAIN: the region (TO) */
void prop_ui_multi(int steps);          /* MULTI: the SFI, 1 SFU a detent */

/* the console's "prop": one line of the estimate now (receive only) */
void prop_ui_status(char *out, int size);

#endif
