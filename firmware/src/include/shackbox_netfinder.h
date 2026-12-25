/* Net finder and net calendar for ShackBox (shackbox-modes,
 * crates/netfinder and crates/shackbox-ffi/src/net_if.rs; CSV columns in
 * docs/NETS.md).
 *
 * A list of amateur radio nets (name, frequency, mode, offset/tone, a
 * daily / weekly / nth-weekday-of-the-month schedule at a time in UTC, a
 * fixed offset, a named zone or the radio's own local time, length, net
 * control, notes, follow + reminder). Import from CSV in pieces (bad rows
 * skipped and reported by line number), export a row at a time, edit,
 * and ask: next start, on now, the next N meetings, reminders and starts
 * of followed nets, daylight-saving time included.
 *
 * The list lives in memory the caller lends: sbx_net_work_size() bytes
 * (about 10 kB) from the heap while the NETS page is open; every call
 * names it; sbx_net_work_done() before freeing it.
 *
 * Joining a net only TUNES: struct sbx_net has no transmit, PTT, power or
 * transmit-enable field. No network code. PC-tested only. Times are
 * seconds since 1970 UTC (int64_t). Integers and pointers only; one task. */
#ifndef SHACKBOX_NETFINDER_H
#define SHACKBOX_NETFINDER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_NET_MAX          64
#define SBX_NET_NAME_LEN     32
#define SBX_NET_CALL_LEN     12
#define SBX_NET_NOTES_LEN    64
#define SBX_NET_KEPT_ERRORS  8
/* A buffer this big always holds one exported row and its NUL. */
#define SBX_NET_ROW_MAX      352

#define SBX_NET_MODE_LSB    0
#define SBX_NET_MODE_USB    1
#define SBX_NET_MODE_CW     2
#define SBX_NET_MODE_AM     3
#define SBX_NET_MODE_FM     4
#define SBX_NET_MODE_DSTAR  5
#define SBX_NET_MODE_DMR    6
#define SBX_NET_MODE_YSF    7
#define SBX_NET_MODE_P25    8
#define SBX_NET_MODE_NXDN   9
#define SBX_NET_MODE_M17    10
#define SBX_NET_MODE_RTTY   11
#define SBX_NET_MODE_PSK    12
#define SBX_NET_MODE_FT8    13
#define SBX_NET_MODE_DATA   14

#define SBX_NET_REPEAT_DAILY   0
#define SBX_NET_REPEAT_WEEKLY  1
#define SBX_NET_REPEAT_MONTHLY 2
/* monthly "days": bit 0 first .. bit 4 fifth week, plus */
#define SBX_NET_WEEK_LAST      (1 << 5)

#define SBX_NET_TZ_UTC   0
#define SBX_NET_TZ_FIXED 1   /* tz_value: minutes east of UTC */
#define SBX_NET_TZ_NAMED 2   /* tz_value: zone id, sbx_net_zone_find */
#define SBX_NET_TZ_RADIO 3   /* the radio's own zone, sbx_net_set_radio_zone */

/* why a row was skipped */
#define SBX_NET_E_TOO_LONG     1
#define SBX_NET_E_HEADER       2   /* header lacks Name/Frequency/Days/Time: import stops */
#define SBX_NET_E_NAME         3
#define SBX_NET_E_FREQUENCY    4
#define SBX_NET_E_MODE         5
#define SBX_NET_E_OFFSET       6
#define SBX_NET_E_TONE         7
#define SBX_NET_E_DAYS         8
#define SBX_NET_E_TIME         9
#define SBX_NET_E_DURATION     10
#define SBX_NET_E_TIMEZONE     11
#define SBX_NET_E_FOLLOW       12
#define SBX_NET_E_REMIND       13
#define SBX_NET_E_FULL         14
#define SBX_NET_E_UNTERMINATED 15

#define SBX_NET_EVENT_REMIND 0
#define SBX_NET_EVENT_START  1

