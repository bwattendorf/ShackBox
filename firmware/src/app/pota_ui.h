/* MENU > FIELD > POTA (pota_ui.c): Parks on the Air and Summits on the
 * Air, both sides of the contact, receive and logging only.
 *
 *                              POTA
 *   ACTIVATOR                                            [ POTA  ]
 *   MY PARK [ US-1234        ]   2026-12-17 14:46 UTC    [ACTIVAT]
 *     7 / 10  contacts today (UTC)                       [  LOG  ]
 *             3 more for a valid activation              [ SPOT  ]
 *   14:15 N0CALL     20M  CW
 *   14:12 N1CALL     40M  SSB                            [return ]
 *   Logged to \IC-705\POTA\A261217A.ADI
 *
 * POTA / SOTA switches the program; ACTIVATOR / HUNTER the side.
 * Activator: touch the reference to type it (the form checked: pota.h);
 * LOG asks for their call and logs it with the frequency and mode the
 * radio is on, our reference (MY_SIG_INFO, MY_SOTA_REF) and the UTC
 * time from the GPS; the count is today's (UTC) contacts that count
 * (pota.h's rule), out of 10 (POTA) or 4 (SOTA). SPOT queues a self-spot
 * on the card; sending it over Wi-Fi is phase 2 (docs/POTA_SOTA.md).
 * Hunter: the spot list from the card (POTASPOT.JSN, SOTASPOT.JSN):
 * call, reference, frequency, mode, age; a touch on a spot tunes the
 * receiver to it (pota_tune_to: receive only) and picks it; LOG logs
 * their call with their reference (SIG_INFO, SOTA_REF); READ reads the
 * list again; MORE shows the next rows.
 *
 * Nothing on this page transmits. The return key and EXIT go back to where
 * the page was opened from. */
#ifndef POTA_UI_H
#define POTA_UI_H

#include "lvgl.h"

void pota_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void pota_ui_update(void);              /* often, while the page is open */
void pota_ui_closed(void);              /* the page's @root deleted */

#endif
