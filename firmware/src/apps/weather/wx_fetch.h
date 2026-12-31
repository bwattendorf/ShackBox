/* The WEATHER page's fetch (wx_fetch.c): shackbox-modes' weather planner
 * (shackbox_weather.h) driven over the Wi-Fi module's TLS connection
 * (wifi/tcp_stream.h). The library builds each request, reads the answer
 * in pieces, follows redirects and paces the fetches; this file only moves
 * the bytes: the planner asked once a step while allowed (the page open,
 * Wi-Fi joined, the GPS's time known), TLS to the library's host on 443
 * (the module checks the server's certificate and name; until the root
 * certificates are on the module, issue #108, Bruce 2026-12-23: a link
 * it made with no root given is kept for the weather only, marked
 * `unchecked` and shown on the page; nothing secret goes over it), the
 * request written, the answer fed until the library has it all, the end
 * told to the library. One request at a time; nothing logged of the bytes.
 * The answer buffer (sbx_wx_fetch_buf_size, 16 kB) is taken from the heap
 * for one request and given back after it.
 *
 * The library's only sources are the NWS (api.weather.gov) and NOAA SWPC;
 * its request carries the User-Agent "ShackBox" and nothing personal; the
 * radio's position goes to the NWS in the URL (4 decimals), as the WEATHER
 * page shows. Receive and Wi-Fi only: nothing here can key the radio.
 *
 * Before 2026-12-23 the page only showed what it "would fetch" (nothing
 * fetched), noticed by Bruce on the radio. NOT YET TRIED ON A RADIO when
 * written: the module's TLS had never been used. */
#ifndef WX_FETCH_H
#define WX_FETCH_H

#include <stdint.h>

#define WX_FETCH_OPEN_MS  35000         /* the name, the connection and TLS, at most */
#define WX_FETCH_QUIET_MS 20000         /* no byte that long while open: a time-out */
#define WX_FETCH_PIECE    512
#define WX_FETCH_REDIRECTS 3
#define WX_FETCH_ASK_MS   1000         /* the planner asked at most this often (its own pacing decides) */
#define WX_FETCH_RETRY_MS     30000     /* after a failed request: the first wait before the next */
#define WX_FETCH_RETRY_MAX_MS 900000    /* doubled each failure up to this (15 min) */
#define WX_FETCH_SAVE_MS      60000     /* WEATHER.BIN written at most this often */
#define WX_FETCH_REOPEN_MS    3000      /* a refused open while the last link is let go: tried again this long */

enum wx_fetch_step { WXF_IDLE, WXF_START, WXF_OPENING, WXF_SEND, WXF_RECV };

struct wx_fetch {
    int st;                             /* enum wx_fetch_step */
    int res;                            /* SBX_WX_RES_* being fetched; 0 none */
    int redirects;
    char host[40];
    /* The request bytes. Big enough for the Open-Meteo forecast request
     * (the world source outside the US: a ~480-byte path plus the fixed
     * headers); the NWS and SWPC requests are far shorter. */
    uint8_t req[640];
    int req_n, sent;
    uint32_t got;                       /* answer bytes from this connection (for the log) */
    uint32_t reopen_ms;                 /* ms: the first refused open of this try */
    int reopening;                      /* reopen_ms set */
    uint8_t *ans;                       /* the answer buffer while a request runs; 0 none */
    uint32_t ans_len;
    uint32_t t0;                        /* ms: the opening or the last byte */
    uint32_t utc;                       /* Unix seconds of this step */
    uint32_t asked_ms;                  /* ms: the planner last asked; asked 0: never */
    int asked;
    uint32_t wait_ms;                   /* after failures: the wait before the next request; 0 none */
    uint32_t ended_ms;                  /* ms: the last request ended */
    uint32_t now_ms;                    /* ms of this step */
    uint8_t piece[WX_FETCH_PIECE];
    int last_res, last_done, last_net;  /* the last finished: its result, SBX_WX_DONE_*, tcp_stream state */
    int unchecked;                      /* the last link's server NOT checked (no root certificate yet) */
    uint32_t fetched;                   /* answers the library took (SBX_WX_DONE_OK) */
    int unsaved;                        /* an answer taken since the cache was last saved */
    int saved_any;
    uint32_t saved_ms;                  /* ms: the cache last saved */
};

void wx_fetch_init(struct wx_fetch *f);
/* One step, from the page's update (any rate). @w the library's work,
 * @utc Unix seconds (0 unknown), @ms the task's ms, @may: the planner may
 * start a fetch (page open, Wi-Fi joined, time known). A fetch running
 * goes on to its end either way. Returns 1 when a request finished (the
 * page redraws), else 0. */
int wx_fetch_step(struct wx_fetch *f, void *w, uint32_t utc, uint32_t ms, int may);
/* the page closing: the connection closed, the buffer back; the library
 * told the request ended (before its work is given back) */
void wx_fetch_stop(struct wx_fetch *f, void *w);
/* 1 while a request runs */
int wx_fetch_busy(const struct wx_fetch *f);
/* 1 when the library's cache record should go to the card now
 * (\SHACKBOX\CONFIG\WEATHER.BIN, #103 2026-12-23): an answer was taken
 * since the last save, and the last save is WX_FETCH_SAVE_MS old (or
 * none). Never after failures alone. */
int wx_fetch_save_due(const struct wx_fetch *f, uint32_t ms);
/* the record was handed to the card at @ms */
void wx_fetch_saved(struct wx_fetch *f, uint32_t ms);

/* RADAR's picture (wx_radar_ui.c): one GET over the same kind of link as
 * the forecast's. app/net_get.h, which takes a checked link only, was
 * refused by the radio's Wi-Fi module (2026-12-30, -468: the server's root
 * is not in the module's own list), so this link too may be `unchecked`,
 * and the page says so: nothing secret goes over it, and what comes is only
 * a picture. The ends are net_get.h's NG_*. HTTP/1.1; an answer in chunks,
 * or a redirect, is refused. */
struct wx_get {
    int r, at;                          /* NG_*; wx_fetch.c's step */
    int open, unchecked;
    const char *host;
    uint8_t *buf;                       /* the caller's: the request, then the answer */
    int cap, n, sent, body, len;
    uint32_t utc, t0, quiet;
};
#define WX_GET_ALL_MS 60000             /* the whole of it, at most */
/* @path from @host, into @buf (@cap bytes, lent until the end): NG_BUSY, or NG_BAD_ASK */
int wx_get_start(struct wx_get *g, const char *host, const char *path, uint8_t *buf, int cap, uint32_t utc, uint32_t ms);
int wx_get_step(struct wx_get *g, uint32_t ms);
const uint8_t *wx_get_body(const struct wx_get *g, uint32_t *len);     /* NG_OK's; else 0 */
void wx_get_stop(struct wx_get *g);     /* the link let go, if it is ours */

#endif
