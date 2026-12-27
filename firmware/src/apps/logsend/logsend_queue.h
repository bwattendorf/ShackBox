/* The LOG SEND upload queue (docs/LOGGING_DESIGN.md C3): the pure policy
 * that decides whether a contact may go to a log service now, and the
 * append-only LOG.STA journal that holds each (contact, revision, service)
 * state so nothing is ever sent twice and a power cut leaves a safe state.
 *
 * It is the brain of "the sending part": no LVGL, no FFI, no card and no
 * network here (the screens drive it, a kit vtable does the TLS POST and
 * the tq8 FFI builds and signs). So it is host-tested on a RAM buffer and a
 * scripted fake server (tests/test_logsend_queue.c), and ports with the
 * radio. Nothing here keys, tunes or asks to transmit (C4.1 Transmit).
 *
 * Secrets never reach this module: it takes only whether a login/key is
 * set and whether the link is a CHECKED TLS link, never the secret itself,
 * so nothing it writes to LOG.STA or a log line can leak one (C3 Secrets).
 */
#ifndef LOGSEND_QUEUE_H
#define LOGSEND_QUEUE_H

#include <stdint.h>

/* The log services, in the order SEND works them: LoTW's file first, then
 * the others one contact a request (C3). LSVC_N is the count. */
enum {
    LSVC_LOTW = 0,
    LSVC_QRZ,
    LSVC_EQSL,
    LSVC_CLUBLOG,
    LSVC_HAMQTH,
    LSVC_WAVELOG,
    LSVC_N
};

/* A contact's path (C2.4). Anything but DIRECT is "log only": never to an
 * award service by default, never to LoTW at all. */
enum {
    LS_PATH_DIRECT = 0,
    LS_PATH_RPT,       /* through a repeater */
    LS_PATH_INTERNET,  /* a hotspot / talk group */
    LS_PATH_ECHO,      /* EchoLink */
    LS_PATH_IRLP       /* IRLP */
};

/* The state of one (contact, revision, service) in LOG.STA (C3). The STOP
 * and CLEAR records are service-level, not per contact (bad-login latch). */
enum {
    LSQ_WAITING = 0,   /* not sent yet */
    LSQ_SENT,          /* the request went out; the answer is not in yet
                        * (written BEFORE the request, so a cut leaves this) */
    LSQ_DONE,          /* the service took it (written AFTER a good answer) */
    LSQ_REFUSED,       /* the service said no for this contact (its words) */
    LSQ_HELD,          /* our own reason (a path, no time, no certificate) */
    LSQ_STOP,          /* service-level: a bad login/key/block stopped it */
    LSQ_CLEAR,         /* service-level: the operator reopened its page */
    LSQ_CONFIRMED,     /* the service says the other station confirmed it (never ours to write) */
    /* this app's own, in LOG.STA's G lines and in no S line: */
    LSQ_SIGNED,        /* in a signed file on the card that was not sent */
    LSQ_BYHAND         /* in a file the operator says he uploaded himself (its S line says SENT) */
};

/* Why a contact is held (the UI turns each into its text in the language
 * file; this module never spells the words). */
enum {
    LSH_NONE = 0,
    LSH_MASTER_OFF,     /* the master switch is off */
    LSH_SVC_OFF,        /* this service's switch is off */
    LSH_NO_TLS,         /* no checked TLS link: nothing goes over another, to any service */
    LSH_NO_LOGIN,       /* the service's login or key is not set */
    LSH_NO_KEY,         /* Club Log: the per-program API key we do not have */
    LSH_BAD_ADIF,       /* a card app's contact failed the ADIF check */
    LSH_TIME_UNCHECKED, /* an H or M (typed/coasting) time: held from upload */
    LSH_NO_CERT,        /* LoTW: no certificate covers this call and date */
    LSH_RPT,
    LSH_INTERNET,
    LSH_ECHO,
    LSH_IRLP,
    LSH_CERT_ENDED,     /* LoTW: the certificate for it is past its end */
    LSH_NO_MODE,        /* LoTW has no such mode */
    LSH_NO_PLACE,       /* LoTW: where it was made from is not known (LOCS.TXT) */
    LSH_NO_DER,         /* LoTW: that certificate was loaded by a version that did not keep all of it */
    LSH_OTHER_CALL      /* not LoTW: made with another station call than the login is for */
};

