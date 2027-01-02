/* The Winlink gateway list on the radio (wlgw_run.c, docs/WINLINK.md):
 * shackbox-modes' reader (shackbox_wlgw.h) and WLGW.BIN, the list on the
 * card (\SHACKBOX\CONFIG, sd_paths.h SDF_WLGW, the library's SBXWLGW1).
 *
 * As wl_run.h: the GUI task (wlgw_ui.c) asks, the remote task does it at
 * its turns (wlgw_poll), the library's only caller; the memory (about
 * 14 KB, and a cluster's buffer while a list is written) from the heap
 * while MENU > PACKET > WL GW is open.
 *
 * Where a list comes from:
 *   REFRESH   Winlink's web API (wl_http.h) over Wi-Fi, HTTPS, with the
 *             operator's OWN key (WINLINK.TXT, wl_cfg.h): the Wi-Fi module
 *             checks the server's certificate; an unchecked one is refused
 *             before the key is sent (tcp_stream.h). NOT TRIED ON A RADIO.
 *   IMPORT    WLGW.JSN, the same answer saved on a PC and copied into
 *             \SHACKBOX\CONFIG (docs/WINLINK.md says how)
 *   CATALOG   the reply to the catalog request (wl_run.h), an inbox
 *             message, read by wl_cat.h (UNTESTED against a real reply)
 * A new list replaces WLGW.BIN only when it was read whole: written as
 * WLGW.TMP (its records), then WLGW.BIN made from it (the header first),
 * the old one replaced in one step (fat_stream_end).
 *
 * Nothing here tunes or transmits: the page's TUNE sets the receiver's
 * dial (radio_request), as the repeater directory's does. */
#ifndef WLGW_RUN_H
#define WLGW_RUN_H

#include <stdint.h>
#include "shackbox_wlgw.h"
#include "wl_cfg.h"

#define WLGW_N          16              /* the nearest kept (the library's) */
#define WLGW_OTHERS     8               /* names of other modems in the list (the library's) */
#define WLGW_PIECE      (8u * 1024u)    /* read a turn */
#define WLGW_NET_MS     180000          /* a REFRESH, at most */
#define WLGW_FILE_MAX   (8u * 1024u * 1024u)    /* WLGW.JSN read at most */

enum { WG_NONE, WG_LOAD, WG_QUERY, WG_REFRESH, WG_IMPORT, WG_CATALOG, WG_SAVE };

enum {
    WGR_OK,
    WGR_NOCARD,
    WGR_CARD,
    WGR_NOMEM,
    WGR_NOFILE,                         /* no list (WLGW.BIN), or no WLGW.JSN */
    WGR_BAD_FILE,                       /* a list the library refused (damaged, cut short) */
    WGR_NO_KEY,
    WGR_NO_CLOCK,
    WGR_NO_POS,
    WGR_NET,                            /* the connection (line says what) */
    WGR_HTTP,                           /* the server's answer was not a whole 200 */
    WGR_API,                            /* the API said no (line says what) */
    WGR_EMPTY,                          /* no gateway in it */
    WGR_BIG,
    WGR_STOPPED,
};

struct wlgw_status {
    int open;
    int job, last_job, result;
    int key_set, auto_refresh, hours;   /* WINLINK.TXT (the key itself never leaves here) */
    int queried;                        /* a QUERY has finished since the page opened */
    int have_list;                      /* the last QUERY read a list */
    uint32_t fetched;                   /* its time (Unix s UTC; 0 unknown) */
    int source;                         /* its header's: 1 web API, 2 catalog */
    int total;                          /* channels in it */
    int n;                              /* kept by the last QUERY */
    int others;                         /* modems in the list that are SBX_WLGW_OTHER (wlgw_other) */
    uint32_t bytes;                     /* read so far by the job under way */
    int gateways, dropped;              /* the last list written */
    uint32_t last_try;                  /* the last REFRESH tried (Unix s; RAM only) */
    char line[80];
};

struct wlgw_query {
    int32_t lat_e7, lon_e7;
    uint32_t max_km, band_mask, family_mask, now_unix, max_age_s;
    int public_only;
    char modem[SBX_WLGW_MODEM];         /* only the modem of this name ("": any) */
};

/* ---- the GUI task */
int wlgw_open(void);                    /* 0, or -1 (no room, still closing) */
void wlgw_close(void);
void wlgw_status(struct wlgw_status *s);
int wlgw_get(int i, struct sbx_wlgw *out);  /* the last QUERY's i'th: 0, or -1 */
/* the list's i'th other modem, by the name the list gives it (any QUERY
 * finds them all, whatever its filters): 0, or -1 */
int wlgw_other(int i, char name[SBX_WLGW_MODEM]);
/* jobs: 0 asked, -1 busy or not open */
int wlgw_ask_query(const struct wlgw_query *q);
int wlgw_ask_refresh(uint32_t utc);
int wlgw_ask_import(uint32_t utc);
int wlgw_ask_catalog(uint32_t inbox_num, uint32_t msg_date);
/* WINLINK.TXT's settings: @key 0 keeps the one there is, "" forgets it */
int wlgw_ask_save(const char *key, int auto_refresh, int hours);
void wlgw_ask_stop(void);

/* an automatic refresh due now? (AUTO_REFRESH on, a key, Wi-Fi up, the
 * clock known, the list older than REFRESH_HOURS or none, and no try in
 * the last REFRESH_HOURS either, so at most one try in that time): 1 or 0 */
int wlgw_due(const struct wlgw_status *s, uint32_t now, int wifi_up);

/* ---- the remote task */
void wlgw_poll(void);

#endif
