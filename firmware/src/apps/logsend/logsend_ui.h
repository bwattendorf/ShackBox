/* LOG SEND (LOGSEND.BIN): the CERTIFICATES screens (docs/LOGGING_DESIGN.md
 * B5.4) as a card app on the kit's page (apps/kit/kit_page.h). The operator
 * loads their own LoTW certificate (the ham's .p12 from TQSL) onto the
 * card, sealed under a passphrase; the list shows what is loaded. Sending
 * the log is a later job (cloud/b4-log-upload); this app only loads and
 * keeps certificates. Receive side only: nothing here keys, tunes or asks
 * gen_tx, and it never contacts the ARRL or any service.
 *
 * Driven by the pure logic modules: cert_logic (the file messages and the
 * dates), cert_flow (the confirm warnings, the list rows and the renewal
 * note), cert_recv (the web upload window), cert_store + cert_store_card
 * (the \SHACKBOX\CONFIG\TQ8 store), and the tq8 library (the .p12 reader
 * and the seal). Made-up certificates only in tests. */
#ifndef LOGSEND_UI_H
#define LOGSEND_UI_H

#include "lvgl.h"

void logsend_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void logsend_ui_update(void);
void logsend_ui_closed(void);
int logsend_ui_back(void);              /* EXIT: 1 if a screen of its own closed first */

/* the console's "logsend": one line of what is loaded (receive only) */
void logsend_ui_status(char *out, int size);

#if SIM
/* simulator only (never in a radio build): inject a made-up candidate file to
 * screenshot the deeper LOAD screens without a card or web server.
 *   kind 0: a good .p12 -> straight to CONFIRM (step 4)
 *   kind 1: a .tq6       -> the "not the right file" screen (step 2)
 *   kind 2: a good .p12 from the card -> the password keyboard (step 3) */
void logsend_ui_demo(int kind);
#endif

#endif /* LOGSEND_UI_H */
