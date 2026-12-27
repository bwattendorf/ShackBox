/* LOG SEND, the sending side (docs/LOGGING_DESIGN.md C3/B2/B4): turn the
 * queue's decisions (logsend_queue.h) into LOG.STA writes and the one
 * request each service takes. The crypto and the .tq8 file are crates/tq8
 * through the FFI (shackbox_tq8.h); the TLS socket is the kit's; this
 * module is the glue and the per-service request builders and answer
 * readers, kept pure so they host-test against a fake server
 * (tests/test_logsend_send.c).
 *
 * Secrets (B5.7, C3): a service's password or key is used to build the one
 * request and never written to LOG.STA, a log line, a screen or the bug
 * bundle; and the opened signing key and its passphrase live in a session
 * here only while a run is going, wiped on every way out (ls_send_wipe).
 *
 * Nothing here keys, tunes or asks to transmit (test_tx_paths).
 */
#ifndef LOGSEND_SEND_H
#define LOGSEND_SEND_H

#include <stdint.h>
#include "logsend_queue.h"   /* LSVC_* */

#define LS_SEND_KEY_MAX  4096   /* the opened PKCS#8 key DER */
#define LS_SEND_PASS_MAX 129    /* the unlock passphrase: 128 and its end, as TQSL's longest */
#define LS_SEND_UNLOCK_MS (10u * 60u * 1000u) /* the open key's life (B4.4 #2) */

/* A send session: the key opened from a sealed file and the passphrase that
 * opened it, held in RAM only for the run. The plaintext key enters C here
 * (sbx_tq8_open_seal fills key_der), so this is the one place it lives and
 * ls_send_wipe is the one that clears it. */
struct ls_send {
    uint8_t  key_der[LS_SEND_KEY_MAX];
    uint32_t key_len;
    int      have_key;
    char     pass[LS_SEND_PASS_MAX];  /* SECRET */
    uint32_t opened_ms;               /* when the key was opened (for the limit) */
};

/* Start a fresh session: zero everything, secrets included. */
void ls_send_reset(struct ls_send *s);

/* Wipe the opened key and the passphrase (every way out: done, BACK, EXIT,
 * an error, no answer, the card pulled, the time limit). Leaves the session
 * usable again only after ls_send_reset. */
void ls_send_wipe(struct ls_send *s);

/* 1 if the key or the passphrase buffer holds a non-zero byte (for the
 * tests and an assert that a way out really wiped them). */
int ls_send_has_secret(const struct ls_send *s);

/* 1 if the open key's life (LS_SEND_UNLOCK_MS) has passed since it was
 * opened: the caller must ls_send_wipe and ask the passphrase again. 0 if
 * no key is open. */
int ls_send_expired(const struct ls_send *s, uint32_t now_ms);

/* The outcome of one request, from its answer reader. */
enum {
    LSS_OK = 0,     /* the service took it -> LSQ_DONE */
    LSS_DUP,        /* a duplicate, which also counts as taken -> LSQ_DONE */
    LSS_REFUSED,    /* a "no" for this one contact (the service's words) */
    LSS_BAD_LOGIN,  /* a bad login/key/block -> stop the whole service */
    LSS_NOANSWER,   /* empty or torn: the link dropped -> leave SENT, retry */
    LSS_BADARG,     /* a programming error (bad service, buffer too small) */
    LSS_LATER       /* the service says that it did not take it in now, and not why not ever: it still waits */
};

/* One service's login, as pointers into the caller's secret store (never
 * copied here beyond the one request). Unused fields may be null/"". */
struct ls_login {
    const char *user;      /* eQSL/HamQTH user name; Club Log e-mail */
    const char *secret;    /* the password or the user's own API key */
    const char *prog_key;  /* Club Log: the per-program API key */
    const char *server;    /* Wavelog: the user's own server host */
    const char *profile;   /* Wavelog: station_profile_id */
    const char *app_name;  /* the User-Agent, e.g. "ShackBox/1.0.0" */
};

