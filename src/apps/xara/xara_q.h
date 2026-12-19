/* XARA.BIN's link side: a file queue on the card (docs/XARA_APP.md).
 * The smallest way to get data in and out with no PC program: files in
 * \SHACKBOX\XARA (made at start if missing), read and written by the
 * remote task (the card's owner), never while a frame is on the air:
 *   XARA.TXT  the settings, lines KEY=VALUE, edited on a PC:
 *             TARGET=CALL[-SSID]  the station CONNECT calls
 *             MODE=500|2300|2750  HF bandwidth (2300 if not said)
 *   SEND.BIN  bytes to send: in a connected session it is read from the
 *             start, given to the session as it takes them, and renamed
 *             SENT.BIN (an older SENT.BIN deleted) once all are taken
 *   RECV.BIN  every byte received, appended
 * The console's "xara send" and "xara read" are the other way in and
 * out (by USB). A PC link speaking VARA's TCP command and data ports
 * would be a PC program on the USB serial port: not done (docs). */
#ifndef XARA_Q_H
#define XARA_Q_H

#include <stdint.h>
#include "xara.h"

struct xara_q_config {
    char target[XARA_CALL_MAX + 1];     /* "" none */
    int mode;                           /* 500, 2300, 2750 */
};

/* the parsed settings from @text (@n bytes): 0, or -1 nothing usable
 * (the fields left as they were) */
int xara_q_parse(const char *text, int n, struct xara_q_config *c);
/* any task: the settings as last read */
void xara_q_config(struct xara_q_config *c);
/* the remote task: the card open (the folder made, the settings read) */
void xara_q_ready(void);
/* the remote task, every turn */
void xara_q_poll(void);

#endif
