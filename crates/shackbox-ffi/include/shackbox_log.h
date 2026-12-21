/* QSO log for ShackBox (shackbox-modes, crates/logbook and
 * crates/shackbox-ffi/src/log_if.rs). 256 contacts in RAM; the ARM side
 * appends each ADIF record to a file on the card as it is made and reloads
 * the file at start. Dates are UTC YYYYMMDD, times UTC HHMMSS, frequency in
 * Hz: no floating point. Integers and pointers only. */
#ifndef SHACKBOX_LOG_H
#define SHACKBOX_LOG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Strings may be NULL (left empty). */
struct sbx_log_entry {
    const char *call;
    uint32_t    date;        /* YYYYMMDD */
    uint32_t    time;        /* HHMMSS */
    uint32_t    freq_hz;
    const char *mode;        /* "CW", "USB", "FM", "FT8", "FT4", "PSK31", "DMR" ...: an ADIF 3.1.8
                                mode or submode name; the record gets MODE and SUBMODE */
    const char *rst_sent;
    const char *rst_rcvd;
    const char *name;
    const char *grid;
    const char *my_park;     /* our park when activating, "K-1234" */
    const char *their_park;  /* their park, for park to park */
};

void sbx_log_set_call(const char *call);   /* our call, written into every record */
void sbx_log_clear(void);                  /* RAM only; the file is not touched */

/* 0, or -1 bad call, -2 bad date, -3 bad time, -4 no mode, -5 log full.
 * A dupe is added (it happened): ask sbx_log_is_dupe first to warn. */
int  sbx_log_add(const struct sbx_log_entry *e);
int  sbx_log_is_dupe(const char *call, uint32_t date, uint32_t freq_hz, const char *mode);
int  sbx_log_count(void);
/* Contacts that count for a POTA activation (each call, band, kind of mode once). */
int  sbx_log_unique(uint32_t date, const char *park);

/* ADIF out: header once at the top of a new file, then each record as it is
 * made (500 bytes is always enough). Bytes written, or -1. */
int  sbx_log_header(uint8_t *out, uint32_t cap);
int  sbx_log_record(uint32_t index, uint8_t *out, uint32_t cap);
/* ADIF in: returns how many valid records were added. */
int  sbx_log_load(const uint8_t *data, uint32_t len);

#ifdef __cplusplus
}
#endif
#endif
