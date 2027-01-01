/* The weather fax stations the STATION key offers, and where to tune for
 * them. From the US National Weather Service's "Worldwide Marine
 * Radiofacsimile Broadcast Schedules" (7 March 2025; public domain), its
 * stations still on the air; all send 120 lines a minute, IOC 576.
 * The times are in that booklet, not here: they change. */
#ifndef WEFAX_ST_H
#define WEFAX_ST_H

#include <stdint.h>

#define WEFAX_STATIONS 16
#define WEFAX_FREQS    5                /* the most one station has */
#define WEFAX_LPM      120
#define WEFAX_BELOW    1900             /* USB: tuned this far below the assigned frequency */

struct wefax_station {
    const char *name;
    uint32_t hz[WEFAX_FREQS];           /* as assigned (the picture's middle); 0 no more */
};

extern const struct wefax_station wefax_stations[WEFAX_STATIONS];

uint32_t wefax_dial(uint32_t assigned_hz);      /* the dial, USB */
int wefax_freqs(int station);                   /* how many it has; 0 no such station */
/* the station and frequency the dial is on, within 300 Hz: 0, or -1 */
int wefax_find(uint32_t dial_hz, int *station, int *freq);

#endif
