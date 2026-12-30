/* The satellites from the card (sat_list.c): \IC-705\SAT\TLE.TXT, element
 * sets as CelesTrak and AMSAT publish them (a name line, then lines 1 and
 * 2; or the two lines alone), and \IC-705\SAT\SATS.TXT, the operator's
 * list of satellites and downlinks, one a line:
 *
 *     # NORAD  downlink MHz  mode  name
 *     25544    145.800       FM    ISS
 *     44909    435.640       USB   RS-44
 *
 * mode: FM, USB, LSB, CW or AM; the name is optional (the TLE's name line
 * is used then), at most 15 characters shown. After it, if it can be
 * worked, its uplink:
 *
 *     27607  436.795  FM   SO-50  up=145.850 tone=67.0 arm=74.4
 *     44909  435.640  USB  RS-44  up=145.965 inv pass=60
 *
 * up= the uplink, MHz (a transponder's: the middle of its passband, as
 * the downlink's); tone= the CTCSS tone, Hz; arm= the one that switches
 * it on first; inv a transponder that inverts; pass= its width, kHz (20
 * if not said). An uplink with a doubtful word in it is left out whole.
 * With SATS.TXT, only the
 * satellites it lists are loaded, in its order; without it, the first
 * SAT_MAX element sets, with no downlink (TRACK needs one). No card access
 * here: the files' bytes come in (tests/test_sat_list.c). Doubles (the
 * TLE's), so the sat task only. */
#ifndef SAT_LIST_H
#define SAT_LIST_H

#include <stdint.h>
#include "sat_sgp4.h"

#define SAT_MAX  24
#define SAT_NAME 16

enum { SAT_MODE_NONE, SAT_MODE_FM, SAT_MODE_USB, SAT_MODE_LSB, SAT_MODE_CW, SAT_MODE_AM };

/* its uplink */
struct sat_up {
    uint32_t hz;                        /* as the satellite hears it; 0: none */
    uint32_t half_hz;                   /* a transponder's passband: this far each way; 0 FM */
    uint16_t tone, arm;                 /* CTCSS, tenths of a hertz; 0 none */
    uint8_t inv;                        /* 1: it inverts */
};

struct sat_entry {
    struct sat_tle tle;
    char name[SAT_NAME];
    uint32_t down_hz;                   /* 0: none known */
    uint8_t mode;                       /* SAT_MODE_* */
    struct sat_up up;
};

struct sat_set {
    int n;
    struct sat_entry e[SAT_MAX];
    /* what the files held, for the page's note */
    int tle_sets;                       /* element sets read */
    int tle_bad;                        /* line pairs refused (checksum, fields) */
    int sats_lines;                     /* SATS.TXT entries read */
    int sats_bad;                       /* SATS.TXT lines not understood */
    int up_bad;                         /* uplinks in it not understood: receive only */
    int missing;                        /* listed in SATS.TXT, no element set in TLE.TXT */
    uint32_t first_missing;             /* ... the first such catalogue number */
    int more;                           /* more than SAT_MAX wanted: the rest left out */
};

/* one SATS.TXT line of @n characters: 1 an entry, 0 blank or a comment,
 * -1 not understood. @name gets up to SAT_NAME - 1 characters ("" none). */
int sat_list_line(const char *l, int n, uint32_t *catalog, uint32_t *down_hz, int *mode, char *name);
/* the uplink of that line, @mode its mode: 1 into @up; 0 none said; -1 not
 * understood (@up all 0) */
int sat_list_up(const char *l, int n, int mode, struct sat_up *up);
/* the mode's word ("FM"), "" for none */
const char *sat_list_mode_name(int mode);
/* @s from the files' bytes; @sats may be 0 (no SATS.TXT). Returns s->n. */
int sat_list_build(struct sat_set *s, const char *tle, int tn, const char *sats, int sn);

#endif
