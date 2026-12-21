/* Online call lookups for ShackBox (shackbox-modes, crates/lookups and
 * crates/shackbox-ffi/src/lookup_if.rs): QRZ XML, HamQTH XML, RadioID.net
 * and aprs.fi.
 *
 * The library builds each request's path and reads each answer's body; it
 * has NO network code. The firmware sends GET https://<sbx_lookup_host()>
 * <path> with "User-Agent: <sbx_lookup_user_agent()>", over TLS only, and
 * hands the body back. Paths hold the password, session key or API key:
 * never log or show one; log sbx_lookup_redact()'s copy.
 *
 * The rules (sbx_lookup_check): every service OFF until the operator turns
 * it on and (but RadioID) enters credentials; HTTPS only; only stations a
 * decoder heard in the last 10 minutes (sbx_lookup_heard_*); not again
 * while the card cache's record is fresh (30 days; aprs.fi 15 min); one
 * request each 10 s per service, a daily cap, and a doubling wait after
 * failures (30 s up to 1 h). Show aprs.fi's data with
 * sbx_lookup_aprsfi_credit().
 *
 * RadioID's API shape is UNVERIFIED (its page refused automated reading):
 * check it before turning RadioID on. Integers and pointers only; call
 * from one task. See docs/cloud/lookups.md.
 *
 * MEMORY THE CALLER LENDS: the rules' state (about 1 kB) and the CSV
 * columns live in a "work" area the caller gives (sbx_lookup_work_size()
 * bytes, any alignment), not in this library's static. sbx_lookup_work_init
 * makes it (every service off, nothing heard; 0, -1 mem NULL, -2 len
 * short); sbx_lookup_work_done before it is freed. A work not made, or
 * done: the checks say SBX_LOOKUP_OFF (never GO), the CSV calls -1, the
 * void calls do nothing. The parsers, paths and the card cache keep no
 * state: a page that shows cached records needs no work. */
#ifndef SHACKBOX_LOOKUP_H
#define SHACKBOX_LOOKUP_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Services */
#define SBX_LOOKUP_QRZ      0
#define SBX_LOOKUP_HAMQTH   1
#define SBX_LOOKUP_RADIOID  2
#define SBX_LOOKUP_APRSFI   3

/* Building a path: the length, or */
#define SBX_LOOKUP_B_TOO_LONG     (-1)
#define SBX_LOOKUP_B_BAD_ARGUMENT (-2)  /* empty, not a call sign, not printable ASCII */
#define SBX_LOOKUP_B_NOT_OFFERED  (-3)  /* that service has no such request */

/* Reading an answer: 0, or */
#define SBX_LOOKUP_E_NOT_FOUND    (-1)
#define SBX_LOOKUP_E_SESSION      (-2)  /* session gone: log in again, retry once */
#define SBX_LOOKUP_E_BAD_LOGIN    (-3)  /* wrong user name, password or API key */
#define SBX_LOOKUP_E_SERVICE      (-4)  /* the service's own error: show its words */
#define SBX_LOOKUP_E_MALFORMED    (-5)

/* sbx_lookup_check */
#define SBX_LOOKUP_GO          0
#define SBX_LOOKUP_OFF         1
#define SBX_LOOKUP_NO_LOGIN    2
#define SBX_LOOKUP_NO_TLS      3
#define SBX_LOOKUP_NOT_HEARD   4
#define SBX_LOOKUP_FRESH       5  /* show the cached record */
#define SBX_LOOKUP_DAILY_CAP   6
#define SBX_LOOKUP_WAIT        7

#define SBX_LOOKUP_CACHE_LEN 192

struct sbx_lookup_rec {
    int32_t  lat_e6, lon_e6;   /* valid when has_pos */
    uint32_t dmr_id;           /* 0 none */
    uint32_t fetched;          /* Unix seconds */
    int32_t  has_pos;
    int32_t  source;           /* SBX_LOOKUP_QRZ .. */
    uint16_t dxcc;             /* ADIF entity, 0 unknown */
    uint8_t  cq, itu;          /* zones, 0 unknown */
    char call[13];             /* NUL-terminated UTF-8 */
    char name[41];
    char qth[33];
    char state[17];
    char country[33];
    char grid[9];
};

struct sbx_lookup_aprs {
    int32_t  lat_e6, lon_e6;
    uint32_t time, lasttime;   /* Unix seconds */
    int32_t  course;           /* degrees, -1 none */
    int32_t  speed_kmh_x10;    /* -1 none */
    int32_t  alt_m;            /* valid when has_alt */
    int32_t  has_alt;
    char name[13];
    char symbol[3];            /* table, code */
    char comment[65];
};

