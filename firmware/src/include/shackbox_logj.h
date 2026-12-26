/* The whole-radio logbook on the card (shackbox-modes, crates/logbook and
 * crates/shackbox-ffi/src/logj_if.rs). This is the larger journal that lives
 * on the SD card; the smaller 256-contact RAM log in shackbox_log.h is
 * unchanged and separate.
 *
 * Everything here is pure: it writes or reads bytes the firmware owns, over
 * memory the caller lends. Integers and pointers only; no float crosses the
 * interface, and nothing keys or tunes. Dates are UTC YYYYMMDD, times UTC
 * HHMMSS, frequency in Hz. */
#ifndef SHACKBOX_LOGJ_H
#define SHACKBOX_LOGJ_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* CRC-32 (ISO-HDLC) of a buffer. */
uint32_t sbx_logj_crc32(const uint8_t *data, uint32_t len);

/* The 32-bit call hash the index and the worked-before table use. */
uint32_t sbx_logj_call_hash32(const char *call);

/* The four-class mode kind: 0 CW, 1 PHONE, 2 IMAGE, 3 DATA. */
int sbx_logj_mode_class(const char *mode, const char *submode);

/* The LoTW mode name into out (NUL-terminated). Length (not counting the
 * NUL), -1 if LoTW has no mode for it, -2 if out is too small. */
int sbx_logj_lotw_mode(const char *mode, const char *submode, uint8_t *out, uint32_t cap);

/* What the LoTW writer does with a PROP_MODE: 0 keep, 1 drop the field,
 * 2 leave the whole contact out. */
int sbx_logj_lotw_prop(const char *prop);

/* 1 if PROP_MODE and SAT_NAME are an allowed pair for LoTW, else 0. */
int sbx_logj_lotw_sat_ok(const char *prop, const char *sat_name);

/* A contact, as C fills it in (write) or reads it back (read). Strings may
 * be NULL (empty). their_park/my_park and the SOTA and WWFF forms carry the
 * activity references; on write the matching SIG fields are filled too. */
struct sbx_logj_entry {
    const char *call;
    uint32_t date;       /* YYYYMMDD */
    uint32_t time;       /* HHMMSS */
    uint32_t freq_hz;
    uint32_t freq_rx_hz; /* 0 = same as transmit */
    const char *mode;
    const char *submode;
    const char *rst_sent;
    const char *rst_rcvd;
    const char *name;
    const char *grid;
    const char *state;
    uint32_t dxcc;
    const char *their_park;
    const char *my_park;
    const char *their_sota;
    const char *my_sota;
    const char *their_wwff;
    const char *my_wwff;
    const char *prop_mode;
    const char *sat_name;
    const char *tx_pwr;
    const char *station_callsign;
    const char *operator_call;
    const char *my_gridsquare;
    const char *my_state;
    const char *comment;
    uint32_t id;      /* APP_SHACKBOX_ID (0 = unnumbered) */
    uint32_t rev;     /* APP_SHACKBOX_REV */
    int deleted;      /* nonzero = a deletion record */
    char tsrc;        /* time source: 'G', 'N', 'H' or 'M' */
    uint8_t conf;     /* confirmations: 1 card, 2 LoTW, 4 eQSL */
};

/* Write a contact as one journal line into out. Bytes written, -1 (NULL),
 * or -2 (buffer too small). 512 bytes suits a normal contact. */
int sbx_logj_write(const struct sbx_logj_entry *e, uint8_t *out, uint32_t cap);

/* Read ADIF from data and call cb(&entry, user) for each whole record. line
 * is the caller's line buffer (512+ bytes). require_ck nonzero reads our
 * journal (every record needs a matching APP_SHACKBOX_CK); zero reads an
 * import (another program's records, no check, taken when they parse whole).
 * Returns the number read, or -1 on a bad argument; *skipped (if not NULL)
 * gets the number skipped. */
int sbx_logj_read(const uint8_t *data, uint32_t len, uint8_t *line, uint32_t line_cap,
                  int require_ck, void (*cb)(const struct sbx_logj_entry *, void *),
                  void *user, uint32_t *skipped);

/* A Bloom filter of calls worked, over a bit array the caller lends. */
void sbx_logj_filter_add(uint8_t *bits, uint32_t len, const char *call);
/* 1 if call may have been added (settle with the table), 0 if never. */
int sbx_logj_filter_maybe(const uint8_t *bits, uint32_t len, const char *call);

