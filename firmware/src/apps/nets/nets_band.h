/* The amateur bands a net's frequency falls in, for the NETS app's band
 * filter (nets_band.c). Pure: a table of [lo, hi) in Hz and a short name,
 * no LVGL, no board, so tests/test_nets.c checks it. A frequency outside
 * every band is NETS_BAND_OTHER. */
#ifndef NETS_BAND_H
#define NETS_BAND_H

#include <stdint.h>

#define NETS_BAND_ALL   (-1)            /* the filter: every band */
#define NETS_BAND_OTHER (-2)            /* a frequency in no listed band */

/* how many bands the table has (ids 0 .. nets_band_count()-1) */
int nets_band_count(void);
/* the band @hz is in: 0 .. count-1, or NETS_BAND_OTHER */
int nets_band_of(uint32_t hz);
/* a band's short name ("20m", "70cm"); "" for an id out of range */
const char *nets_band_name(int band);

#endif
