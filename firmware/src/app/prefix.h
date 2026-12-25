/* A callsign's approximate place from its prefix (prefix.c), for the
 * world map's digital voice callers, who send no position: the ITU's call
 * sign series give the country, a table (prefix_tab.c, made by
 * tools/mkprefix.py from Natural Earth's public-domain label points) a
 * point in it; in the USA, Canada and Australia the call's digit picks
 * the call district or area. Only ever approximate: a country's middle,
 * a district's populated part, and calls that moved with their holders. */
#ifndef PREFIX_H
#define PREFIX_H

#include <stdint.h>

struct prefix_range {
    char lo[4], hi[4];                  /* calls whose first strlen(lo) characters are lo..hi */
    uint8_t place;                      /* in prefix_places */
};

struct prefix_place {
    int16_t lat_cd, lon_cd;             /* hundredths of a degree */
    uint8_t regions;                    /* 1: the next ten places are its regions, by the call's digit 0..9 */
};

extern const struct prefix_range prefix_ranges[];
extern const struct prefix_place prefix_places[];
extern const int prefix_n_ranges;
extern const char *const prefix_names[];        /* prefix_name.c: each place's country, in its order */
extern const int prefix_n_names;

/* @call's approximate place, degrees x 10^6: 0, or -1 (not a call, or no
 * series it falls in). A prefix before or after a '/' is the place
 * ("VE3/N0CALL", "N0CALL/EA8"); /P, /M, /MM, /AM, /QRP and the like are
 * not; a lone digit after it is the call area ("N0CALL/6"). */
int prefix_pos(const char *call, int32_t *lat_e6, int32_t *lon_e6);
/* that place's number in prefix_places (a region's own); -1 none */
int prefix_place_of(const char *call);
/* the same place's country ("United States"; a territory with amateur
 * prefixes of its own is named as itself, "Hawaii"), in English; 0 none */
const char *prefix_country(const char *call);

#endif
