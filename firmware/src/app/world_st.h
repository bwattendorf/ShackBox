/* The stations the world map plots (world_st.c): the last WST_N calls
 * heard with a place, by call, from whichever source placed them (FT8,
 * FT4, WSPR, APRS, digital voice), with when they were last heard. Pure:
 * no RTOS, no LVGL; the GUI task owns the list (world_feed.c fills it).
 *
 * A call heard again moves to its new place and source, except that a
 * place from the call's prefix (approximate) never replaces a real one (a
 * locator, an APRS position) still on the map: then only its time moves
 * on. A new call when the list is full takes the place of the one heard
 * longest ago. Calls fade from WST_FADE_S and are gone at WST_AGE_S. */
#ifndef WORLD_ST_H
#define WORLD_ST_H

#include <stdint.h>

#define WST_N      100
#define WST_CALL   12                   /* 11 characters and the 0 */
#define WST_FADE_S (15 * 60)            /* full colour this long */
#define WST_AGE_S  (2 * 3600)           /* gone after this long */
#define WST_DIM    80                   /* the opacity just before it goes */
#define WST_NOTE   16                   /* a hotspot station: TG / room and RF or NET (hs_pos_note) */

enum { WST_FT8, WST_FT4, WST_WSPR, WST_APRS, WST_DV, WST_SRC_N };

struct wst {
    char call[WST_CALL];
    int32_t lat_e6, lon_e6;
    uint32_t heard_s;                   /* the clock of wst_put's @now_s */
    uint8_t src;                        /* WST_* */
    uint8_t approx;                     /* 1: placed by its prefix, not its own position */
    uint8_t dv_mode;                    /* WST_DV: call_rx.h's CALL_DSTAR ..; else 0 */
    char note[WST_NOTE];                /* "", or the hotspot's note: "TG 91 NET" */
};

struct wst_list {
    struct wst s[WST_N];
    int n;
    uint32_t seq;                       /* moves on with every change */
};

void wst_clear(struct wst_list *l);
/* @call heard at @now_s (seconds, any clock that only goes forward) at a
 * place: 0, or -1 for a call that is empty or too long, or a place off
 * the globe */
int wst_put(struct wst_list *l, const char *call, int32_t lat_e6, int32_t lon_e6, int src, int approx,
            int dv_mode, uint32_t now_s);
/* @call's note (cut to WST_NOTE - 1): 0, or -1 if @call is not in the list */
int wst_note(struct wst_list *l, const char *call, const char *note);
/* the calls past WST_AGE_S at @now_s taken off */
void wst_expire(struct wst_list *l, uint32_t now_s);
/* @s's opacity at @now_s: 255 to WST_FADE_S, then down to WST_DIM by
 * WST_AGE_S; 0 past it */
int wst_fade(const struct wst *s, uint32_t now_s);
/* the calls on the map at @now_s by source into @count[WST_SRC_N] */
void wst_counts(const struct wst_list *l, uint32_t now_s, int count[WST_SRC_N]);
/* the call @call (any case), or 0 */
const struct wst *wst_find(const struct wst_list *l, const char *call);

#endif
