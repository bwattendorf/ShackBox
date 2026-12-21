/* ShackBox POTA activator: park references, the activation log with
 * POTA's duplicate rule and the count of 10 per park per UTC day, ADIF
 * upload files (one per park per day) and reading them back, and the park
 * list on the card looked up a line at a time.
 *
 * The log lives in memory the caller lends; there is no static state:
 *
 *   void *w = malloc(sbx_pota_work_size());
 *   sbx_pota_work_init(w, sbx_pota_work_size());
 *   sbx_pota_set_station(w, "W1BAW");
 *   sbx_pota_set_parks(w, "US-1234");          // or "US-1234,US-5678"
 *   struct sbx_pota_qso q = { "K1ABC", 20261221, 150000, 14062000,
 *                             NULL, "CW", NULL, "599", "579", NULL };
 *   sbx_pota_log(w, &q);                       // 0 new, 1 dupe, <0 refused
 *   sbx_pota_count(w, 20261221, "US-1234");    // valid at SBX_POTA_NEEDED
 *
 * No network code and nothing transmits. docs/cloud/pota-activator.md has
 * the rules and their sources, the file formats and the sizes. One task
 * only. */
#ifndef SHACKBOX_POTA_H
#define SHACKBOX_POTA_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_POTA_NEEDED 10       /* contacts for a valid activation */
#define SBX_POTA_LOG_N 200       /* contacts the log holds */
#define SBX_POTA_REF_MAX 17      /* characters in a reference, NUL not counted */
#define SBX_POTA_MY_PARKS 6      /* our parks at once */
#define SBX_POTA_THEIR_PARKS 4   /* their parks in one park-to-park contact */
#define SBX_POTA_RECORD_MAX 512  /* an ADIF record always fits */
#define SBX_POTA_LINE_MAX 256    /* a park file line buffer that is enough */

/* Negative results. */
#define SBX_POTA_E_BAD_CALL (-1)
#define SBX_POTA_E_BAD_DATE (-2)
#define SBX_POTA_E_BAD_TIME (-3)
#define SBX_POTA_E_NO_MODE (-4)
#define SBX_POTA_E_NO_BAND (-5)
#define SBX_POTA_E_NO_PARK (-6)       /* no park of ours set */
#define SBX_POTA_E_SELF (-7)          /* their call is ours */
#define SBX_POTA_E_BAD_REF (-8)       /* not a park reference */
#define SBX_POTA_E_TOO_MANY (-9)      /* more parks than a list holds */
#define SBX_POTA_E_FULL (-10)
#define SBX_POTA_E_SITES_FULL (-11)   /* too many different park sets */
#define SBX_POTA_BAD_WORK (-20)       /* work not made by sbx_pota_work_init */
#define SBX_POTA_E_PARK_READ (-30)    /* the read callback failed */
#define SBX_POTA_E_PARK_LONG (-31)    /* a line longer than the buffer */
#define SBX_POTA_E_PARK_BAD (-32)     /* a park line with a bad field */
#define SBX_POTA_E_PARK_UNSORTED (-33)
#define SBX_POTA_E_PARK_DUP (-34)
#define SBX_POTA_E_PARK_BUF (-35)     /* buffer under 32 bytes */

uint32_t sbx_pota_work_size(void);
/* 0, -1 null, -2 too small. Any alignment. */
int sbx_pota_work_init(void *mem, uint32_t len);
void sbx_pota_work_done(void *work);

/* "us-1234 " -> "US-1234" into out (cap bytes, NUL added): its length,
 * or -1 (not a reference, or does not fit). */
int sbx_pota_ref_check(const char *in, char *out, uint32_t cap);

int sbx_pota_set_station(void *work, const char *call);
/* Our parks from now on, comma separated: the site number, or <0. */
int sbx_pota_set_parks(void *work, const char *list);

struct sbx_pota_qso {
    const char *call;
    uint32_t date;          /* UTC YYYYMMDD */
    uint32_t time;          /* UTC HHMMSS */
    uint32_t freq_hz;       /* 0: give band */
    const char *band;       /* ADIF band ("20M"), used when freq_hz has none */
    const char *mode;       /* ADIF MODE ("CW", "SSB", "MFSK") */
    const char *submode;    /* ADIF SUBMODE ("FT4") or NULL */
    const char *rst_sent;
    const char *rst_rcvd;
    const char *their_parks; /* park to park: "US-0005" or "US-0005,US-0006" */
};

/* 0 logged, 1 logged but a duplicate (not counted, not exported), <0. */
int sbx_pota_log(void *work, const struct sbx_pota_qso *q);
/* 1 would be a duplicate at the current parks, 0 not, <0 bad contact. */
int sbx_pota_is_dupe(void *work, const struct sbx_pota_qso *q);
/* Contacts toward the 10 from park on UTC date. */
int sbx_pota_count(void *work, uint32_t date, const char *park);
int sbx_pota_len(void *work);
int sbx_pota_clear(void *work);
/* The k-th park (0, 1, ...) used on date, one upload file each: its
 * length into out, -1 when there is none. */
int sbx_pota_park_of_day(void *work, uint32_t date, uint32_t k, char *out, uint32_t cap);

/* ADIF: the header, then records until 0. cursor: two u32s, start 0, 0.
 * Length, 0 at the end, -1 out too small (cursor unchanged), <0. */
int sbx_pota_adif_header(uint8_t *out, uint32_t cap);
int sbx_pota_adif_next(void *work, uint32_t date, const char *park, uint32_t *cursor,
                       uint8_t *out, uint32_t cap);
/* Load one record from data at *pos (moved on): 0 logged, 1 dupe, 2 the
 * end, <0 that record refused. Its parks become the current ones: set
 * yours again afterwards. */
int sbx_pota_adif_load(void *work, const uint8_t *data, uint32_t len, uint32_t *pos);

/* The park file (CSV, sorted; format in docs/cloud/pota-activator.md),
 * read through a callback: fill buf from byte off, give the bytes read
 * (fewer only at the end of the file) or -1. */
typedef int (*sbx_pota_read_fn)(void *ctx, uint32_t off, uint8_t *buf, uint32_t cap);

struct sbx_pota_park {
    char reference[18];
    char name[49];
    char location[25];
    char grid[9];
    uint8_t has_pos;
    int32_t lat_e6;         /* micro-degrees, north and east positive */
    int32_t lon_e6;
};

/* 1 found, 0 not in the file, <0. buf: one line (SBX_POTA_LINE_MAX). */
int sbx_pota_park_find(sbx_pota_read_fn read, void *ctx, uint32_t file_len,
                       uint8_t *buf, uint32_t cap, const char *reference,
                       struct sbx_pota_park *out);
/* *off: where the first park at or after reference starts. 0 or <0. */
int sbx_pota_park_from(sbx_pota_read_fn read, void *ctx, uint32_t file_len,
                       uint8_t *buf, uint32_t cap, const char *reference, uint32_t *off);
/* The park at or after *off (moved past it): 1, 0 at the end, <0. */
int sbx_pota_park_next(sbx_pota_read_fn read, void *ctx, uint32_t file_len,
                       uint8_t *buf, uint32_t cap, uint32_t *off, struct sbx_pota_park *out);
/* The whole file: the number of parks, or <0 with the line in *line. */
int sbx_pota_park_check(sbx_pota_read_fn read, void *ctx, uint32_t file_len,
                        uint8_t *buf, uint32_t cap, uint32_t *line);

#ifdef __cplusplus
}
#endif

#endif
