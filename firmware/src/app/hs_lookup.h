/* Online lookups of a heard station (hs_lookup.c): its place, or a DMR
 * ID's call, from a service the operator has an account with. Pure: the
 * requests built and the answers read here; the firmware sends nothing
 * yet (see "TLS" below). Fixtures are made up; no real login is anywhere
 * in the code, the tests or the docs.
 *
 *   HSL_QRZ      QRZ.com's XML data service: the operator's own QRZ login
 *                (a paid XML subscription gives lat/lon); a session key
 *                from the login, then one request a call.
 *   HSL_HAMQTH   HamQTH's XML callbook (hamqth.com/developers.php): the
 *                operator's own HamQTH login; a session id for an hour.
 *   HSL_RADIOID  RadioID.net: a DMR ID's call and first name (no place);
 *                no login. Its documentation page refused automated
 *                fetches: the request and answer here are as widely used,
 *                to check against radioid.net/api before it is turned on.
 *   HSL_APRSFI   aprs.fi's API (aprs.fi/page/api): the operator's own API
 *                key; HTTPS only; a User-Agent naming the program; data
 *                fetched only when a user needs it (a station heard),
 *                cached, never polled or preloaded; credit "aprs.fi".
 *
 * Rules kept here, every service alike:
 *  - each OFF until the operator turns it on AND enters its login / key;
 *  - only a station actually heard is asked about, one at a time, never a
 *    list or a search; an answer is cached on the card (hs_pos.h
 *    LOOKUP.CSV) and the call not asked again before hsl_refresh_s();
 *  - at most one request a service each HSL_GAP_S, and after a failure
 *    the wait doubles up to HSL_BACKOFF_MAX_S;
 *  - TLS: every request carries a password, session key or API key, so
 *    none is sent without TLS (hsl_gate gives HSLG_NO_TLS). This radio's
 *    HTTP client (http_req.h) has no TLS, so on this firmware every
 *    lookup is refused: this file is built and tested against canned
 *    answers only; it is UNTESTED against the real services.
 *  - the password, session key and API key are never logged or shown. */
#ifndef HS_LOOKUP_H
#define HS_LOOKUP_H

#include <stdint.h>

enum hsl_svc { HSL_QRZ, HSL_HAMQTH, HSL_RADIOID, HSL_APRSFI, HSL_N };

#define HSL_GAP_S          10           /* between two requests to one service */
#define HSL_BACKOFF_MAX_S  3600         /* the longest wait after failures */
#define HSL_AGENT          "ShackBox"   /* the program's name, as the services ask */

/* may a request to @svc go now? */
enum hsl_gate {
    HSLG_OK,
    HSLG_OFF,                           /* the operator has it off */
    HSLG_NO_LOGIN,                      /* no login / key entered (RadioID needs none) */
    HSLG_NO_TLS,                        /* it would carry a secret in the clear: refused */
    HSLG_WAIT,                          /* too soon after the last (or a failure) */
};
struct hsl_state {
    uint32_t next_s;                    /* the earliest next request, any clock */
    uint32_t backoff_s;                 /* 0, or the wait after the last failure */
};
enum hsl_gate hsl_gate(int svc, int on, int have_login, int have_tls, const struct hsl_state *st, uint32_t now_s);
const char *hsl_gate_text(enum hsl_gate g);
/* a request went at @now_s and @ok (1 answered, 0 failed) */
void hsl_done(struct hsl_state *st, int ok, uint32_t now_s);
/* how long an answer from @svc stands before the call may be asked again */
uint32_t hsl_refresh_s(int svc);
const char *hsl_name(int svc);

/* The request's host and path (with the query), into @path: its length,
 * or -1 (too long, or a bad character in an argument). The secret goes
 * in the query, so @path must only ever be sent over TLS and never
 * logged. */
const char *hsl_host(int svc);
int hsl_login_path(int svc, const char *user, const char *pass, char *path, int size);
int hsl_call_path(int svc, const char *session, const char *call, char *path, int size);
int hsl_id_path(uint32_t dmr_id, char *path, int size);                 /* RadioID */

/* The answers (the body, NUL-ended). */
/* QRZ / HamQTH login: the session key into @key: 0, or -1 (an error) */
int hsl_parse_session(int svc, const char *body, char *key, int size);
/* QRZ / HamQTH / aprs.fi: the place: 0, -1 none, -2 the session expired
 * (log in again) */
int hsl_parse_place(int svc, const char *body, int32_t *lat_e6, int32_t *lon_e6);
/* RadioID: @id's call and first name: 0, or -1 */
int hsl_parse_id(const char *body, char *call, int call_size, char *name, int name_size);

#endif
