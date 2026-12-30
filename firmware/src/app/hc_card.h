/* The card's part of the HamClock web page (hc_card.c; docs/HAMCLOCK_WEB.md),
 * in the remote task's turn (main.c card_poll), the card's owner:
 *
 *   WORLD.MAP's bytes as they are on the card (\SHACKBOX\MAPS, else
 *   \IC-705; about 6 KB; the CLOCK page's map) for GET /hamclock/world.map:
 *   read when the Wi-Fi task first asks (hc_map_want), kept in the heap
 *   while browsers ask for it, given back HC_MAP_KEEP_S after the last
 *   one is sent. Read only.
 *
 *   NOAA SWPC's solar files, copied to \SHACKBOX\CONFIG (else \IC-705)
 *   under 8.3 names (the FAT code has no long names):
 *     KP.JSN       products/noaa-planetary-k-index.json
 *     F107.JSN     json/f107_cm_flux.json
 *     XRAY.JSN     json/goes/primary/xrays-6-hour.json
 *     DSOLAR.TXT   text/daily-solar-indices.txt
 *     DGEOMAG.TXT  text/daily-geomagnetic-indices.txt
 *     WEATHER.BIN  the WEATHER page's record (\SHACKBOX\CONFIG): its space
 *                  weather, NOAA's scales too (hc_feed_wx)
 *   each read at the first turn with a card and again when it changes
 *   (looked at every HC_SOLAR_EVERY_S, or at once after hc_solar_reload),
 *   its newest values kept (hc_feed_solar). A file longer than
 *   HC_SOLAR_MAX is read in part: its newest end (the head of F107.JSN,
 *   which lists the newest first; the tail of the others), cut to whole
 *   records (hc_solar_trim). Read only; the radio never fetches them. */
#ifndef HC_CARD_H
#define HC_CARD_H

#include <stdint.h>

#define HC_MAP_KEEP_S    120
#define HC_SOLAR_EVERY_S 900
#define HC_SOLAR_MAX     16384           /* a file read at most: whole sectors */
#define HC_SOLAR_FILES   6

enum { HC_MAP_NONE, HC_MAP_READING, HC_MAP_OK, HC_MAP_NOFILE, HC_MAP_NOCARD, HC_MAP_NOMEM, HC_MAP_BAD };

/* ---- the Wi-Fi task */
/* WORLD.MAP wanted at @now_s (world_feed_now()): HC_MAP_OK and it is held
 * (*@data, *@len) until hc_map_drop; HC_MAP_READING: ask again soon; the
 * others: not to be had */
int hc_map_want(uint32_t now_s, const uint8_t **data, uint32_t *len);
void hc_map_drop(void);

/* ---- any task: the solar files looked at again at the next turn */
void hc_solar_reload(void);
/* the solar files read so far (for the console and the tests) */
int hc_solar_read_count(void);

/* ---- the remote task, at its turn */
void hc_card_poll(uint32_t now_s);

/* ---- pure, for the tests */
/* the part of a file of @size to read (kind SBX_HC_*): from *@off (a
 * sector's start) for *@n bytes */
void hc_solar_window(int kind, uint32_t size, uint32_t *off, uint32_t *n);
/* @buf (@n bytes read from @off of a file of @size) cut to whole records,
 * in place: the length from *@start, or -1 if no whole record is left */
int hc_solar_trim(int kind, uint8_t *buf, uint32_t n, uint32_t off, uint32_t size, uint32_t *start);

#endif
