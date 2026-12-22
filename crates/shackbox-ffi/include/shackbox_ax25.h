/* AX.25 connected mode for ShackBox, in Rust (shackbox-modes,
 * crates/ax25link and crates/shackbox-ffi/src/ax25_if.rs): the link under a
 * packet terminal and a BBS. One link at a time.
 *
 * It shares the APRS modem: frames heard go to the link as well as the APRS
 * parser, and the link's frames go out through the same modulator when
 * sbx_aprs_tx_pending() is polled and the channel is not busy. Call from
 * the task that runs the modes, never from an interrupt. No float or
 * double by value. */
#ifndef SHACKBOX_AX25_H
#define SHACKBOX_AX25_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* setup, while disconnected: 0 or -1 */
int  sbx_ax25_set_call(const char *call);                     /* "W1BAW-1" */
int  sbx_ax25_set_params(int window, int paclen, int n2, int t1_ms, int t3_ms);
int  sbx_ax25_set_extended(int on);                           /* modulo 128 (AX.25 2.2); default 0; 0 or -1 */
int  sbx_ax25_set_xid(int on);                                /* XID negotiation (AX.25 2.2); default 0; 0 or -1 */
int  sbx_ax25_set_srej(int on);                               /* willing to use selective reject; needs XID; default 0 */
int  sbx_ax25_uses_srej(void);                                /* 1 if this link agreed SREJ by XID */
void sbx_ax25_listen(int on);                                 /* accept incoming connects */
void sbx_ax25_set_channel_busy(int busy);                     /* squelch open: hold frames */

/* the link */
int  sbx_ax25_connect(const char *peer, const char *path);    /* path "WIDE1-1" or NULL; 0 or -1 */
void sbx_ax25_disconnect(void);
int  sbx_ax25_send(const uint8_t *data, int n);               /* bytes accepted */
int  sbx_ax25_send_room(void);
int  sbx_ax25_read(uint8_t *out, int max);                    /* bytes received, in order */
int  sbx_ax25_available(void);
int  sbx_ax25_state(void);                                    /* 0 down, 1 connecting, 2 up, 3 closing */
int  sbx_ax25_extended(void);                                 /* 1 if this link runs modulo 128 */
int  sbx_ax25_idle(void);                                     /* all sent bytes acknowledged */
int  sbx_ax25_peer(char *out, int max);                       /* "N0CALL-1"; length or 0 */

/* events: 0 none, 1 connected (we called), 2 connected (they called),
 * 11 closed by us, 12 by them, 13 refused, 14 timed out */
int  sbx_ax25_poll_event(void);

void sbx_ax25_tick(int dt_ms);        /* every 100 ms or so, with the time since the last call */
int  sbx_ax25_has_tx(void);           /* a frame is waiting: poll sbx_aprs_tx_pending() */

#ifdef __cplusplus
}
#endif
#endif
