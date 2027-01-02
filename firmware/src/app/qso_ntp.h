/* Network time (SNTP, crates/sntp) over the Wi-Fi: SET > Time Set > NTP
 * Function (ntp_ui.h). OFF by default, and no server is chosen for the owner:
 * with it OFF, or with none chosen, no packet is ever built and no name looked
 * up. What a server answers goes to rtos/ontime.h, which says what it may be
 * used for (after the GPS, before a PC's time), to the clocks (utc_clock.h) and
 * the logbook (qso_time.c, source 'N'). Nothing here keys or tunes.
 *
 * NTP IS NOT AUTHENTICATED. An answer must match the question (from the
 * address and port asked, our 64 random bits in it: wifi/udp_ntp.h), be a
 * server's, of version 3 or 4, in step with a reference, of a date after this
 * firmware was built and, while the GPS has the time, within a day of it. That
 * keeps out accidents and guesses, not somebody who can change the network's
 * traffic: what must be right against that asks the GPS alone.
 *
 * HOW OFTEN. One question when Wi-Fi has joined, then one an hour
 * (QSO_NTP_ASK_MS). No answer: again after 30 s, doubled each time, to an hour
 * at most. An answer too slow for the slots: twice more, 5 minutes apart, then
 * hourly. Whatever is switched meanwhile: never under 16 s apart and never
 * over 12 in an hour. A server that says RATE is asked half as often from then
 * on; one that says DENY or RSTR not any more until the radio starts again.
 * That is inside what the operators of the servers on the list ask for
 * (docs/SERVICES.md): NIST one in 4 s at most, NICT 20 an hour.
 *
 * THE ERROR of an answer: the server had the question somewhere within the
 * round trip, so half of it (the server's own time taken off), plus the
 * server's distance from its reference (half the root delay and the root
 * dispersion), plus the ticks' step.
 *
 * The policy is host-tested with made-up answers (tests/test_qso_ntp.c), the
 * exchange on a pretended Wi-Fi module (tests/test_udp_ntp.c). */
#ifndef QSO_NTP_H
#define QSO_NTP_H

#include <stdint.h>

/* The current network UTC as Unix seconds, or 0 when there is none that is
 * fresh enough to stamp a contact. Safe from any task. */
uint32_t qso_net_time(uint32_t now_ms);

/* ---- the SNTP policy and state, for the remote task and the host test ---- */

#define QSO_NTP_ASK_MS   (60u * 60u * 1000u)   /* one ask an hour */
#define QSO_NTP_FRESH_MS (6u * 60u * 60u * 1000u) /* an answer is good for the logbook this long (ONTIME_NET_MS) */
#define QSO_NTP_SERVER_MAX 64                  /* the server's name with its end */
#define QSO_NTP_RETRY_MS 30000u                /* after no answer: this, doubled each time */
#define QSO_NTP_AGAIN_MS (5u * 60u * 1000u)    /* after one too slow for the slots ... */
#define QSO_NTP_AGAIN_N  2                     /* ... so many times */
#define QSO_NTP_GAP_MS   16000u                /* between any two, whatever was switched (RFC 4330: over 15 s) */
#define QSO_NTP_HOUR_N   12                    /* in an hour, whatever was switched */
#define QSO_NTP_SLOW_MAX 4                     /* RATE: every 2, 4, 8, 16 hours */
#define QSO_NTP_DIST_MS  1500u                 /* a server further than that from its reference is not in step */

/* the last ask's end */
enum qso_ntp_why {
    QSO_NTP_WHY_NONE,                          /* none yet, or an answer taken */
    QSO_NTP_WHY_NO_WIFI, QSO_NTP_WHY_NO_NAME, QSO_NTP_WHY_NO_ANSWER,
    QSO_NTP_WHY_REFUSED,                       /* DENY, RSTR: not asked any more */
    QSO_NTP_WHY_BAD                            /* an answer not to be used */
};