/* What SEND does with a (contact, revision, service) that resumes in a
 * given prior state after a restart or a cut (C3 "No double uploads"). */
enum {
    LSQ_ACT_SEND = 0,   /* WAITING: send it */
    LSQ_ACT_RESEND,     /* SENT (a cut before the answer): send once more,
                         * never with REPLACE; a duplicate answer is DONE */
    LSQ_ACT_SKIP        /* DONE/REFUSED/HELD: do nothing without the operator */
};

/* One contact's facts the queue needs to decide (from the logbook and
 * cert_pick); no secret, no field the signer re-reads. */
struct ls_contact {
    uint8_t path;          /* LS_PATH_* */
    uint8_t time_checked;  /* 1 for a G or N time; 0 for H or M (held) */
    uint8_t has_cert;      /* LoTW: 1 if cert_pick found a certificate */
    uint8_t adif_ok;       /* 1 if the contact's ADIF is good (card apps) */
    uint8_t ended;         /* LoTW: 1 if that certificate is past its end today */
    uint8_t no_mode;       /* LoTW: 1 if it has no name for the mode */
    uint8_t no_place;      /* LoTW: 1 if no station location is known for it */
    uint8_t no_der;        /* LoTW: 1 if the certificate's own file (Cn.DER) is not there */
    uint8_t other_call;    /* not LoTW: 1 if the login there is for another station call */
};

/* One service's setup (no secret: only whether one is present). */
struct ls_svc_cfg {
    uint8_t on;             /* this service's switch */
    uint8_t have_login;     /* its login or key is set (not LoTW) */
    uint8_t checked_tls;    /* the link is a CHECKED TLS link (TCP_STREAM_TLS) */
    uint8_t allow_log_only; /* the operator lets log-only paths go here (never LoTW) */
    uint8_t key_missing;    /* Club Log: the program API key is not available */
};

/* The whole queue's setup. */
struct ls_queue_cfg {
    uint8_t master_on;           /* the one master switch */
    struct ls_svc_cfg svc[LSVC_N];
};

/* Decide whether contact @c may be sent to service @svc now. Returns 1 to
 * send; 0 to hold, with *@reason (if non-null) set to an LSH_* code. The
 * one place steps 3 (the gate) and 5 (never-sent) are decided. */
int logsend_decide(const struct ls_contact *c, int svc,
                   const struct ls_queue_cfg *q, int *reason);

/* One LOG.STA record. @msg is the service's or our note (REFUSED/HELD), ""
 * otherwise. STOP/CLEAR use @id 0, @rev 0 and the service in @svc. */
struct ls_sta_rec {
    uint32_t id;      /* the contact's logbook id */
    uint16_t rev;     /* its revision (an edit that a service uses bumps it) */
    uint8_t  svc;     /* LSVC_* */
    uint8_t  state;   /* LSQ_* */
    uint32_t date;    /* the day, YYYYMMDD; 0 not known */
};

/* One signed file's state (B4.6). Its contacts are those of the SIGNED (G)
 * or SENT (S) lines just before its own: they are written together, in one
 * append. AGAIN: the operator lets it go once more; BYHAND: he says that he
 * uploaded it himself. */
enum { LSF_SENT, LSF_ACCEPTED, LSF_REJECTED, LSF_AGAIN, LSF_SIGNED, LSF_BYHAND };
struct ls_sta_file {
    char name[13];              /* "T261226A.TQ8" */
    uint8_t state;              /* LSF_* */
    uint8_t tries;              /* how often it was sent */
    uint8_t n;                  /* its contacts; not in its line, counted by logsend_rows.c */
    uint32_t date, time;        /* UTC, YYYYMMDD and HHMMSS */
    char words[72];             /* the server's own */
};

