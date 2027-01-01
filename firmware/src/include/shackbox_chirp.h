/* CHIRP's generic CSV into ShackBox's memory channels (the chirp crate;
 * docs/cloud/chirp-import.md). For MENU > RADIO > MEMORY > CHIRP's IMPORT.
 *
 * Every byte of state is the caller's: a work area of
 * sbx_chirp_work_size() bytes (about 1.3 kB, any alignment; from the heap
 * while the page is open), and for a whole-file convert the channel,
 * report and text buffers. No static state; one task.
 *
 * Two ways to use it:
 *   - streaming: sbx_chirp_feed_in() with the file as it comes off the
 *     card, one row out at a time, then sbx_chirp_end_in() until it
 *     returns 0;
 *   - whole file: sbx_chirp_convert_in(), which also writes MEMORY.CSV
 *     (CH,FREQUENCY,MODE,NAME: the format every build already reads) and
 *     MEMEXT.CSV (the side table of duplex, offset, tones, DCS, skip,
 *     narrow, receive-only mark and comment).
 *
 * Transmit: a channel whose receive or transmit frequency is outside the
 * radio's amateur bands (tx_guard's US or Japan table, narrowed by the
 * stock plan when given), whose duplex is "off", or whose mode never
 * transmits (WFM) comes out RECEIVE-ONLY (rx_only = the reason). Nothing
 * here changes Transmit, Max TX Power, PTT or band limits, and nothing
 * keys the radio: tx_guard still decides at every key-up.
 *
 * No float or double anywhere. */
#ifndef SHACKBOX_CHIRP_H
#define SHACKBOX_CHIRP_H

#include <stdint.h>

#define SBX_CHIRP_MEM_LINE_MAX 48       /* a MEMORY.CSV line, CRLF included */
#define SBX_CHIRP_EXT_LINE_MAX 140      /* a MEMEXT.CSV line, CRLF included */
#define SBX_CHIRP_MEM_TEXT_MAX 4903     /* a whole MEMORY.CSV of 100 channels */
#define SBX_CHIRP_EXT_TEXT_MAX 14152    /* a whole MEMEXT.CSV of 100 channels */
#define SBX_CHIRP_CHAN_SIZE 108         /* sizeof(sbx_chirp_chan) */
#define SBX_CHIRP_REPORT_SIZE 8         /* sizeof(sbx_chirp_report) */

/* results */
#define SBX_CHIRP_BAD_OPTS (-3)         /* init: region or stock plan out of range */
#define SBX_CHIRP_E_EMPTY (-4)          /* convert: nothing in the file */
#define SBX_CHIRP_E_NOTCHIRP (-5)       /* convert: first row not CHIRP's header */
#define SBX_CHIRP_E_MEM_SMALL (-6)      /* convert: MEMORY.CSV buffer too small */
#define SBX_CHIRP_E_EXT_SMALL (-7)      /* convert: MEMEXT.CSV buffer too small */
#define SBX_CHIRP_E_ARGS (-8)           /* convert: a null pointer with a size */
#define SBX_CHIRP_BAD_WORK (-9)         /* an area not set up by init (or done) */

/* sbx_chirp_header_in */
#define SBX_CHIRP_H_PENDING 0
#define SBX_CHIRP_H_OK 1
#define SBX_CHIRP_H_NOTCHIRP 2
#define SBX_CHIRP_H_EMPTY 3

/* sbx_chirp_report.outcome */
#define SBX_CHIRP_IMPORTED 0
#define SBX_CHIRP_RX_ONLY 1
#define SBX_CHIRP_SKIPPED 2

/* why: 1..4 receive-only reasons, 10.. skip reasons */
#define SBX_CHIRP_WHY_NONE 0
#define SBX_CHIRP_WHY_DUPLEX_OFF 1      /* Duplex "off" */
#define SBX_CHIRP_WHY_MODE_RX_ONLY 2    /* WFM */
#define SBX_CHIRP_WHY_RX_OUTSIDE_BAND 3 /* receive frequency outside the amateur bands */
#define SBX_CHIRP_WHY_TX_OUTSIDE_BAND 4 /* transmit frequency (after duplex/offset) outside them */
#define SBX_CHIRP_WHY_LOCATION 10       /* not 1..100 */
#define SBX_CHIRP_WHY_LOCATION_REPEAT 11
#define SBX_CHIRP_WHY_FREQUENCY 12
#define SBX_CHIRP_WHY_NOT_COVERED 13    /* the receiver does not cover it */
#define SBX_CHIRP_WHY_MODE 14
#define SBX_CHIRP_WHY_DUPLEX 15
#define SBX_CHIRP_WHY_OFFSET 16
#define SBX_CHIRP_WHY_TONE_MODE 17
#define SBX_CHIRP_WHY_TONE 18
#define SBX_CHIRP_WHY_DCS 19
#define SBX_CHIRP_WHY_POLARITY 20
#define SBX_CHIRP_WHY_CROSS_MODE 21
#define SBX_CHIRP_WHY_SKIP 22
#define SBX_CHIRP_WHY_FULL 23           /* no room left in the channel buffer */

/* sbx_chirp_chan.duplex */
#define SBX_CHIRP_DUPLEX_SIMPLEX 0
#define SBX_CHIRP_DUPLEX_PLUS 1
#define SBX_CHIRP_DUPLEX_MINUS 2
#define SBX_CHIRP_DUPLEX_SPLIT 3
#define SBX_CHIRP_DUPLEX_OFF 4

