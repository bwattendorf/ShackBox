/* The NXDN reflector link, client side (nxdnnet.c): a thin shim over the
 * Rust session (shackbox_hsnet.h, sbx_nxdn_*). The hotspot/DV GW task
 * (hotspot.c, hs_net.c) owns the one UDP socket and the clock; it starts
 * the link with our callsign and a talk group, sends what nxdnnet_step()
 * gives to the reflector (NXDN UDP 41400), and hands every datagram to
 * nxdnnet_in().
 *
 * Receive only: a call on the reflector is shown (who is talking, from the
 * caller id and talk group, and stream-end), never decoded to audio (the
 * reflector frame body is not described by a published source) and never
 * put on the air. No password. Link state for the page. */
#ifndef NXDNNET_H
#define NXDNNET_H

#include <stdint.h>
#include "shackbox_hsnet.h"

#define NXDNN_PORT    41400
#define NXDNN_OUT_MAX 17        /* the poll / unlink */

/* link state for hs_net_link's page: 0 off, 1 linking, 2 linked, 3 waiting */
#define NXDNN_OFF     0
#define NXDNN_LINKING 1
#define NXDNN_LINKED  2
#define NXDNN_WAITING 3

/* set our callsign and talk group (restarts the session only when either
 * changes) and ask the link on/off. "", no talk group, or a talk group
 * over 65535 switches it off; *why is "" when it can go, else the reason. */
void nxdnnet_configure(const char *call, uint32_t tg, int want, const char **why);
int nxdnnet_step(uint32_t now, int net_ok, uint8_t *out, int cap);
int nxdnnet_in(uint32_t now, const uint8_t *p, int n, struct sbx_hsn_event *ev);
int nxdnnet_close(uint8_t *out, int cap);
int nxdnnet_state(void);
const char *nxdnnet_why_text(void);
uint32_t nxdnnet_polls(void);

#endif
