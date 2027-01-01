/* The repeater directory by GPS (rptdir.c, docs/RPTDIR.md): what the
 * page and the card's side share, no card and no screen in it, so the
 * host tests reach all of it.
 *
 * The list is the user's own, REPEATER.CSV in \SHACKBOX\CONFIG (sd_paths.h
 * SDF_REPEATER; format: shackbox-modes docs/REPEATERS.md). No list ships:
 * published directories have their own terms (RepeaterBook's and
 * RadioReference's data may not be redistributed). The library
 * (shackbox_rptdir.h) reads it a line at a time and keeps the 16 nearest
 * that pass the filter.
 *
 * A repeater picked is tuned to its output frequency in its mode, and
 * its shift and tone set as a MEMORY channel's are (rptlist.h rpt_mem_of,
 * mem_extra.h; the page does that: the ROUTE app shares this file).
 * Nothing here transmits. */
#ifndef RPTDIR_H
#define RPTDIR_H

#include <stdint.h>
#include "memory.h"
#include "shackbox_rptdir.h"

#define RPTDIR_N    16                  /* the library keeps this many */
#define RPTDIR_LINE 256                 /* a line longer than this: cut (the library counts it bad) */

/* the filters the page steps through */
#define RPTDIR_RANGES { 25, 50, 100, 250, 0 }   /* km, 0 any */
#define RPTDIR_N_RANGES 5
#define RPTDIR_N_BANDS 5                /* all, 2 m, 70 cm, 6 m, 10 m */
uint32_t rptdir_range_km(int i);        /* i 0..RPTDIR_N_RANGES-1 (else the first) */
uint32_t rptdir_band_mask(int i);       /* SBX_RPT_BAND_* bits, 0 all */
const char *rptdir_band_name(int i);    /* "All", "2 m" .. */
#define RPTDIR_CONE 60                  /* AHEAD: within 60 degrees of the course */
#define RPTDIR_MOVED_E7 100000          /* a new search once the radio moved 0.01 degree (about 1 km) */
int rptdir_moved(int32_t lat1, int32_t lon1, int32_t lat2, int32_t lon2);

/* what the radio is tuned to for @r: 0 and *@hz, *@mode (RADIO_*), or -1
 * when @can_tune (radio_can_tune) says the receiver does not cover it */
int rptdir_tune(const struct sbx_rpt *r, int (*can_tune)(uint32_t hz), uint32_t *hz, int *mode);
uint32_t rptdir_hz(uint32_t khz);       /* .x12 .x37 .x62 .x87 are the 12.5 kHz channels the library's kHz cut: 500 Hz more */
int rptdir_radio_mode(int sbx_mode);    /* SBX_RPT_* to RADIO_* (FM for the unknown) */
const char *rptdir_mode_name(int sbx_mode);     /* "FM", "DV", "DMR" .. */

/* the texts: "146.940", "-0.600" ("" simplex), "100.0" or "D023" ("" none) */
void rptdir_freq_text(char *t, int size, uint32_t khz);
void rptdir_offset_text(char *t, int size, int32_t offset_khz);
void rptdir_tone_text(char *t, int size, int32_t tone_dhz, int32_t dcs);
/* "2.4 km", "850 m", "120 km"; the bearing as "NE" */
void rptdir_dist_text(char *t, int size, uint32_t m);
const char *rptdir_compass(int32_t deg);
/* a list row: "146.940 -0.600 100.0  FM   2.4 km  NE K1ABC Hill", columns
 * as the page's heads */
void rptdir_row(char *t, int size, const struct sbx_rpt *r);

/* a MEMORY channel for @r (the output, the mode, "CALL NAME" cut to
 * MEM_NAME; its shift and tone: rpt_mem_of): 0, or -1 when there is no frequency */
int rptdir_mem_of(const struct sbx_rpt *r, struct mem_ch *c);

/* the text of a file cut into lines, whatever its pieces: @line for each
 * (its end, \n or \r\n, not given); a line past RPTDIR_LINE is given cut */
struct rptdir_lines {
    char buf[RPTDIR_LINE];
    int n;
    uint32_t lines;
};
void rptdir_lines_init(struct rptdir_lines *l);
void rptdir_lines_feed(struct rptdir_lines *l, const char *t, int n, void (*line)(const char *s, int n));
void rptdir_lines_end(struct rptdir_lines *l, void (*line)(const char *s, int n));

#endif
