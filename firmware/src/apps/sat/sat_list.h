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
 * is used then), at most 15 characters shown. With SATS.TXT, only the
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

struct sat_entry {
    struct sat_tle tle;
    char name[SAT_NAME];
    uint32_t down_hz;                   /* 0: none known */
    uint8_t mode;                       /* SAT_MODE_* */
};

struct sat_set {
    int n;
    struct sat_entry e[SAT_MAX];
    /* what the files held, for the page's note */
    int tle_sets;                       /* element sets read */
    int tle_bad;                        /* line pairs refused (checksum, fields) */
    int sats_lines;                     /* SATS.TXT entries read */
    int sats_bad;                       /* SATS.TXT lines not understood */
    int missing;                        /* listed in SATS.TXT, no element set in TLE.TXT */
    uint32_t first_missing;             /* ... the first such catalogue number */
    int more;                           /* more than SAT_MAX wanted: the rest left out */
};

/* one SATS.TXT line of @n characters: 1 an entry, 0 blank or a comment,
 * -1 not understood. @name gets up to SAT_NAME - 1 characters ("" none). */
int sat_list_line(const char *l, int n, uint32_t *catalog, uint32_t *down_hz, int *mode, char *name);
/* the mode's word ("FM"), "" for none */
const char *sat_list_mode_name(int mode);
/* @s from the files' bytes; @sats may be 0 (no SATS.TXT). Returns s->n. */
int sat_list_build(struct sat_set *s, const char *tle, int tn, const char *sats, int sn);

#endif