/* sbx_chirp_chan.skip */
#define SBX_CHIRP_SKIP_NONE 0
#define SBX_CHIRP_SKIP_SKIP 1
#define SBX_CHIRP_SKIP_PRIORITY 2

/* sbx_chirp_chan.tx_sq / rx_sq */
#define SBX_CHIRP_SQ_NONE 0
#define SBX_CHIRP_SQ_TONE 1
#define SBX_CHIRP_SQ_DCS 2

/* sbx_chirp_chan.drops (bits): asked for, not kept */
#define SBX_CHIRP_DROP_NAME 1           /* name cut or characters changed */
#define SBX_CHIRP_DROP_COMMENT 2
#define SBX_CHIRP_DROP_DSTAR 4          /* a D-STAR route not kept, or a DVCODE */
#define SBX_CHIRP_DROP_POWER 8          /* a Power value: never imported */

#define SBX_CHIRP_REGION_US 0
#define SBX_CHIRP_REGION_JP 1

typedef struct {
    int32_t region;                     /* SBX_CHIRP_REGION_* (tx_guard's) */
    int32_t stock_plan;                 /* 0..4, or -1 not known */
    int (*can_tune)(uint32_t hz);       /* 1 if receivable; NULL: stock IC-705 coverage */
} sbx_chirp_opts;

typedef struct {
    uint32_t rx_hz;
    uint32_t tx_hz;                     /* 0 for duplex off */
    uint32_t offset_hz;                 /* shift for + and -, TX frequency for split */
    uint16_t tx_tone_dhz, rx_tone_dhz;  /* CTCSS, tenths of Hz, when *_sq TONE */
    uint16_t tx_dcs, rx_dcs;            /* DCS code (023 octal = 19), when *_sq DCS */
    uint8_t ch;                         /* 1..100 */
    uint8_t mode;                       /* RADIO_* */
    uint8_t duplex;                     /* SBX_CHIRP_DUPLEX_* */
    uint8_t skip;                       /* SBX_CHIRP_SKIP_* */
    uint8_t tx_sq, rx_sq;               /* SBX_CHIRP_SQ_* */
    uint8_t tx_dcs_inv, rx_dcs_inv;     /* 1: inverted (CHIRP's R) */
    uint8_t narrow;                     /* NFM */
    uint8_t rx_only;                    /* 0, or SBX_CHIRP_WHY_ 1..4 */
    uint8_t drops;                      /* SBX_CHIRP_DROP_* */
    char name[17];                      /* NUL-terminated, no commas */
    char comment[33];
    char route[3][9];                   /* DV: UR, RPT1, RPT2, 8 characters; "" not set */
} sbx_chirp_chan;

typedef struct {
    uint32_t line;                      /* the file's line the row starts on, from 1 */
    uint8_t ch;                         /* 1..100; 0 when Location was bad */
    uint8_t outcome;                    /* SBX_CHIRP_IMPORTED / _RX_ONLY / _SKIPPED */
    uint8_t why;                        /* SBX_CHIRP_WHY_* */
    uint8_t pad;
} sbx_chirp_report;

typedef struct {
    uint32_t rows, imported, rx_only, skipped;
    uint32_t reports_lost;              /* rows whose report found no room */
    uint32_t mem_len, ext_len;          /* bytes of MEMORY.CSV and MEMEXT.CSV written */
} sbx_chirp_summary;

uint32_t sbx_chirp_work_size(void);
/* 0; -1 mem null, -2 len too small, SBX_CHIRP_BAD_OPTS. @o NULL: US, no
 * stock plan, stock coverage. */
int  sbx_chirp_init_in(void *mem, uint32_t len, const sbx_chirp_opts *o);
void sbx_chirp_work_done(void *work);
/* a new file, same options */
int  sbx_chirp_reset_in(void *work);

/* @n bytes of the file: 1 a row ended (*@rep, and *@chan unless skipped;
 * *@used bytes taken: feed the rest again), 0 all taken, no row */
int  sbx_chirp_feed_in(void *work, const uint8_t *p, uint32_t n, uint32_t *used,
                       sbx_chirp_report *rep, sbx_chirp_chan *chan);
/* the file ended: 1 a last row (call again), 0 done */
int  sbx_chirp_end_in(void *work, sbx_chirp_report *rep, sbx_chirp_chan *chan);
int  sbx_chirp_header_in(void *work);   /* SBX_CHIRP_H_* */

/* a whole file in memory: the reports written (>= 0) or an error.
 * MEMORY.CSV and MEMEXT.CSV are not NUL-terminated; lengths in *@sum. */
int  sbx_chirp_convert_in(void *work, const uint8_t *csv, uint32_t len,
                          sbx_chirp_chan *chans, uint32_t max_chans,
                          sbx_chirp_report *reps, uint32_t max_reps,
                          char *mem, uint32_t mem_size,
                          char *ext, uint32_t ext_size,
                          sbx_chirp_summary *sum);

/* one line of each file (CRLF and a NUL): its length, or -1 */
int  sbx_chirp_memory_line(const sbx_chirp_chan *c, char *out, uint32_t size);
int  sbx_chirp_ext_line(const sbx_chirp_chan *c, char *out, uint32_t size);
/* one MEMEXT.CSV line back: 1 a channel's extras (mode and name are
 * MEMORY.CSV's: use it only if ch and rx_hz match that channel), 0 a
 * comment/blank/header line, -1 bad */
int  sbx_chirp_ext_parse(const char *line, uint32_t len, sbx_chirp_chan *out);

const char *sbx_chirp_why_text(int why);

#endif
