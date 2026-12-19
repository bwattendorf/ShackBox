/* The one web request the gateway list needs (wl_http.c; no network here,
 * for the host tests): Winlink's GatewayStatus call as Pat makes it
 * (docs/WINLINK_GATEWAYS.md in shackbox-modes), over HTTPS, and a reader
 * for the answer that hands the body on as it comes.
 *
 *   POST /gateway/status.json HTTP/1.0
 *   Host: api.winlink.org
 *   Content-Type: application/x-www-form-urlencoded
 *   key=<the operator's key>&Mode=AnyAll&HistoryHours=48&ServiceCodes=PUBLIC
 *
 * HTTP/1.0 and "Connection: close", so the answer ends when the server
 * closes; a chunked answer is read too. The request holds the key: the
 * caller clears it once sent, and nothing here logs it. */
#ifndef WL_HTTP_H
#define WL_HTTP_H

#include <stdint.h>

#define WL_API_HOST "api.winlink.org"
#define WL_API_PORT 443
#define WL_API_PATH "/gateway/status.json"
#define WL_HTTP_REQ_MAX 512

/* the request into @out (@cap): its length, or -1 (too small, a bad key) */
int wl_http_status_request(char *out, int cap, const char *key);

enum {
    WLH_HEAD,                           /* reading the status line and headers */
    WLH_BODY,
    WLH_DONE,                           /* a chunked body's end, or Content-Length reached */
    WLH_ERROR,
};

enum { WLH_E_NONE, WLH_E_STATUS, WLH_E_HEADER, WLH_E_ENCODING, WLH_E_CHUNK };

struct wl_http {
    int state, error;
    int status;                         /* the server's code: 200 */
    int chunked, gzip;
    int32_t length;                     /* Content-Length, -1 none */
    uint32_t body;                      /* body bytes handed on */
    uint32_t chunk_left;
    int chunk_state;
    int line_n;
    char line[160];                     /* a header line (longer: cut, still read) */
};

void wl_http_begin(struct wl_http *h);
/* @n bytes of the answer; the body's bytes go to @body(@ctx, ...) as they
 * come. The state (WLH_*) after them. */
int wl_http_feed(struct wl_http *h, const uint8_t *data, int n,
                 void (*body)(void *ctx, const uint8_t *d, int n), void *ctx);
/* the answer over (the server closed): 0 a whole 200 answer, else -1
 * (error, not 200, cut short against its length or its chunks) */
int wl_http_end(const struct wl_http *h);

#endif
