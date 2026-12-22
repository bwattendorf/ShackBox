/* Several AX.25 connected-mode links at once for ShackBox, in Rust
 * (shackbox-modes, crates/ax25link/src/switch.rs and
 * crates/shackbox-ffi/src/axsw_if.rs): what a BBS or a terminal with more
 * than one caller needs. Four links.
 *
 * Frames are routed by the sender's address: a link already talking to that
 * station gets them, otherwise the first free link, and a caller beyond the
 * last link is told "busy" (DM). Frames to send are taken from the links in
 * turn. Like shackbox_ax25.h it shares the APRS modem: poll
 * sbx_aprs_tx_pending(). Use the single link (shackbox_ax25.h) OR this, not
 * both: both would answer the same connect request. Not wired into the BBS
 * yet. Call from the task that runs the modes, never from an interrupt. No
 * float or double by value. */
#ifndef SHACKBOX_AXSW_H
#define SHACKBOX_AXSW_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int  sbx_axsw_links(void);                                    /* 4 */

/* setup for every link, while all are disconnected: 0 or -1 */
int  sbx_axsw_set_call(const char *call);                     /* "W1BAW-1" */
int  sbx_axsw_set_params(int window, int paclen, int n2, int t1_ms, int t3_ms);
int  sbx_axsw_set_extended(int on);                           /* modulo 128 (AX.25 2.2); default 0; 0 or -1 */
int  sbx_axsw_set_xid(int on);                                /* XID negotiation (AX.25 2.2); default 0; 0 or -1 */
int  sbx_axsw_set_srej(int on);                               /* willing to use selective reject; needs XID; default 0 */
void sbx_axsw_listen(int on);
void sbx_axsw_set_channel_busy(int busy);

/* a link i = 0..3 */
int  sbx_axsw_connect(const char *peer, const char *path);    /* link number, or -1 */
void sbx_axsw_disconnect(int i);
int  sbx_axsw_send(int i, const uint8_t *data, int n);        /* bytes accepted */
int  sbx_axsw_send_room(int i);
int  sbx_axsw_read(int i, uint8_t *out, int max);
int  sbx_axsw_available(int i);
int  sbx_axsw_state(int i);                                   /* 0 down, 1 connecting, 2 up, 3 closing, -1 bad i */
int  sbx_axsw_idle(int i);
int  sbx_axsw_peer(int i, char *out, int max);                /* "N0CALL-1"; length or 0 */
int  sbx_axsw_in_use(void);

/* events from any link: 0 none, 1 connected (we called), 2 connected (they
 * called), 11 closed by us, 12 by them, 13 refused, 14 timed out; *link
 * gets the link number (may be NULL) */
int  sbx_axsw_poll_event(int *link);

void sbx_axsw_tick(int dt_ms);
int  sbx_axsw_has_tx(void);

#ifdef __cplusplus
}
#endif
#endif
