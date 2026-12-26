/* Network time for the logbook's time rule (qso_time.c, source 'N'), by
 * SNTP (crates/sntp) over the Wi-Fi chip's UDP. OFF by default; it asks a
 * server only when the operator has named one in their own file on the
 * card and turned it on, at most once an hour, and never a public pool
 * written into the code. The firmware owns the socket and the clock; the
 * crate only builds and reads the 48-byte datagram. Receive only; nothing
 * here keys or tunes.
 *
 * Only qso_net_time is called from a logging path; the rest is the SNTP
 * state machine the Wi-Fi task drives. The policy (off, server-from-file,
 * once-an-hour, build no packet while off) is host-tested with canned
 * replies in test_qso_ntp.c; the real UDP exchange needs a radio. */
#ifndef QSO_NTP_H
#define QSO_NTP_H

#include <stdint.h>

/* The current network UTC as Unix seconds, or 0 when there is none that is
 * fresh enough to stamp a contact. Safe from any task (reads a snapshot). */
uint32_t qso_net_time(uint32_t now_ms);

/* ---- the SNTP policy and state, for the Wi-Fi task and the host test ---- */

#define QSO_NTP_ASK_MS   (60u * 60u * 1000u)   /* at most one ask an hour */
#define QSO_NTP_FRESH_MS (6u * 60u * 60u * 1000u) /* an answer is good this long */
#define QSO_NTP_SERVER_MAX 64                  /* the server name, from the operator's file */

struct qso_ntp_cfg {
    int on;                              /* OFF (0) by default */
    char server[QSO_NTP_SERVER_MAX];     /* the operator's own server; "" = none, never a built-in pool */
};

struct qso_ntp_state {
    struct qso_ntp_cfg cfg;
    int have;                            /* an answer has been taken */
    uint32_t unix_s;                     /* ... its UTC, Unix seconds */
    uint32_t at_ms;                      /* ... the tick it was taken at */
    uint32_t sent_ms;                    /* the last ask's tick (0 = none) */
    int asked;                           /* an ask is in flight / has been made */
    uint64_t sent_tx;                    /* the request's transmit timestamp, to match the reply */
};

/* 1 if an ask may go out now (on, a server set, due by QSO_NTP_ASK_MS). */
int qso_ntp_due(const struct qso_ntp_state *s, uint32_t now_ms);
/* Build the 48-byte request into out[0..cap) for Unix time @now_unix (0 if
 * unknown), marking the ask sent at @now_ms. Returns 48, or -1 when OFF or
 * no server is set (so with SNTP OFF no packet is ever built). */
int qso_ntp_build(struct qso_ntp_state *s, uint32_t now_unix, uint32_t now_ms, uint8_t *out,
                  uint32_t cap);
/* Take a reply datagram: checks it against the ask and (when @gps_unix is
 * non-zero) that it is within a day of GPS, then holds its time. Returns 0
 * and sets the held time, or a negative SBX_SNTP_* code (nothing held). */
int qso_ntp_reply(struct qso_ntp_state *s, const uint8_t *buf, uint32_t len, uint32_t now_ms,
                  int64_t gps_unix);
/* The held network time, or 0 if none is fresh (within QSO_NTP_FRESH_MS). */
uint32_t qso_ntp_time(const struct qso_ntp_state *s, uint32_t now_ms);

/* The Wi-Fi task's SNTP exchange (not yet wired to a socket; see the .c). */
void qso_ntp_poll(void);

#endif