struct sbx_net {
    uint32_t freq_hz;
    int32_t  mode;        /* SBX_NET_MODE_* */
    int32_t  offset_hz;   /* repeater offset, 0 simplex */
    int32_t  tone_dhz;    /* CTCSS, tenths of a Hz, 0 none */
    int32_t  repeat;      /* SBX_NET_REPEAT_* */
    int32_t  days;        /* weekly: bit 0 Sunday .. bit 6 Saturday; monthly: weeks */
    int32_t  weekday;     /* monthly: 0 Sunday .. 6 Saturday */
    int32_t  start_min;   /* 0..1439 in its zone */
    int32_t  dur_min;     /* 1..1440 */
    int32_t  tz_kind;     /* SBX_NET_TZ_* */
    int32_t  tz_value;
    int32_t  follow;      /* 0 or 1 */
    int32_t  remind_min;  /* 0 none, up to 1440 */
    char name[SBX_NET_NAME_LEN + 1];
    char net_control[SBX_NET_CALL_LEN + 1];
    char notes[SBX_NET_NOTES_LEN + 1];
};

struct sbx_net_event {
    int32_t net;          /* index in the list */
    int32_t kind;         /* SBX_NET_EVENT_* */
    int64_t at;           /* when it is due */
    int64_t start;        /* the meeting's start */
};

/* The lent memory: 0, -1 mem NULL, -2 len too small. */
uint32_t sbx_net_work_size(void);
int  sbx_net_work_init(void *mem, uint32_t len);
void sbx_net_work_done(void *w);
void sbx_net_clear(void *w);
/* The radio's zone for TZ_RADIO nets: rule 0 none, 1 US, 2 EU, 3 AU, 4 NZ,
 * 255 unknown (the tz module's codes). 0 or -1. */
int  sbx_net_set_radio_zone(void *w, int32_t std_min, int32_t rule);

/* Import: begin, feed pieces of any size, end (rows added or folded:
 * the same name and frequency replaces the net already there). */
void sbx_net_import_begin(void *w);
int  sbx_net_import_feed(void *w, const uint8_t *data, uint32_t n);
int  sbx_net_import_end(void *w);
void sbx_net_import_stats(void *w, uint32_t *added, uint32_t *folded, uint32_t *errors);
/* The i-th kept skipped row: line (1-based, where the row starts) and
 * SBX_NET_E_*. 0 or -1. */
int  sbx_net_import_error(void *w, uint32_t i, uint32_t *line, int32_t *reason);

int  sbx_net_count(void *w);
int  sbx_net_get(void *w, uint32_t i, struct sbx_net *out);
/* Replace net i, or add when i == count: the index, or -1 a field out of
 * range, -2 full, -3 no such index. */
int  sbx_net_put(void *w, uint32_t i, const struct sbx_net *net);
int  sbx_net_remove(void *w, uint32_t i);

/* Export, CRLF line ends, NUL-terminated: the length or -1. */
int  sbx_net_export_header(char *out, uint32_t cap);
int  sbx_net_export_row(void *w, uint32_t i, char *out, uint32_t cap);

/* Schedule. */
int  sbx_net_next_start(void *w, uint32_t i, int64_t after, int64_t *start);
/* Returns how many are on / due (may exceed max); writes up to max. */
int  sbx_net_on_now(void *w, int64_t now, int32_t *idx, int64_t *starts, uint32_t max);
/* Returns how many were written. */
int  sbx_net_upcoming(void *w, int64_t from, int followed_only,
                      int32_t *idx, int64_t *starts, uint32_t max);
/* Followed nets' events after prev and up to now; prev starts at the
 * power-up time. At most one reminder and one start per net per call. */
int  sbx_net_events(void *w, int64_t prev, int64_t now, struct sbx_net_event *out, uint32_t max);
int  sbx_net_next_event(void *w, int64_t after, int64_t *at);

/* Named zones (ids 1..count). */
int  sbx_net_zone_count(void);
int  sbx_net_zone_find(const char *name);
int  sbx_net_zone_name(int id, char *out, uint32_t cap);

#ifdef __cplusplus
}
#endif

#endif
