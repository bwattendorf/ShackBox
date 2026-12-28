/* The station page's LOOK UP, online (lookup_net.c): QRZ's and HamQTH's
 * callbooks over Wi-Fi with the operator's own login, the card's saved
 * answers in front. docs/LOOKUPS.md.
 *
 * OFF until SET > Function > Call Lookup is turned ON (settings byte 984,
 * exactly LOOKUP_SAVED_ON) and \SHACKBOX\CONFIG\LOOKUP.TXT has a login:
 *
 *     QRZ_USER=...            HAMQTH_USER=...
 *     QRZ_PASSWORD=...        HAMQTH_PASSWORD=...
 *
 * One station at a time, only when LOOK UP is touched: nothing is looked up
 * by itself. QRZ first; HamQTH when QRZ has no login here, refuses it, does
 * not have the call or does not answer. An answer saved less than 30 days
 * ago is shown and nothing is sent.
 *
 * The password: read from the card for a login alone, given to a link whose
 * server the Wi-Fi module checked (net_get.h: no other), then wiped. The
 * session key a login gives stays in RAM until the row is OFF or the radio
 * is. Neither is logged, shown, saved or given to the console; the log's
 * stars (log_secret) cover both passwords besides. No redirect is followed.
 *
 * The remote task does all of it (it owns the card), a step a turn. */
#ifndef LOOKUP_NET_H
#define LOOKUP_NET_H

#include <stdint.h>

#define LOOKUP_SAVED_ON 0x5A            /* settings.lookup_on; anything else OFF */
static inline int lookup_on_of(int saved)
{
    return saved == LOOKUP_SAVED_ON;
}

/* The GUI task: @call asked for. 0 taken (lookup_net_said() from now on), or
 * -1 another one is under way */
int lookup_net_ask(const char *call);
/* any task: how the look-up of @call stands, enum STN_WHY_* (stn_text.h):
 * STN_WHY_ASKING under way, else how it ended; -1 it was not asked */
int lookup_net_said(const char *call);
/* the service's own words for how it ended (QRZ asks that they are shown), 
 * none */
void lookup_net_words(char *out, int size);
/* 1 while the link is wanted: the Heard Map's fetch waits (heard_run.c) */
int lookup_net_busy(void);

/* The GUI task, for SET > Function > Lookup Logins (lookup_ui.c). A user
 * name (@pass 0) or password (1) of service @svc (0 QRZ, 1 HamQTH) into
 * LOOKUP.TXT, its other lines kept: 0 taken (the remote task writes it at its
 * next turn and wipes this copy), -1 the last one is not written yet, or too
 * long. */
int lookup_net_put(int svc, int pass, const char *value);
void lookup_net_look(void);             /* only see which there are */
enum { LOOKUP_PUT_BUSY, LOOKUP_PUT_OK, LOOKUP_PUT_FAILED };
/* how the last of these ended; *@have then: a bit each (lookup_cfg_have) */
int lookup_net_logins(int *have);

/* the remote task, every turn */
void lookup_net_poll(void);
/* the console's "lookup": ON or OFF, which logins there are, the last end.
 * Never a name, a password or a key */
void lookup_net_report(void);

#endif
