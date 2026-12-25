/* The P25 reflector link, client side (p25net.c): a thin shim over the
 * Rust session (shackbox_hsnet.h, sbx_p25_*). The hotspot/DV GW task
 * (hotspot.c, hs_net.c) owns the one UDP socket and the clock; it starts
 * the link with our callsign, sends what p25net_step() gives to the
 * reflector (P25 UDP 41000), and hands every datagram to p25net_in().
 *
 * Receive only: a call on the reflector is shown (who is talking, from the
 * caller id, and stream-end), never decoded to audio (the reflector frame
 * body is not described by a published source) and never put on the air.
 * No password. Link state for the page. */
#ifndef P25NET_H
#define P25NET_H

#include <stdint.h>
#include "shackbox_hsnet.h"

#define P25N_PORT    41000
#define P25N_OUT_MAX 11         /* the poll; the unlink is 1 byte */

/* link state for hs_net_link's page: 0 off, 1 linking, 2 linked, 3 waiting */
#define P25N_OFF     0
#define P25N_LINKING 1
#define P25N_LINKED  2
#define P25N_WAITING 3

/* set our callsign (restarts the session only when it changes) and ask the
 * link on/off. "" switches it off; *why is "" when it can go, else the
 * reason. */
void p25net_configure(const char *call, int want, const char **why);
/* a tick: the packet to send into @out (@cap bytes), its length, 0 none */
int p25net_step(uint32_t now, int net_ok, uint8_t *out, int cap);
/* a datagram from the reflector; fills @ev (if not null); its kind */
int p25net_in(uint32_t now, const uint8_t *p, int n, struct sbx_hsn_event *ev);
/* switching off: the unlink into @out (@cap), its length (0 none) */
int p25net_close(uint8_t *out, int cap);
int p25net_state(void);
const char *p25net_why_text(void);
uint32_t p25net_polls(void);

#endif
