/* The mode popup and the filter popup (mode_popup.c), apart, as stock has
 * them:
 *
 *   MODE [1][2]                            20M  14.100.000
 *   [ LSB ][ USB ][ CW  ][ CW-R ]
 *   [ RTTY][ AM  ][ FM  ][ WFM  ]
 *
 *   MODE [1][2]                             2M  145.500.000
 *   [  DV  ][ DMR  ][ YSF  ][ P25  ]
 *   [D-STAR][      ][ C4FM ][      ]
 *   [ M17  ][NXDN-N][ NXDN ][      ]
 *   [      ][ 4800 ][ 9600 ][      ]
 *
 *   FILTER (USB)                           20M  14.100.000
 *   [  3.0k  ][  2.4k  ][  1.8k  ][ SHAPE ]       each with its passband
 *   [1.8k][2.1k][2.4k][2.7k][3.0k][3.6k][4.5k]   [ <-  ]
 *
 *   FILTER (USB)                           20M  14.100.000
 *   [5.0k][4.0k][3.0k][2.4k][1.8k][ SHAPE ]       SSB: two wider, narrow tiles
 *   [1.8k][2.1k][2.4k][2.7k][3.0k][3.6k][4.5k]   [ <-  ]
 *
 * The second row (when the caller gives presets) is the widths the
 * filter touched last (the current one) may be set to: the current
 * filter's own width marked; a touch gives the filter that width (its
 * tile follows) and tells the caller. The filters before preset_from
 * (SSB's two wide ones) have none: the row is dim while one of them is
 * current. SHAPE (when given) shows SHARP or SOFT; a touch asks the
 * caller to change it, dim where the mode has none.
 *
 * Eight modes a page; with more, the tabs [1][2] beside the title turn the
 * page (the current one cyan), as stock's MODE screen does, and the popup
 * opens on the page of the current mode. A touch on a tile chooses it and
 * marks it; the popup stays open to try another, until the return key, a
 * touch outside or EXIT. Tiles the radio cannot do yet are shown dim and
 * do nothing. */
#ifndef UI_MODE_POPUP_H
#define UI_MODE_POPUP_H

#include <stdbool.h>
#include "lvgl.h"

#define UI_MODE_PAGE  8                 /* modes a page */
#define UI_MODE_MAX   24                /* up to three pages (17 with RTTY-R + FreeDV) */
#define UI_FILTER_MAX 5

struct ui_mode_item {
    const char *name;                   /* "USB" */
    const char *sub;                    /* small text under it, or 0 */
    bool enabled;
};

struct ui_filter_item {
    int bw_hz;                          /* drawn and shown as "2.4k"; 0 = none */
    bool enabled;
};

/* @n modes (kept by the caller while the popup is open), @current marked
 * (-1 none); @where (may be 0) top right; @chosen gets the mode touched */
void ui_mode_popup_open(const struct ui_mode_item *modes, int n, int current,
                        const char *where, void (*chosen)(int mode));

/* the FILTER popup's presets row and SHAPE tile */
#define UI_FILTER_PRESETS 7
struct ui_filter_more {
    int npreset;                        /* 0: no presets row */
    int preset_hz[UI_FILTER_PRESETS];   /* drawn as "2.4k" */
    int preset_from;                    /* the first filter that takes presets */
    /* the current filter given preset @preset (the popup has redrawn it) */
    void (*preset_chosen)(int filter, int preset);
    int shape;                          /* -1: no SHAPE tile; 0 SHARP, 1 SOFT */
    bool shape_enabled;                 /* else dim */
    int (*shape_touched)(void);         /* SHAPE touched: the shape now */
};

/* @title ("FILTER (USB)"); @n filters, @current marked (-1 none); @where
 * (may be 0) top right; @chosen gets the filter touched; @more (may be 0:
 * one row, as before) the presets and the SHAPE tile, kept by the caller
 * while the popup is open */
void ui_filter_popup_open(const char *title, const struct ui_filter_item *filters, int n,
                          int current, const char *where, void (*chosen)(int filter),
                          const struct ui_filter_more *more);

#endif
