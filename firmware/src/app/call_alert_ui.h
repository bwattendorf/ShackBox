/* Call alert on the screen (call_alert_ui.c): somebody called my call sign or
 * my ID in a digital voice mode (call_alert.h says when that is so).
 *
 *   the note    for 15 s at the top of whatever page is open: who, the mode,
 *               when, "ENC" for an encrypted one; a touch opens the caller's
 *               station page (stn_ui.h)
 *   the beep    in the speaker, at the volume (alert_tone.h); NO BEEP: none
 *   the mark    "CALL" on the status bar while a call is not seen yet; a
 *               touch opens
 *   the list    CALLS TO YOU: the last CA_N callers, how often each called;
 *               a touch on one opens its station page. Also from QUICK in
 *               the digital voice modes. In RAM: gone at power off (the RX
 *               HISTORY keeps every call)
 *
 * Calls off the air and over the hotspot's network alike, as they come to
 * the call display (call_rx.h), and what only dv_call_paged() tells of.
 * While the radio sends, the note and the beep wait. SET > Function > Call
 * Alert: ON, NO BEEP, OFF. NEVER TRANSMITS and never answers a call, also
 * where a mode's standard has the radio answer by itself. The GUI task. */
#ifndef CALL_ALERT_UI_H
#define CALL_ALERT_UI_H

#include "call_rx.h"
#include "input.h"

void call_alert_rx(const struct call *c, uint32_t hz);  /* the call now, or one that ended; often */
void call_alert_update(uint32_t hz);    /* every turn of the screen, after those */
struct ca_state;
void call_alert_list(struct ca_state *out);              /* the GUI task: a copy of the list */
void call_alert_open(void);             /* CALLS TO YOU, at the next update */
int call_alert_input(const struct input_event *e);      /* 1 taken: the list is open */
/* SET > Function's row: its value, and a touch on it */
const char *call_alert_set_name(int saved);
void call_alert_say(void);              /* the console's "call": the list */

#endif
