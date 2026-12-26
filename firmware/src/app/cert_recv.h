/* The radio's side of the certificate web upload (docs/LOGGING_DESIGN.md
 * B5.1). ShackBox's web server (web.c) takes a .p12 from the /cert page ONLY
 * while the operator has the LOAD screen open: a 5-minute window, one file,
 * 16 kB at most, held in RAM and never written to the card. This module is
 * that gate and that one RAM buffer. It names no part of the radio (no
 * driver, no register, no card), so it is pure logic and host-tested
 * (tests/test_cert_recv.c).
 *
 * The passphrase never comes through here: only the file, which is still
 * sealed by the passphrase the ham set in TQSL. The page refuses a
 * passphrase-less file in the browser; the radio checks again (crates/tq8).
 *
 * Times are the radio's millisecond tick (ticks()); the window compares them
 * wrap-safe. The caller passes the time; this module reads no clock.
 */
#ifndef CERT_RECV_H
#define CERT_RECV_H

#include <stdint.h>

#define CERT_RECV_MAX 16384u           /* the most a .p12 may be (B5.1) */
#define CERT_WIN_MS   (5u * 60u * 1000u) /* the window stays open 5 minutes */

/* what cert_recv_offer() tells the web layer to answer */
enum {
    CERT_RECV_OK = 0,                  /* held in RAM; the radio must look at it (204) */
    CERT_RECV_CLOSED,                  /* no window open, or a file is already held (409) */
    CERT_RECV_TOOBIG,                  /* over CERT_RECV_MAX (413) */
    CERT_RECV_EMPTY                    /* nothing in the body (400) */
};

struct cert_recv {
    uint8_t  buf[CERT_RECV_MAX];       /* the file, in RAM only */
    uint32_t len;                      /* bytes held */
    uint32_t deadline;                 /* tick the window shuts; 0 = no window */
    uint8_t  open;                     /* 1 while a window is open for a new file */
    uint8_t  have;                     /* 1 once a file is held, waiting for the radio */
};

/* clear everything, no window */
void cert_recv_init(struct cert_recv *r);

/* the operator opened LOAD NEW > FROM THE WEB PAGE: open a window for one
 * file. Any file held from before is wiped first. */
void cert_recv_open(struct cert_recv *r, uint32_t now);

/* the operator cancelled, or the radio took the file: shut the window and
 * wipe the buffer. */
void cert_recv_close(struct cert_recv *r);

/* 1 if the radio is waiting for a file right now (a window is open, not timed
 * out, and no file is held yet) */
int cert_recv_waiting(const struct cert_recv *r, uint32_t now);

/* a POST /cert/p12 of @len bytes at @body arrived: one of the CERT_RECV_*
 * codes. On CERT_RECV_OK the bytes are copied into the RAM buffer and the
 * window stops taking files. */
int cert_recv_offer(struct cert_recv *r, const uint8_t *body, uint32_t len, uint32_t now);

/* 1 and the held bytes if a file is waiting for the radio, else 0 */
int cert_recv_held(const struct cert_recv *r, const uint8_t **p, uint32_t *len);

/* wipe the RAM buffer (zeros) and shut the window. Call after the radio has
 * copied the file, on a time-out, when the page closes, and before a
 * restart. */
void cert_recv_wipe(struct cert_recv *r);

/* call on a timer: if a window timed out with no file held, shut it. Returns
 * 1 if it just shut a window, else 0. */
int cert_recv_tick(struct cert_recv *r, uint32_t now);

/* seconds left in the window (0 if none open), for the WAITING screen */
uint32_t cert_recv_secs_left(const struct cert_recv *r, uint32_t now);

#endif /* CERT_RECV_H */