/* The host, port and TLS mode a service's request goes to. @secure is
 * TCP_STREAM_TLS for every one (each sends a secret or, for LoTW, a file);
 * the caller must have a CHECKED link (tcp_stream_checked). */
struct ls_endpoint {
    const char *host;
    uint16_t    port;
    int         secure;
};

/* Fill @ep for service @svc (not LoTW: that is a multipart POST the caller
 * builds with sbx_tq8_multipart). Wavelog needs @login->server. 0, or -1
 * for a bad service or a missing Wavelog server. */
int ls_endpoint_for(int svc, const struct ls_login *login, struct ls_endpoint *ep);

/* One request in its parts, for logsend_net.h: every text of it that is not
 * a constant is in the caller's one buffer, so that one wipe is enough. */
struct ls_req {
    const char *host;
    uint16_t port;
    const char *path;
    const char *type;      /* Content-Type */
    const char *head;      /* more lines of the head, each with its end, or "" (SECRET) */
    const char *body;      /* SECRET */
    int len;
};
#define LS_REQ_TAIL 192     /* of the buffer: what is not the body */

/* Build the upload of the one record @adif to @svc (never LoTW) into @out:
 * the body's length, or -1 and @out all zeros. */
int ls_req_build(int svc, const char *adif, const struct ls_login *login, struct ls_req *r, char *out, int cap);

/* The next field of the ADIF text @adif from *@at on: 1, or 0 at <EOR>, the
 * end, or a field longer than the text. */
struct ls_field { const char *name, *value; int name_n, value_n; };
int ls_adif_next(const char *adif, int *at, struct ls_field *f);
/* Of the record @adif only the fields that service @svc gets, NUL-ended into
 * @out: the length, or -1. Never the other operator's name, nor the notes. */
int ls_adif_for(int svc, const char *adif, char *out, int cap);

/* The owner's own server as typed, "log.example.org", with a port or a
 * folder if it has them; "https://" may be there. 1, or 0: not one, "http://"
 * too. */
struct ls_server { char host[64]; uint16_t port; char dir[40]; };
int ls_server_read(const char *typed, struct ls_server *out);

/* A whole answer, head and all, as it came: an LSS_*, and the service's words
 * into @msg. A yes or a no only from what the service has written down as one
 * (docs/PROVENANCE.md): its status, and its own words in the body, never in
 * the head. Anything else is LSS_NOANSWER. The radio's reader; ls_http_reply
 * below is for a body alone. */
int ls_http_answer(int svc, const uint8_t *reply, int len, char *msg, uint32_t msgcap);

/* Build the full HTTP/1.1 request for a one-record upload to @svc (QRZ,
 * eQSL, Club Log, HamQTH or Wavelog -- never LoTW) into @out (at most @cap),
 * from the ADIF record text @adif and @login. Returns the request length,
 * or -1 (bad service, a missing login field, or @out too small). The secret
 * appears only inside the request body or an auth header; nothing else. */
int ls_http_request(int svc, const char *adif, const struct ls_login *login,
                    char *out, int cap);

/* Read a service's reply (@reply, @len) into an LSS_* outcome, with the
 * service's own words (if any) copied NUL-ended into @msg (at most @msgcap).
 * An empty or clearly torn reply is LSS_NOANSWER. */
int ls_http_reply(int svc, const uint8_t *reply, int len, char *msg, uint32_t msgcap);

/* The SEND page's setup, saved in \SHACKBOX\CONFIG\LOGSEND.CFG. Everything
 * OFF until the owner turns it on (C3). */
struct ls_cfg {
    uint8_t master;                 /* the one master switch */
    uint8_t on[LSVC_N];             /* a switch per service */
    uint8_t allow_log_only[LSVC_N]; /* operator lets log-only paths go here (never LoTW) */
    uint32_t from[LSVC_N];          /* contacts of before this day (YYYYMMDD) are not sent; 0 not set yet, 1 all of them go (not LoTW's) */
    uint8_t seen_first;             /* the first-time "what is sent" page was accepted */
    uint8_t tag;                    /* the radio that wrote it has the same one in its settings (logsend_sendui.c) */
};

