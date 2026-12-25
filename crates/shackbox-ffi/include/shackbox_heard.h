/* "Who heard my call" for ShackBox (shackbox-modes, crates/heardmap and
 * crates/shackbox-ffi/src/heard_if.rs): build the query the firmware sends
 * to wspr.live or PSKReporter, pace the queries to each site's limit, and
 * read the answer into map spots.
 *
 * THERE IS NO NETWORK CODE HERE. These calls build a request target and
 * parse a reply the firmware hands back; the firmware opens the socket and
 * sets the "User-Agent: ShackBox" header. The query carries only the
 * operator's own call (letters, digits and '/'), so nothing can be injected
 * into the wspr.live SQL.
 *
 * Two sources (hosts from sbx_heard_wspr_host / sbx_heard_psk_host, open
 * HTTPS):
 *   wspr.live       GET <host><target from sbx_heard_wspr_query>
 *                   (ClickHouse HTTP query, answer is JSONEachRow)
 *   PSKReporter     GET <host><target from sbx_heard_psk_query>
 *                   (retrieve interface, answer is XML)
 *
 * PACING: PSKReporter asks that the same data be fetched no more than once
 * every five minutes (sbx_heard_psk_min_interval_s). wspr.live allows 20
 * requests a minute; sbx_heard_wspr_min_interval_s is a polite default.
 * Use sbx_heard_due / sbx_heard_wait_s with the time of the last query.
 *
 * The two sites' published terms and rate limits are written up in
 * docs/cloud/heard-map.md. Integers and pointers only; no float crosses
 * this interface. Tested on the PC only. */
#ifndef SHACKBOX_HEARD_H
#define SHACKBOX_HEARD_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Errors (negative). */
#define SBX_HEARD_BAD_ARG   (-1) /* NULL pointer or an impossible length   */
#define SBX_HEARD_BAD_CALL  (-2) /* not a plain callsign (A-Z 0-9 / , 3..12)*/
#define SBX_HEARD_BAD_RANGE (-3) /* time window or row limit out of range  */
#define SBX_HEARD_TOO_SMALL (-4) /* the output buffer is too small         */

/* Which source a spot came from (sbx_heard_spot.source). */
#define SBX_HEARD_SRC_WSPR_LIVE   0
#define SBX_HEARD_SRC_PSKREPORTER 1

/* One station that heard us, placed on the map. Matches
 * heardmap::spot::Spot exactly; text fields are NUL-padded. */
typedef struct {
    uint64_t freq_hz;      /* transmit frequency, Hz (0 if not given)       */
    int64_t  time_utc;     /* seconds since 1970 UTC, or INT64_MIN unknown  */
    int32_t  lat_e6;       /* receiver position (from its grid), microdeg   */
    int32_t  lon_e6;
    uint32_t dist_m;       /* great-circle distance from our grid, metres   */
    uint16_t bearing_deg;  /* initial bearing from our grid, 0..359 true    */
    int16_t  snr_db;       /* SNR in dB (valid only if has_snr != 0)        */
    int16_t  band;         /* WSPR band code from the source, else 0        */
    uint8_t  source;       /* SBX_HEARD_SRC_*                               */
    uint8_t  has_snr;      /* 1 if snr_db is a real reading                 */
    uint8_t  has_time;     /* 1 if time_utc is a real time                  */
    uint8_t  _pad;
    char     call[12];     /* receiver callsign                             */
    char     grid[8];      /* receiver grid                                 */
} sbx_heard_spot;

/* The longest callsign accepted (12). */
uint32_t sbx_heard_max_call(void);

/* NUL-terminated query hosts (open HTTPS to them). */
const char *sbx_heard_wspr_host(void);
const char *sbx_heard_psk_host(void);

/* Build the request target into out[0..out_cap). Returns the length
 * written, or a negative error.
 *   hours        1..168     window for wspr.live
 *   seconds_back 1..86400   window for PSKReporter (its own cap is 24 h)
 *   limit        1..1000    rows / reports
 *   appcontact   may be NULL/0: the contact PSKReporter asks heavy users for */
int32_t sbx_heard_wspr_query(const uint8_t *call, uint32_t call_len,
                             uint32_t hours, uint32_t limit,
                             uint8_t *out, uint32_t out_cap);
int32_t sbx_heard_psk_query(const uint8_t *call, uint32_t call_len,
                            uint32_t seconds_back, uint32_t limit,
                            const uint8_t *appcontact, uint32_t appcontact_len,
                            uint8_t *out, uint32_t out_cap);

/* Pacing. */
uint32_t sbx_heard_psk_min_interval_s(void);  /* 300 */
uint32_t sbx_heard_wspr_min_interval_s(void); /* 60  */
/* Seconds to wait before the next query is allowed (0 = allowed now). */
uint32_t sbx_heard_wait_s(int64_t last_query_s, int64_t now_s, uint32_t min_interval_s);
/* 1 if a query is allowed now, else 0. */
int32_t  sbx_heard_due(int64_t last_query_s, int64_t now_s, uint32_t min_interval_s);

/* Parse an answer into out[0..out_cap), newest first, dropping anything
 * older than now_utc - max_age_s (max_age_s 0 keeps all). Distance and
 * bearing are measured from own_lat_e6/own_lon_e6. Returns the number of
 * spots placed, or a negative error. */
int32_t sbx_heard_parse_wspr(const uint8_t *body, uint32_t body_len,
                             int32_t own_lat_e6, int32_t own_lon_e6,
                             int64_t now_utc, uint32_t max_age_s,
                             sbx_heard_spot *out, uint32_t out_cap);
int32_t sbx_heard_parse_psk(const uint8_t *body, uint32_t body_len,
                            int32_t own_lat_e6, int32_t own_lon_e6,
                            int64_t now_utc, uint32_t max_age_s,
                            sbx_heard_spot *out, uint32_t out_cap);

/* The MQTT feed on mqtt.pskreporter.info (recommended over polling the
 * retrieve interface). Build the topic filter for our call into out
 * (out_cap bytes, not NUL-terminated): pskr/filter/v2/+/+/CALL/# with the
 * call normalised. Returns its length, or a negative error. */
int32_t sbx_heard_mqtt_topic(const uint8_t *call, uint32_t call_len,
                             uint8_t *out, uint32_t out_cap);

/* Parse one MQTT spot (its topic and flat-JSON payload) into out, as
 * sbx_heard_parse_psk parses a whole XML answer. Returns 0 or 1 spots
 * placed, or a negative error; spots carry SBX_HEARD_SRC_PSKREPORTER. */
int32_t sbx_heard_parse_mqtt(const uint8_t *topic, uint32_t topic_len,
                             const uint8_t *payload, uint32_t payload_len,
                             int32_t own_lat_e6, int32_t own_lon_e6,
                             int64_t now_utc, uint32_t max_age_s,
                             sbx_heard_spot *out, uint32_t out_cap);

#ifdef __cplusplus
}
#endif

#endif /* SHACKBOX_HEARD_H */