/* sbx_lookup_wx.have bits */
#define SBX_LOOKUP_WX_TEMP      (1u << 0)
#define SBX_LOOKUP_WX_PRESSURE  (1u << 1)
#define SBX_LOOKUP_WX_HUMIDITY  (1u << 2)
#define SBX_LOOKUP_WX_WIND_DIR  (1u << 3)
#define SBX_LOOKUP_WX_WIND      (1u << 4)
#define SBX_LOOKUP_WX_GUST      (1u << 5)
#define SBX_LOOKUP_WX_RAIN_1H   (1u << 6)
#define SBX_LOOKUP_WX_RAIN_24H  (1u << 7)
#define SBX_LOOKUP_WX_RAIN_MN   (1u << 8)
#define SBX_LOOKUP_WX_LUM       (1u << 9)

struct sbx_lookup_wx {
    uint32_t time;
    uint32_t have;
    int32_t temp_c_x10, pressure_mbar_x10, humidity_pct, wind_dir_deg;
    int32_t wind_ms_x10, gust_ms_x10;
    int32_t rain_1h_mm_x10, rain_24h_mm_x10, rain_midnight_mm_x10;
    int32_t luminosity_wm2;
    char name[13];
};

const char *sbx_lookup_host(int service);
const char *sbx_lookup_name(int service);
const char *sbx_lookup_user_agent(void);
const char *sbx_lookup_aprsfi_credit(void);

/* Paths, NUL-terminated into out: the length or SBX_LOOKUP_B_* (out wiped). */
int sbx_lookup_login_path(int service, const char *user, const char *pass, char *out, uint32_t size);
/* secret: QRZ/HamQTH session key, aprs.fi API key, RadioID none (NULL) */
int sbx_lookup_call_path(int service, const char *secret, const char *call, char *out, uint32_t size);
int sbx_lookup_wx_path(const char *api_key, const char *call, char *out, uint32_t size);
int sbx_lookup_id_path(uint32_t dmr_id, char *out, uint32_t size);
int sbx_lookup_redact(int service, const char *path, char *out, uint32_t size);

/* Answers */
int sbx_lookup_parse_session(int service, const uint8_t *body, uint32_t len,
                             char *key, uint32_t key_size, char *msg, uint32_t msg_size);
int sbx_lookup_parse_call(int service, const uint8_t *body, uint32_t len, uint32_t now,
                          struct sbx_lookup_rec *out);
int sbx_lookup_parse_aprs_loc(const uint8_t *body, uint32_t len, struct sbx_lookup_aprs *out);
int sbx_lookup_parse_aprs_wx(const uint8_t *body, uint32_t len, struct sbx_lookup_wx *out);

/* RadioID bulk list (CSV): header first, then each row; 0 or -1 */
int sbx_lookup_csv_header_in(void *work, const uint8_t *line, uint32_t len);
int sbx_lookup_csv_row_in(void *work, const uint8_t *line, uint32_t len, struct sbx_lookup_rec *out);

/* Card cache: SBX_LOOKUP_CACHE_LEN-byte records with a CRC */
int sbx_lookup_cache_pack(const struct sbx_lookup_rec *rec, uint8_t *buf, uint32_t size);
int sbx_lookup_cache_unpack(const uint8_t *buf, uint32_t len, struct sbx_lookup_rec *out);
int sbx_lookup_cache_fresh(const struct sbx_lookup_rec *rec, uint32_t now);
int sbx_lookup_cache_find(const uint8_t *file, uint32_t len, int service, const char *call,
                          struct sbx_lookup_rec *out);
int sbx_lookup_cache_slot(const uint8_t *file, uint32_t len, uint32_t slots, int service,
                          const char *call);

/* Rules */
uint32_t sbx_lookup_work_size(void);
int  sbx_lookup_work_init(void *mem, uint32_t len);
void sbx_lookup_work_done(void *work);
void sbx_lookup_reset_in(void *work);
void sbx_lookup_configure_in(void *work, int service, int on, int have_credentials);
void sbx_lookup_heard_call_in(void *work, const char *call, uint32_t now);
void sbx_lookup_heard_id_in(void *work, uint32_t dmr_id, uint32_t now);
/* call NULL: asks about dmr_id (RadioID only) */
int sbx_lookup_check_in(void *work, int service, const char *call, uint32_t dmr_id, uint32_t now, int have_tls,
                        const struct sbx_lookup_rec *cached, uint32_t *wait_s);
const char *sbx_lookup_decision_text(int code);
void sbx_lookup_sent_in(void *work, int service, uint32_t now);
void sbx_lookup_done_in(void *work, int service, int answered, uint32_t now);

#ifdef __cplusplus
}
#endif

#endif