/* The worked-before call table (CALLS.IDX): a cache on the card of one
 * 16-byte entry per call worked, sorted by sbx_logj_call_hash32 ascending,
 * read a sector at a time. These let the firmware settle a filter "maybe"
 * by binary search over sectors the card task reads, without the whole
 * table in RAM. */
#define SBX_LOGJ_CALLTABLE_ENTRY      16   /* bytes a call-table entry takes */
#define SBX_LOGJ_CALLTABLE_PER_SECTOR 32   /* entries in a 512-byte sector */

/* The band id (0..n, or 255 for an unknown band) a transmit frequency in Hz
 * falls in; the worked-before table keys on it. */
int sbx_logj_band_id(uint32_t freq_hz);
/* The call hash of a 16-byte call-table entry (the binary-search key). */
uint32_t sbx_logj_calltable_hash(const uint8_t *entry);
/* 1 if a 16-byte call-table entry shows the call worked on band (from
 * sbx_logj_band_id) and class (0 CW, 1 PHONE, 2 IMAGE, 3 DATA), else 0. */
int sbx_logj_calltable_worked(const uint8_t *entry, int band, int class);

/* Check an index file against the record count the log holds now. 0 good,
 * -1 not an index, -2 short, -3 stale (wrong count), -4 bad CRC. */
int sbx_logj_index_check(const uint8_t *file, uint32_t len, uint32_t records_now);

/* Status lines (LOG.STA). service: 0 LOTW, 1 QRZ, 2 CLUBLOG, 3 EQSL,
 * 4 HAMQTH, 5 WAVELOG. state: 0 WAITING, 1 SENT, 2 DONE, 3 REFUSED, 4 HELD,
 * 5 CONFIRMED. */
int sbx_logj_status_write(uint32_t id, uint32_t rev, int service, int state, uint32_t yyyymmdd,
                          uint8_t *out, uint32_t cap);
/* 0 and fills the out params (any may be NULL), or -1 for a bad line. */
int sbx_logj_status_parse(const uint8_t *line, uint32_t len, uint32_t *id, uint32_t *rev,
                          int *service, int *state, uint32_t *yyyymmdd);

/* 1 if an ADIF file's header names LoTW as its PROGRAMID (so a LoTW
 * confirmation may be trusted from it), else 0. */
int sbx_logj_file_is_lotw(const uint8_t *data, uint32_t len);

/* Export (the LOG app, on crates/logbook export). A format code: */
enum {
    SBX_LOGJ_EXPORT_FULL,   /* plain ADIF 3.1.8, every field */
    SBX_LOGJ_EXPORT_POTA,
    SBX_LOGJ_EXPORT_WWFF,
    SBX_LOGJ_EXPORT_SOTA,
    SBX_LOGJ_EXPORT_TQSL,   /* what the ARRL's TQSL signs */
};
/* Write a format's ADIF header into out. Length, or -1 (unknown/too small). */
int sbx_logj_export_header(int format, uint8_t *out, uint32_t cap);
/* Write one record rec[0..n] for format into out, only if its date is in
 * [from, to] (0 = open). my_call fills STATION_CALLSIGN when empty. line is a
 * 512+ byte parse scratch. Returns the bytes written, 0 (out of range or not
 * in this format), or -1 (bad arg / out too small). */
int sbx_logj_export_record(const uint8_t *rec, uint32_t n, int format,
                           const char *my_call, uint32_t from, uint32_t to,
                           uint8_t *line, uint32_t line_cap, uint8_t *out, uint32_t cap);

/* Import dedup: fill one record's key (call hash, band, class, a linear
 * seconds stamp). Two records are the same contact when call/band/class match
 * and the stamps differ by 1800 or less. Returns 2 (a contact with a real
 * time), 1 (a contact with no usable time: keep, never dedup), 0 (no call:
 * skip). line is a 512+ byte parse scratch. */
int sbx_logj_import_key(const uint8_t *rec, uint32_t n, uint8_t *line, uint32_t line_cap,
                        uint32_t *call_hash, int *band, int *cls, int64_t *stamp);

#ifdef __cplusplus
}
#endif
#endif
