/* The full-screen APRS map's arithmetic (aprs_scr.c): the view (its centre
 * is wherever a finger dragged it, not only our own place), which symbols
 * and labels fit without covering one another, what a finger touched, and
 * the station list's order. Pure integer maths, no RTOS or LVGL, so the
 * host test (tests/test_aprs_scr.c) runs all of it. The projection is the
 * street map reader's (include/shackbox_map.h), so a station lies on its
 * road: the test holds the two together. */
#ifndef APRS_SCR_H
#define APRS_SCR_H

#include <stdint.h>

/* ---------------------------------------------------------------- the view */

struct asv {
    int32_t lat, lon;                   /* the window's centre, degrees x 10^6 */
    uint32_t mpp;                       /* metres a pixel */
    int16_t w, h;
    uint32_t cos;                       /* of lat, x 32768 */
};

/* 0, or -1 (nothing changed): not a place, or a scale of 0 */
int asv_set(struct asv *v, int32_t lat, int32_t lon, uint32_t mpp, int w, int h);
/* a place's pixel, in the window or not: 0; -1 too far off to have one */
int asv_xy(const struct asv *v, int32_t lat, int32_t lon, int *x, int *y);
/* the place under a pixel */
void asv_at(const struct asv *v, int x, int y, int32_t *lat, int32_t *lon);
/* the picture dragged by @dx, @dy pixels */
void asv_drag(struct asv *v, int dx, int dy);
/* the longest 1-2-5 length that fits in @max pixels: metres, and its pixels */
uint32_t asv_bar(uint32_t mpp, int max, int *px);
/* from one place to another: metres, and @deg 0..359 true (0 at the same
 * place). As flat as the map up to 500 km, the great circle's length beyond */
uint32_t asv_path(int32_t lat1, int32_t lon1, int32_t lat2, int32_t lon2, int *deg);

/* --------------------------------------------- symbols, labels, no overlap */

#define ASV_SYM   16                    /* a symbol's square, pixels */
#define ASV_LAB_H 16                    /* a label's box */

struct asv_box { int16_t x, y, w, h; };

enum { ASV_HIDE, ASV_DOT, ASV_FULL };

struct asv_mark {
    int16_t x, y;                       /* the station's pixel (a town's: its label's middle) */
    int16_t lw;                         /* its label's width; 0 none */
    uint8_t town;                       /* a place name: a label only, on its pixel */
    uint8_t look;                       /* out: ASV_*: not in the window, a dot, its symbol */
    uint8_t label;                      /* out: 1 the label is drawn, at @lab */
    struct asv_box lab;
};

/* In the order given, the most important first: each gets its symbol
 * where no earlier one's is, else a dot (a town: nothing); then, in the
 * same order, a label beside, over or under it where nothing is yet.
 * Nothing goes on the @keep boxes (the keys, the scale). */
void asv_place(struct asv_mark *m, int n, int w, int h, const struct asv_box *keep, int n_keep);
/* the one touched at @x, @y: the nearest symbol or dot within a finger, or
 * the label under it; -1 none (never a town) */
int asv_hit(const struct asv_mark *m, int n, int x, int y);

/* ----------------------------------------------------------- the list's order */

enum { ASV_NEWEST, ASV_CALL, ASV_NEAREST, ASV_ORDERS };

struct asv_key { const char *call; int32_t dist_m; };   /* dist_m < 0: not known, last */

/* @n stations, newest first, into @out (their numbers) by @how; equal ones
 * keep the order they came in */
void asv_order(const struct asv_key *k, int n, int how, uint8_t *out);

/* ------------------------------------------------------------- the symbols */

enum asv_icon {
    ASI_DOT, ASI_CAR, ASI_TRUCK, ASI_BIKE, ASI_PERSON, ASI_BOAT, ASI_PLANE, ASI_BALLOON,
    ASI_HOUSE, ASI_TENT, ASI_PC, ASI_WX, ASI_TOWER, ASI_GATE, ASI_CROSS, ASI_N
};
/* an APRS symbol (its table, '/', '\\' or an overlay, and code) as one of ours */
enum asv_icon asv_icon(char table, char code);
/* what it is, for its colour */
enum { ASV_C_MOVES, ASV_C_FIXED, ASV_C_WX, ASV_C_NET, ASV_C_HELP, ASV_C_OTHER };
int asv_icon_class(enum asv_icon i);
/* its picture, ASV_SYM rows of ASV_SYM bytes, 0 or 255 (alpha) */
extern const uint8_t asv_icon_px[ASI_N][ASV_SYM * ASV_SYM];

#endif
