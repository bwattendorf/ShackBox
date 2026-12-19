/* A forgiving reader for Winlink's catalog replies (wl_cat.c): the
 * gateway list that comes back as mail after a catalog request (To
 * INQUIRY, Subject REQUEST, body PUB_PACTOR; shackbox_wlgw.h).
 *
 * UNTESTED AGAINST A REAL REPLY: Winlink does not publish the reply's
 * format (docs/WINLINK.md). This reads any text a line at a time and
 * keeps a line only when it finds in it:
 *   - a call sign (K1ABC, K1ABC-10; the first word shaped like one),
 *   - one or more frequencies inside the amateur bands the IC-705 covers
 *     (1.8 MHz to 450 MHz), written in MHz ("14.105"), kHz ("14105.0")
 *     or Hz ("14105000"),
 * and, when there, a location (a Maidenhead grid "FN42" or "FN42aa", or
 * latitude and longitude in degrees, "42.36 -71.06" or "42.36N 71.06W")
 * and modes in square brackets ("[ARDOP 2000]", "[Pactor 3]"): one
 * bracket for every frequency, or one a frequency in order. Every other
 * line, and every word it does not understand, is skipped.
 *
 * What it keeps goes out as the JSON of Winlink's GatewayStatus answer
 * (one gateway a line, one channel a frequency), so that shackbox-modes'
 * own reader (sbx_wlgw_import_*) makes the card file from it, the same
 * way as from the web API. A line with no mode gets @default_mode
 * ("Pactor" for a PUB_PACTOR reply). The frequencies are taken as the
 * list gives them (the same as the web API's: the signal's centre for HF
 * sound-card modes and Pactor). */
#ifndef WL_CAT_H
#define WL_CAT_H

#include <stdint.h>

#define WL_CAT_FREQS 8                  /* frequencies kept from one line */
#define WL_CAT_LINE  200                /* characters of a line looked at */

struct wl_cat_line {
    char call[13];
    char grid[7];                       /* "" none */
    int have_pos;
    int32_t lat_e6, lon_e6;
    int n;                              /* frequencies */
    uint32_t hz[WL_CAT_FREQS];
    char mode[WL_CAT_FREQS][24];        /* "" none */
};

/* one line (@n bytes, no line end): 1 a gateway into *@out, 0 skipped */
int wl_cat_line(const char *s, int n, struct wl_cat_line *out);

/* the reader over a whole body, pieces of JSON to @emit as it goes */
struct wl_cat {
    void (*emit)(void *ctx, const char *json, int n);
    void *ctx;
    const char *default_mode;
    int line_n;
    char line[WL_CAT_LINE + 1];
    int gateways, channels, skipped;    /* lines kept, frequencies, lines skipped */
    int started;
};

void wl_cat_begin(struct wl_cat *c, const char *default_mode,
                  void (*emit)(void *ctx, const char *json, int n), void *ctx);
void wl_cat_feed(struct wl_cat *c, const char *text, int n);
/* the JSON closed; the gateways kept */
int wl_cat_end(struct wl_cat *c);

#endif
