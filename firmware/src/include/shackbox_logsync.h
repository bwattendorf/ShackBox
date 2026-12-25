/* ShackBox log sync: ADIF export since a marker, LoTW QSL reports, upload
 * bodies for Club Log, QRZ Logbook and eQSL, and the PC companion's frames
 * and pairing keys (docs/LOGSYNC.md).
 *
 * Pure functions on the caller's buffers: no static state and no network
 * code. Passwords and keys go into the one call that needs them and come
 * out only in the caller's buffer. Show or log a body only after
 * sbx_logsync_redact. Text outputs are NUL-terminated; a length is
 * returned, or -1 when it does not fit. */
#ifndef SHACKBOX_LOGSYNC_H
#define SHACKBOX_LOGSYNC_H

#include <stdint.h>
#include "shackbox_awards.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t bytes;
    uint32_t records;
    uint32_t through;    /* the marker, once the other side acknowledges */
    uint32_t remaining;
    uint32_t unnumbered;
} sbx_logsync_exported;

/* Records numbered above `since` from the log file's ADIF text (in logging
 * order), whole records only. 0, -1 duplicate number, -2 out too small for
 * the next record, -3 numbers out of order. */
int sbx_logsync_export_adif(const uint8_t *text, uint32_t len, uint32_t since,
                            uint8_t *out, uint32_t cap, sbx_logsync_exported *res);

typedef struct {
    char call[14];
    char band[6];
    char mode[9];
    char state[5];
    char grid[9];
    char iota[8];
    char cont[3];
    char prop[8];   /* PROP_MODE ("SAT", "RPT", ...); empty if none */
    char sat[16];   /* SAT_NAME ("AO-91"); empty if not a satellite contact */
    uint32_t date;
    uint32_t time;
    uint16_t dxcc;
    uint8_t cqz;
    uint8_t ituz;
} sbx_lotw_qsl;

typedef void (*sbx_lotw_cb)(void *ctx, const sbx_lotw_qsl *qsl);

/* Confirmations in a report (cb for each), or -1 not a report. */
int sbx_logsync_lotw_read(const uint8_t *report, uint32_t len, sbx_lotw_cb cb, void *ctx,
                          char *last_qsl, uint32_t cap);
/* 1 if `qsl` confirms this contact (call, band, kind of mode, 30 minutes,
 * and, for a satellite contact, the same SAT_NAME). `sat` is the log
 * contact's SAT_NAME (null/empty if terrestrial). */
int sbx_logsync_lotw_match(const sbx_lotw_qsl *qsl, const char *call, const char *band,
                           const char *mode, const char *sat, uint32_t date, uint32_t time);
/* Query string for lotwreport.adi (holds the password). */
int sbx_logsync_lotw_query(const char *login, const char *password, const char *since,
                           char *out, uint32_t cap);

/* Any ADIF download (Club Log, QRZ, another logger; header optional):
 * cb gets each record confirmed in a kind `accept` takes (SBX_QSL_* bits)
 * and how (`how`). Match with sbx_logsync_lotw_match; add bits, never
 * remove. Returns the number of such records. */
typedef void (*sbx_confirm_cb)(void *ctx, const sbx_lotw_qsl *qsl, uint32_t how);
int sbx_logsync_confirm_read(const uint8_t *text, uint32_t len, uint32_t accept,
                             sbx_confirm_cb cb, void *ctx);

/* ADIF for ARRL's TQSL to sign (on the PC, with the operator's own
 * certificate; ShackBox never signs): records of the log file above
 * `since`, only the fields LoTW uses. Returns as sbx_logsync_export_adif. */
typedef struct {
    uint32_t bytes;
    uint32_t records;
    uint32_t through;       /* the marker once TQSL has the file */
    uint32_t remaining;
    uint32_t unnumbered;
    uint32_t skipped;       /* TQSL could not sign: bad call/date/time/band/mode, SAT without SAT_NAME */
    uint32_t first_skipped;
} sbx_logsync_tqsl;
int sbx_logsync_export_tqsl(const uint8_t *log, uint32_t len, uint32_t since, const char *my_call,
                            int header, uint8_t *out, uint32_t cap, sbx_logsync_tqsl *res);

int sbx_logsync_clublog(const char *email, const char *app_password, const char *callsign,
                        const char *api_key, const sbx_award_qso *q, char *out, uint32_t cap);
/* 0 ok, 1 duplicate, 2 modified, 3 rejected, 4 forbidden (stop), 5 retry, 6 unknown. */
int sbx_logsync_clublog_reply(uint32_t status, const uint8_t *body, uint32_t len);
int sbx_logsync_qrz(const char *key, const char *my_call, const sbx_award_qso *q, int replace,
                    char *out, uint32_t cap);
/* 0 inserted, 1 replaced, 2 failed, 3 unknown. */
int sbx_logsync_qrz_reply(const uint8_t *body, uint32_t len, uint64_t *logid);
/* eQSL body: format UNVERIFIED against eQSL's own documentation. */
int sbx_logsync_eqsl(const char *user, const char *password, const sbx_award_qso *q,
                     char *out, uint32_t cap);
int sbx_logsync_redact(const char *body, char *out, uint32_t cap);
const char *sbx_logsync_user_agent(void);

/* Companion frames. Kinds: 1 HELLO, 2 PAIR, 3 PAIRED, 4 AUTH, 5 AUTH_OK,
 * 6 OFFER, 7 REQUEST, 8 RECORDS, 9 ACK, 10 CONFIRM, 11 DONE, 12 ERROR. */
#define SBX_LOGSYNC_HEAD 13
#define SBX_LOGSYNC_TAG 16
#define SBX_LOGSYNC_MAX_PAYLOAD 4096

/* Frame length, -1 unknown kind, -5 too big. key: NULL before a session. */
int sbx_logsync_frame_encode(uint32_t kind, uint32_t seq, const uint8_t *payload, uint32_t len,
                             const uint8_t *key, uint8_t *out, uint32_t cap);

typedef struct {
    uint8_t key[32];
    uint8_t has_key;
    uint8_t has_last;
    uint32_t last;
} sbx_logsync_rx; /* zero it to start */

void sbx_logsync_rx_open(sbx_logsync_rx *rx, const uint8_t *session_key);
/* Bytes used (> 0), 0 need more, -1 not a frame, -2 bad tag, -3 no session,
 * -4 replay. The payload is buf[*off .. *off + *plen]. */
int sbx_logsync_rx_take(sbx_logsync_rx *rx, const uint8_t *buf, uint32_t len,
                        uint32_t *kind, uint32_t *seq, uint32_t *off, uint32_t *plen);

int sbx_logsync_pair_proof(const char *code, const uint8_t *radio_nonce, const uint8_t *pc_nonce,
                           uint8_t *out16);
int sbx_logsync_pair_key(const char *code, const uint8_t *radio_id, const uint8_t *pc_id,
                         const uint8_t *radio_nonce, const uint8_t *pc_nonce, uint8_t *out32);
int sbx_logsync_paired_proof(const uint8_t *key, const uint8_t *pc_nonce, uint8_t *out16);
int sbx_logsync_auth_proof(const uint8_t *key, const uint8_t *radio_nonce, const uint8_t *pc_nonce,
                           uint8_t *out16);
int sbx_logsync_session_key(const uint8_t *key, const uint8_t *radio_nonce, const uint8_t *pc_nonce,
                            uint8_t *out32);
int sbx_logsync_same16(const uint8_t *a, const uint8_t *b);
uint32_t sbx_logsync_fingerprint(const uint8_t *key);

#ifdef __cplusplus
}
#endif
#endif
