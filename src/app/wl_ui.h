/* MENU > DIGITAL > WINLINK (wl_ui.c, wl_run.h, docs/WINLINK.md): Winlink
 * mail.
 *
 * The list: BOX steps INBOX, OUTBOX, SENT; a row opens the message (READ:
 * DELETE; an inbox reply to the gateway list's request: LIST, its gateways
 * into MENU > DIGITAL > WL GATEWAYS). NEW writes one: TO, SUBJ and TEXT
 * open the keyboard, SEND puts it in the outbox (the GPS's time needed),
 * REQ puts the gateway list's request there instead.
 *
 * ROUTE steps the way to a gateway: the CMS over Wi-Fi (no radio), or an
 * RMS gateway over ARDOP (its call typed). PASS types the Winlink
 * password (kept in RAM only, never on the card or in the log; empty
 * forgets it). CONNECT starts the session (STOP while it runs); over ARDOP
 * that is the operator's ARDOP CONNECT too, through every ARDOP lock (today
 * GEN_TX_BENCH_ARDOP 0: refused, nothing keyed). */
#ifndef WL_UI_H
#define WL_UI_H

#include "lvgl.h"

void wl_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void wl_ui_update(void);
void wl_ui_closed(void);

#endif