struct qso_ntp_cfg {
    int on;                              /* OFF (0) by default */
    char server[QSO_NTP_SERVER_MAX];     /* the owner's choice; "" = none, never one of ours */
};

struct qso_ntp_state {
    struct qso_ntp_cfg cfg;
    int have;                            /* an answer has been taken */
    uint32_t unix_s;                     /* ... its UTC, Unix seconds */
    int64_t unix_ms;                     /* ... to the ms */
    uint32_t at_ms;                      /* ... the tick it was taken at */
    uint32_t err_ms;                     /* ... how far off it can be */
    uint32_t sent_ms;                    /* the last ask's tick (0 = none) */
    int asked;                           /* an ask is in flight / has been made */
    uint64_t sent_tx;                    /* the request's transmit timestamp, to match the reply */
    uint32_t wait_ms;                    /* the next ask so long after the last; 0: QSO_NTP_ASK_MS */
    uint8_t fails;                       /* asks in a row without an answer */
    uint8_t again;                       /* asks again for a better one */
    uint8_t slow;                        /* RATE: the hour doubled so often */
    uint8_t stopped;                     /* DENY, RSTR */
    uint8_t why;                         /* QSO_NTP_WHY_* */
};

/* 1 if an ask may go out now (on, a server set, not refused, its wait over). */
int qso_ntp_due(const struct qso_ntp_state *s, uint32_t now_ms);
/* Build the 48-byte request into out[0..cap) for Unix time @now_unix (0 if
 * unknown), marking the ask sent at @now_ms. Returns 48, or -1 when OFF or
 * no server is set (so with SNTP OFF no packet is ever built). */
int qso_ntp_build(struct qso_ntp_state *s, uint32_t now_unix, uint32_t now_ms, uint8_t *out,
                  uint32_t cap);
/* Take a reply datagram that came at @now_ms to the ask of s->sent_ms: checks
 * it against the ask and (when @gps_unix is non-zero) that it is within a day
 * of GPS, then holds its time and error. Returns 0 and sets the held time, or
 * a negative SBX_SNTP_* code (nothing held). */
int qso_ntp_reply(struct qso_ntp_state *s, const uint8_t *buf, uint32_t len, uint32_t now_ms,
                  int64_t gps_unix);
/* After an ask: when the next one is due. _took: an answer taken, good enough
 * for the slots or not; _failed: @why, and for a kiss of death its @kiss
 * (SBX_SNTP_KISS_*; -1 none) */
void qso_ntp_took(struct qso_ntp_state *s, int slots);
void qso_ntp_failed(struct qso_ntp_state *s, int why, int kiss);
/* The held network time, or 0 if none is fresh (within QSO_NTP_FRESH_MS). */
uint32_t qso_ntp_time(const struct qso_ntp_state *s, uint32_t now_ms);

/* the remote task, every round: the settings followed, the asks made and
 * their answers taken */
void qso_ntp_poll(void);

/* ---- for the page (ntp_ui.h), the gui task ---- */

struct qso_ntp_status {
    int on;
    char server[QSO_NTP_SERVER_MAX];
    int why;                             /* QSO_NTP_WHY_* of the last ask */
    int have;                            /* the network's time is kept (ontime.h) */
    uint32_t age_s;                      /* ... since the last answer used */
    int slots;                           /* ... and is good for the slots now */
};
void qso_ntp_status(struct qso_ntp_status *s);
/* ON or OFF; @server (0: as it is) chosen, or typed: made small letters. 0, or -1 not a
 * server's name: nothing changed */
int qso_ntp_set(int on, const char *server);
/* the list a server is chosen from: its name, or 0 past the last. Public
 * servers whose operators' own pages allow it (docs/SERVICES.md says what each
 * asks for). Never pool.ntp.org: it wants a zone of its own from a maker */
const char *qso_ntp_listed(int i);

#endif
