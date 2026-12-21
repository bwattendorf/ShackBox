/* SOTA spotting for ShackBox (shackbox-modes, crates/sotaspot and
 * crates/shackbox-ffi/src/sota_if.rs): summit reference checks, a queue of
 * spots waiting for Wi-Fi with retry/back-off/give-up/expiry, the spot
 * request body and headers, and the spot list reader.
 *
 * NOTHING MAY CONNECT TO SOTA YET. SOTA's API terms require the SOTA
 * team's prior approval for software written with AI help; ShackBox does
 * not have it (docs/cloud/sota-spot.md). This library has NO network code;
 * until approval the firmware must not send these bytes anywhere.
 *
 * The loop the firmware would run once allowed:
 *   h = sbx_sota_queue_in(work, act, "W1/HA-001", hz, "CW", note, me, now);
 *   ...each second:
 *   while (sbx_sota_expired_in(work, now, &lost) == 1) tell the operator;
 *   if ((h = sbx_sota_next_in(work, now, wifi_up)) > 0) {
 *       sbx_sota_body_in(work, h, body, sizeof body);
 *       sbx_sota_auth_headers(token, token_len, hdr, sizeof hdr);
 *       POST the body (Content-Type: application/json) with hdr;
 *       2xx -> sbx_sota_sent_in(work, h);
 *       a final refusal (4xx) -> sbx_sota_failed_in(work, h, now, 1, ...);
 *       no answer, 5xx -> sbx_sota_failed_in(work, h, now, 0, ...);
 *   }
 * A return of 2 from failed_in, 1 from expired_in, or SBX_SOTA_FULL from
 * queue_in means that spot will not be sent: show it to the operator.
 *
 * THE TOKEN is the operator's own, passed in for each call and never
 * kept by this library. sbx_sota_auth_headers' output is for the request
 * only: never show or log it. Screens use sbx_sota_mask or
 * sbx_sota_status_in, which never show any of it.
 *
 * MEMORY THE CALLER LENDS: sbx_sota_work_size() bytes (about 10 kB, any
 * alignment). A work not made, or done: the calls return
 * SBX_SOTA_BAD_WORK. Integers and pointers only; one task. Times are the
 * caller's seconds counter (wrapping is fine). Tested on the PC only. */
#ifndef SHACKBOX_SOTA_H
#define SHACKBOX_SOTA_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Errors (negative). Summit: -1 empty, -2 no "/", -3 association, -4
 * region, -5 no "-", -6 number. Spot: -10 activator, -11 poster, -12
 * frequency (100 kHz..300 GHz), -13 mode, -14 comment (63 printable). */
#define SBX_SOTA_BAD_WORK   (-9)
#define SBX_SOTA_TOO_SMALL  (-15)
#define SBX_SOTA_BAD_TOKEN  (-20)
#define SBX_SOTA_NO_SPOT    (-30)
#define SBX_SOTA_FULL       (-31)
#define SBX_SOTA_BAD_ARG    (-32)
#define SBX_SOTA_BAD_LIST   (-33)

/* Why a spot will not be sent (sbx_sota_lost.reason). */
#define SBX_SOTA_LOST_FULL     1
#define SBX_SOTA_LOST_REJECTED 2
#define SBX_SOTA_LOST_GAVE_UP  3
#define SBX_SOTA_LOST_EXPIRED  4

/* A spot from a list. Texts NUL-terminated printable ASCII. */
typedef struct {
    uint64_t id;
    uint64_t freq_hz;        /* 0 when it did not read */
    int64_t time_utc;        /* seconds since 1970 UTC; INT64_MIN unknown */
    char spotter[16];
    char activator[16];
    char activator_name[32];
    char summit[12];         /* "W1/HA-001", "" if not a valid reference */
    char assoc[9];
    char summit_code[9];
    char mode[8];
    char comments[64];
    char summit_details[64];
    char time[20];           /* as given */
} sbx_sota_spot;

/* A spot that will not be sent. */
typedef struct {
    uint64_t freq_hz;
    int32_t reason;          /* SBX_SOTA_LOST_* */
    uint32_t tries;
    char activator[16];
    char summit[12];
} sbx_sota_lost;

typedef struct {
    uint32_t waiting, queued, sent, failures, full, rejected, gave_up, expired;
} sbx_sota_stats;

uint32_t sbx_sota_work_size(void);
int sbx_sota_work_init(void *mem, uint32_t len);
void sbx_sota_work_done(void *work);

/* Check a reference, write it in capitals (12 bytes always do). Length or
 * an error. */
int sbx_sota_ref_check(const char *ref, char *out, uint32_t len);

/* Retry policy (clamped): first wait, longest wait, tries, oldest age (s).
 * Default 30, 600, 6, 3600. */
int sbx_sota_set_policy_in(void *work, uint32_t first_s, uint32_t max_s,
                           uint32_t tries, uint32_t max_age_s);

/* Queue a spot. Handle > 0, or an error (SBX_SOTA_FULL: not taken).
 * comments may be NULL. */
int32_t sbx_sota_queue_in(void *work, const char *activator, const char *summit,
                          uint64_t freq_hz, const char *mode, const char *comments,
                          const char *poster, uint32_t now_s);

/* The spot to send now: handle > 0, 0 none (always 0 when offline). */
int32_t sbx_sota_next_in(void *work, uint32_t now_s, int online);
/* 1 and *at = when the next is due; 0 when none wait. */
int sbx_sota_next_due_in(void *work, uint32_t now_s, uint32_t *at);

/* Bytes a body may need (NUL included). */
uint32_t sbx_sota_body_max(void);
/* The JSON body of a queued spot. Length or an error. */
int sbx_sota_body_in(void *work, int32_t h, char *out, uint32_t len);
/* The two header lines with the token: FOR THE REQUEST ONLY. */
int sbx_sota_auth_headers(const uint8_t *token, uint32_t token_len, char *out, uint32_t len);
/* "(none)" or "********". */
int sbx_sota_mask(const uint8_t *token, uint32_t token_len, char *out, uint32_t len);

int sbx_sota_sent_in(void *work, int32_t h);
/* 1 kept (*retry_at), 2 taken out (*lost), or an error. */
int sbx_sota_failed_in(void *work, int32_t h, uint32_t now_s, int rejected,
                       uint32_t *retry_at, sbx_sota_lost *lost);
/* 1 and *lost: one spot too old to send was taken out; 0 none. */
int sbx_sota_expired_in(void *work, uint32_t now_s, sbx_sota_lost *lost);
int sbx_sota_cancel_in(void *work, int32_t h);
int sbx_sota_stats_in(void *work, sbx_sota_stats *out);
/* "SOTA: 2 waiting, 5 sent, 1 lost; login ********". */
int sbx_sota_status_in(void *work, const uint8_t *token, uint32_t token_len,
                       char *out, uint32_t len);

/* Read a spot list answer (whole body): spots kept (<= 24) or
 * SBX_SOTA_BAD_LIST; skipped/more may be NULL. */
int sbx_sota_list_read_in(void *work, const uint8_t *json, uint32_t len,
                          uint32_t *skipped, uint32_t *more);
int sbx_sota_list_get_in(void *work, uint32_t i, sbx_sota_spot *out);

#ifdef __cplusplus
}
#endif

#endif