/* A line of LOG.STA, read (logsend_queue.c has the forms). */
#define LS_STA_LINE 160                 /* the longest, its end counted */
struct ls_sta_line {
    char kind;                          /* S N K G Q B F */
    struct ls_sta_rec r;                /* S N K G Q; G: LSQ_SIGNED or LSQ_BYHAND */
    uint32_t sum;                       /* K G */
    struct ls_sta_file f;               /* B; F: its name only */
    uint8_t hash[32];                   /* F: the file's SHA-256 */
    const char *words;                  /* N: into the line, not ended */
    uint32_t words_n;
    const uint8_t *at;                  /* where it begins */
};
/* @data (@n bytes, its line end in or not) read into @l: 1, or 0 when it is
 * none of these or its seal is wrong */
int logsend_sta_line(const uint8_t *data, uint32_t n, struct ls_sta_line *l);
/* and written, as logsend_sta_append(): what was sent of a contact; a
 * contact that is LSQ_SIGNED or LSQ_BYHAND; and a file's state */
int logsend_sta_sum(uint8_t *buf, uint32_t cap, uint32_t *len, uint32_t id, uint16_t rev, uint32_t sum);
int logsend_sta_sum_of(uint8_t *buf, uint32_t cap, uint32_t *len, uint32_t id, uint16_t rev, int svc, uint32_t sum);     /* any service's; the one above is LoTW's */
int logsend_sta_own(uint8_t *buf, uint32_t cap, uint32_t *len, uint32_t id, uint16_t rev, int state, uint32_t sum);
int logsend_sta_file(uint8_t *buf, uint32_t cap, uint32_t *len, const struct ls_sta_file *f);
/* what the signed file @name was when it was signed: its SHA-256 */
int logsend_sta_hash(uint8_t *buf, uint32_t cap, uint32_t *len, const char *name, const uint8_t hash[32]);

/* Append one record (one '\n'-ended line, the words in one after it) to
 * the LOG.STA bytes at @buf (used *@len of @cap), with @msg (may be "" or
 * null; newlines in it are dropped). Returns 0 and advances *@len, or -1 if
 * it will not fit. The
 * caller flushes @buf to the card; a cut mid-line is ignored by the reader
 * (it stops at the last '\n'), which is what makes SENT-before / DONE-after
 * crash-safe. */
int logsend_sta_append(uint8_t *buf, uint32_t cap, uint32_t *len,
                       const struct ls_sta_rec *r, const char *msg);

/* The latest state of (@id, @rev, @svc) in @buf (@len bytes): 1 and *@out
 * filled (with @msg, up to @msgcap, NUL-ended) if any record matches, else
 * 0 (treat as LSQ_WAITING). A partial final line (no '\n') is ignored. */
int logsend_sta_latest(const uint8_t *buf, uint32_t len,
                       uint32_t id, uint16_t rev, int svc,
                       struct ls_sta_rec *out, char *msg, uint32_t msgcap);

/* Tally the latest state of each (id, rev, svc) in @buf for the SEND page's
 * counts. @svc is a service, or -1 for every service. @n[s] gets the number
 * of contacts whose latest state is s, for s in WAITING..HELD (STOP/CLEAR
 * records are not counted). @n must have at least (LSQ_HELD + 1) slots. */
void logsend_sta_tally(const uint8_t *buf, uint32_t len, int svc, int *n);

/* 1 if service @svc is stopped: a STOP record with no later CLEAR (a bad
 * login/key/block stops the whole service until the operator reopens its
 * page, which appends a CLEAR). C3 Retries. */
int logsend_svc_stopped(const uint8_t *buf, uint32_t len, int svc);

/* What to do with a (id,rev,svc) found in state @prev when SEND runs again
 * (LSQ_ACT_*). */
int logsend_resume_action(int prev_state);

/* The wait before retry @attempt (0-based) of a network failure, in
 * seconds: 60, 300, 1800, then -1 (wait for the next power-on). C3. */
int logsend_retry_delay_s(int attempt);

#endif /* LOGSEND_QUEUE_H */
