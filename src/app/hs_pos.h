/* Where a station the hotspot heard is, for the CLOCK page's map and the
 * hotspot page (hs_pos.c). Pure: no RTOS, no card, no network.
 *
 * The best place wins (hs_core.h's hs_heard_place keeps it):
 *   1. HSP_SENT    the station's own: DMR's GPS Info LC (ETSI TS 102 361-2
 *                  7.2.16, in the voice superframes' embedded LC), D-STAR
 *                  D-PRS / GPS slow data (modes/dprs.c)
 *   2. HSP_CARD    the operator's own files on the card: STATIONS.CSV in
 *                  \SHACKBOX\CONFIG ("CALL,GRID" or "CALL,LAT,LON" lines),
 *                  then LOOKUP.CSV, the radio's cache of online answers
 *   3. HSP_ONLINE  an online lookup, just answered (hs_lookup.h), then cached
 *   4. HSP_PREFIX  the call's prefix's middle (prefix.h): approximate
 *
 * YSF's GPS (in the DN mode's data channel) and M17's GNSS META field are
 * not read: no published layout we could check (docs/HOTSPOT.md).
 * Fixtures use N0CALL / K1ABC and made-up places only. */
#ifndef HS_POS_H
#define HS_POS_H

#include <stdint.h>
#include "hs_core.h"
#include "sd_paths.h"
#include "world_st.h"

/* DMR's GPS Info LC (FLCO 8): 0 and the place, -1 another LC or no place */
#define HS_FLCO_GPS 8
int hs_pos_dmr_gps(const uint8_t lc[9], int32_t *lat_e6, int32_t *lon_e6);
/* the LC for a place (tests, and a radio that sends its own) */
void hs_pos_dmr_gps_make(uint8_t lc[9], int32_t lat_e6, int32_t lon_e6);

/* "51.5,-0.12" / "-33.86" to degrees x 1e6: 0, or -1 (not a number, off
 * the globe for @lon 0/1) */
int hs_pos_deg(const char *s, int n, int lon, int32_t *out);

/* STATIONS.CSV's text (NUL-ended): @call's line, "CALL,GRID" or
 * "CALL,LAT,LON" (any case; '#' starts a comment): 0 and the place, -1 */
int hs_pos_card_find(const char *text, const char *call, int32_t *lat_e6, int32_t *lon_e6);

/* ------------------------------------------------- LOOKUP.CSV, the cache
 * Online answers kept on the card so the map works with no network:
 * "CALL,LAT,LON,SERVICE,SAVED" lines, SAVED Unix seconds. At most
 * HSC_N calls; the oldest goes when full. A call is asked again only
 * once its answer is older than its service's refresh (hs_lookup.h). */
#define HSC_N     64
#define HSC_FILE  LOOKUP_FILE      /* fs/sd_paths.h */
#define HSC_TEXT  (HSC_N * 48 + 64)     /* the file's longest */

struct hs_cache_ent {
    char call[HS_CALL_LEN];
    int32_t lat_e6, lon_e6;
    uint32_t saved;                     /* Unix seconds */
    uint8_t svc;                        /* hs_lookup.h HSL_* */
};

struct hs_cache {
    struct hs_cache_ent e[HSC_N];
    int n;
    uint8_t dirty;                      /* changed since read or written */
};

void hs_cache_clear(struct hs_cache *c);
/* @call's entry, or 0 */
const struct hs_cache_ent *hs_cache_get(const struct hs_cache *c, const char *call);
/* @call's answer from @svc at @now: replaces its entry, else the oldest when full */
void hs_cache_put(struct hs_cache *c, const char *call, int32_t lat_e6, int32_t lon_e6, int svc, uint32_t now);
/* the file's text into @c (lines that do not parse skipped): the count */
int hs_cache_read(struct hs_cache *c, const char *text);
/* @c as the file's text: its length, or -1 if @size is too small */
int hs_cache_write(const struct hs_cache *c, char *out, int size);

/* ------------------------------------------------------ the map's feed
 * Each heard station with no place yet: from the card (@stations text,
 * may be 0; then @cache), else its prefix's middle. The ones still with
 * no place are left for an online lookup (hs_lookup.h). The count placed. */
int hs_pos_fill(struct hs_heard_list *l, const char *stations, const struct hs_cache *cache);

/* the heard stations with a place onto the CLOCK page's map (world_st.h:
 * WST_DV, approximate when by prefix, faded by their last word's age,
 * the note with each): the count put */
int hs_pos_to_map(const struct hs_heard_list *l, struct wst_list *m);

/* the text under a station's dot: "TG 91 NET", "ROOM ALL RF", "DMR NET" */
void hs_pos_note(const struct hs_heard *h, char *out, int size);

#endif