/* Everything off, the first-time page not yet seen (a fresh install). */
void ls_cfg_default(struct ls_cfg *c);

/* Serialize @c into @out (a small record with a magic and a checksum).
 * Returns the byte count, or -1 if @out is too small. */
int ls_cfg_write(const struct ls_cfg *c, uint8_t *out, uint32_t cap);

/* Parse LOGSEND.CFG bytes into @c. 0 and *@c filled, or -1 (bad magic,
 * checksum or length) with *@c left at the defaults, so a damaged or absent
 * file reads as "everything off". */
int ls_cfg_parse(const uint8_t *data, uint32_t len, struct ls_cfg *c);

/* Build the queue's cfg from the saved @c and the live facts: whether the
 * link is a CHECKED TLS link, which services have a login/key set, and
 * whether Club Log's program key is missing. Lets the SEND screen call
 * logsend_decide to show each service's HELD reason. */
void ls_cfg_to_queue(const struct ls_cfg *c, int checked_tls,
                     const uint8_t have_login[LSVC_N], int clublog_key_missing,
                     struct ls_queue_cfg *q);

/* Append the SENT record for (@id, @rev, @svc) to LOG.STA before a request
 * goes out (so a cut leaves SENT, which resumes as a resend). 0, or -1 if
 * it will not fit. */
int ls_sta_sent(uint8_t *sta, uint32_t cap, uint32_t *len,
                uint32_t id, uint16_t rev, int svc);

/* Turn one request's outcome (LSS_*) and the service's words @msg into the
 * LOG.STA record after the request: DONE (LSS_OK/LSS_DUP), REFUSED
 * (LSS_REFUSED, with @msg), or -- on LSS_BAD_LOGIN -- REFUSED plus a
 * service-level STOP that stops the whole service until the operator
 * reopens its page. LSS_NOANSWER writes nothing (the SENT stands, a retry).
 * Returns the final per-contact state (LSQ_DONE / LSQ_REFUSED / LSQ_SENT),
 * or LSQ_STOP when the service was stopped. */
int ls_record(uint8_t *sta, uint32_t cap, uint32_t *len,
              uint32_t id, uint16_t rev, int svc, int outcome, const char *msg);

/* Map a LoTW reply code (SBX_TQ8_UPL_* from sbx_tq8_upload_reply) to an
 * LSS_* outcome: ACCEPTED -> LSS_OK, REJECTED -> LSS_REFUSED, NONE (neither
 * comment: the link swallowed the file) -> LSS_NOANSWER. */
int ls_lotw_to_outcome(int upl_status);

/* Send one request to a record service (@svc != LSVC_LOTW) over a socket
 * callback and record the LOG.STA states (SENT before, DONE/REFUSED/STOP
 * after). The socket is a callback so the radio gives the kit's TLS socket
 * and a test gives a fake server:
 *   @send(ctx, req, reqlen, reply, replycap) -> reply length (>= 0), or < 0
 *   if the link failed / no answer (LSS_NOANSWER).
 * Returns the final per-contact state, or LSS_BADARG for LoTW or a build
 * error. LoTW's own send is done by the screen (sbx_tq8_* then ls_record
 * with ls_lotw_to_outcome), because it is a multipart of the .tq8 file. */
int ls_send_one(int svc, uint32_t id, uint16_t rev,
                const char *adif, const struct ls_login *login,
                int (*send)(void *ctx, const uint8_t *req, int reqlen,
                            uint8_t *reply, int replycap),
                void *ctx,
                uint8_t *sta, uint32_t sta_cap, uint32_t *sta_len);

#endif /* LOGSEND_SEND_H */
