/* DX cluster spots for ShackBox (shackbox-modes, crates/dxcluster and
 * crates/shackbox-ffi/src/dxc_if.rs): parse a DX cluster telnet stream
 * into spots, WWV/WCY solar indices and announcements; keep the recent
 * spots in a fixed store with dedup and age-out; resolve a spotted call
 * to its continent and DXCC entity from a built-in prefix table; filter
 * by band, mode and continent; and mark spots "needed" against the log's
 * worked list.
 *
 * The firmware owns the telnet socket. This library has NO network code
 * and NOTHING here transmits: it only turns bytes into structured data.
 *
 * Typical use (the DX cluster page):
 *   mem = malloc(sbx_dxc_work_size());  sbx_dxc_work_init(mem, size);
 *   sbx_dxc_config(mem, 900, 3600, 200);   // dedup 15 min, age 1 h, 200 Hz
 *   // worked list from the logbook, for needed marks:
 *   sbx_dxc_worked_add(mem, 230, 0xFF, 0); // worked Germany, any band/mode
 *   // each read from the socket:
 *   int added = sbx_dxc_feed(mem, buf, n, now_seconds);
 *   // showing the list (newest first), only EU FT8/CW on 20 m:
 *   sbx_dxc_set_filter(mem, sbx_dxc_band_bit(sbx_dxc_band_of(14074000)),
 *                      (1u<<SBX_DXC_MODE_FT8)|(1u<<SBX_DXC_MODE_CW),
 *                      1u<<SBX_DXC_CONT_EU);
 *   for (int i = 0; sbx_dxc_get_filtered(mem, i, &sp) == 1; i++) draw(&sp);
 *   // solar / announcement lines as they arrive:
 *   if (sbx_dxc_last_kind(mem) == SBX_DXC_KIND_WWV) { ... }
 *
 * MEMORY THE CALLER LENDS: sbx_dxc_work_size() bytes (about 12 kB, any
 * alignment), the caller's until sbx_dxc_work_done(). A work not made, or
 * done, makes the calls return -1 (or 0). Integers and pointers only; one
 * task. Times are the caller's seconds counter. Frequencies are Hz. The
 * prefix table covers the common callsign blocks; an unknown call has
 * dxcc 0, continent "" and is never marked needed. Tested on the PC only. */
#ifndef SHACKBOX_DXC_H
#define SHACKBOX_DXC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Line kinds (sbx_dxc_last_kind, sbx_dxc_feed_line). */
#define SBX_DXC_KIND_IGNORE 0
#define SBX_DXC_KIND_SPOT 1
#define SBX_DXC_KIND_WWV 2
#define SBX_DXC_KIND_WCY 3
#define SBX_DXC_KIND_ANNOUNCE 4

/* Mode classes (sbx_dxc_spot.mode; bit position in the mode filter mask). */
#define SBX_DXC_MODE_UNKNOWN 0
#define SBX_DXC_MODE_CW 1
#define SBX_DXC_MODE_PHONE 2
#define SBX_DXC_MODE_FT8 3
#define SBX_DXC_MODE_FT4 4
#define SBX_DXC_MODE_RTTY 5
#define SBX_DXC_MODE_PSK 6
#define SBX_DXC_MODE_DIGI 7

/* Continents (bit position in the continent filter mask). */
#define SBX_DXC_CONT_NA 0
#define SBX_DXC_CONT_SA 1
#define SBX_DXC_CONT_EU 2
#define SBX_DXC_CONT_AF 3
#define SBX_DXC_CONT_AS 4
#define SBX_DXC_CONT_OC 5
#define SBX_DXC_CONT_AN 6

/* Needed marks (sbx_dxc_spot.needed). */
#define SBX_DXC_NEEDED_UNKNOWN 0   /* call not resolved to an entity */
#define SBX_DXC_NEEDED_WORKED 1    /* worked this entity/band/mode */
#define SBX_DXC_NEEDED_NEWSLOT 2   /* entity worked, not this band/mode */
#define SBX_DXC_NEEDED_NEWENTITY 3 /* entity never worked */

struct sbx_dxc_spot {
    uint8_t dx[17];       /* spotted station, NUL-terminated */
    uint8_t spotter[17];  /* who reported it */
    uint32_t freq_hz;
    uint8_t comment[41];
    int32_t mode;         /* SBX_DXC_MODE_* */
    int32_t band;         /* band index, or -1 out of band */
    int32_t utc_min;      /* minutes since 00:00 UTC, or -1 */
    int64_t first;        /* first seen (caller's seconds) */
    int64_t last;         /* last seen */
    uint32_t count;       /* times reported */
    uint32_t dxcc;        /* ADIF DXCC entity code, or 0 unknown */
    uint8_t continent[3]; /* "EU"/"NA"/... NUL-terminated, or "" */
    int32_t needed;       /* SBX_DXC_NEEDED_* */
};

struct sbx_dxc_solar {
    int32_t sfi; /* -1 if absent */
    int32_t a;
    int32_t k;
    int32_t r; /* WCY only; -1 for WWV */
    int32_t utc_hour;
};

struct sbx_dxc_announce {
    uint8_t from[17];
    uint8_t text[81];
};

/* Work area. */
uint32_t sbx_dxc_work_size(void);
int sbx_dxc_work_init(void *mem, uint32_t len);
void sbx_dxc_work_done(void *w);

/* Configuration. */
void sbx_dxc_config(void *w, int64_t dedup_window_s, int64_t max_age_s, uint32_t freq_tol_hz);
void sbx_dxc_clear(void *w);
void sbx_dxc_set_filter(void *w, uint32_t bands, uint32_t modes, uint32_t continents);

/* Feeding the stream. sbx_dxc_feed returns new spots stored this call;
 * sbx_dxc_feed_line parses one complete line and returns its kind. */
int sbx_dxc_feed(void *w, const uint8_t *buf, int len, int64_t now);
int sbx_dxc_feed_line(void *w, const uint8_t *buf, int len, int64_t now);
int sbx_dxc_last_kind(void *w);
int sbx_dxc_last_solar(void *w, struct sbx_dxc_solar *out);
int sbx_dxc_last_announce(void *w, struct sbx_dxc_announce *out);

/* The store (newest first). */
int sbx_dxc_count(void *w);
int sbx_dxc_get(void *w, int i, struct sbx_dxc_spot *out);
int sbx_dxc_count_filtered(void *w);
int sbx_dxc_get_filtered(void *w, int i, struct sbx_dxc_spot *out);
void sbx_dxc_prune(void *w, int64_t now);

/* Worked list for needed marks (band 0xFF = any, mode 0 = any). */
void sbx_dxc_worked_clear(void *w);
int sbx_dxc_worked_add(void *w, uint16_t dxcc, uint8_t band, int32_t mode);

/* Stateless helpers. */
int sbx_dxc_resolve(const uint8_t *call, int len, uint16_t *out_dxcc, uint8_t *out_cont);
uint32_t sbx_dxc_band_bit(uint8_t idx);
int sbx_dxc_band_of(uint32_t hz);

#ifdef __cplusplus
}
#endif

#endif
