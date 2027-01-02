/* The online update's Wi-Fi transport (upd_net.c): struct upd_io's
 * fetch_manifest, file_open, file_read and file_close (app/update.h) over
 * the Wi-Fi module's TLS connection (wifi/tcp_stream.h), from
 *
 *   https://shackbox.app/update/<channel>/MANIFEST.TXT
 *   https://shackbox.app/update/<channel>/<card path>   (IC-705/APP.BIN ...)
 *
 * <channel> is "release" or "beta", the running build's (update_keys.h), or
 * "test" while SET > Online Update's BETA BUILDS is ON. Every radio reads
 * its own channel's folder for the ordinary releases (all up to rc.3 are on
 * "beta"), so the beta builds have a folder no radio looks in unasked.
 *
 * TLS without the server checked, for now (TCP_STREAM_TLS_UNCHECKED, as
 * the WEATHER page, Bruce 2026-12-23; the root certificates on the module
 * are issue #108). For the update that is safe by design: nothing secret
 * is sent (a GET with the User-Agent "ShackBox", nothing personal), and
 * nothing fetched is trusted until app/update.c's planner has checked it:
 * the manifest's Ed25519 signature by a release key built into the
 * firmware, then each file's size and SHA-256 against that signed
 * manifest as the bytes arrive. A fake server or a changed byte stops the
 * update before anything installed is touched (docs/UPDATE_MANIFEST.md).
 *
 * HTTP/1.0 (no chunked answers), one connection a file, closed after it.
 * A redirect is followed only to the same host (an absolute
 * https://shackbox.app/... or a path), at most UPD_NET_REDIRECTS. The
 * manifest's answer at most its 8192 bytes; a file's answer at most the
 * size the manifest gives it (its Content-Length, when sent, must be that
 * size). Every wait has a time-out; the Wi-Fi lost while a file comes is
 * a failed read (the planner: "cut", every temporary file deleted; a
 * power cut is mended at the next start, upd_recover).
 *
 * A file is asked for packed first, its name and UPD_NET_PACKED (zlib's
 * format, tools/site_update.py puts it beside the file): about half the
 * bytes. It is unpacked as it comes (inflate.h); what comes out is what the
 * planner checks against the signed manifest, as ever. A server without it
 * (404), or no memory: the plain file, and the rest of the session's too.
 *
 * Blocking calls, for the update's own task (update.h: the task that owns
 * the card while it runs); @nap lets the Wi-Fi task, which alone talks to
 * the module, run in between. Nothing at interrupt time, nothing logged of
 * the bytes. Pure C on tcp_stream.h and https_get.h: host-tested with a
 * fake module (tests/test_upd_net.c, and through the planner in
 * tests/test_update.c). */
#ifndef UPD_NET_H
#define UPD_NET_H

#include <stdint.h>
#include "inflate.h"
#include "sd_paths.h"

#define UPD_NET_HOST      "shackbox.app"
#define UPD_NET_TEST 2                  /* the folder "test" */
#define UPD_NET_DIR       "/update/"    /* then the channel's folder */
#define UPD_NET_MANIFEST  SDP_UPD_IN_MF /* the server folder's manifest: the same name as a card release folder's */
#define UPD_NET_OPEN_MS   35000         /* the name, the connection and TLS, at most */
#define UPD_NET_QUIET_MS  20000         /* no byte that long: a time-out */
#define UPD_NET_REDIRECTS 3
#define UPD_NET_PACKED    ".DFZ"      /* after a file's name: packed */
#define UPD_NET_REOPEN_MS 3000          /* a refused open (the last link's rings not yet back, another page's link): tried again this long */
#define UPD_NET_TRIES     4             /* a file whose connection or answer fails or is cut: asked for again from
                                           the byte it got to, this many times in all */
#define UPD_NET_AGAIN_MS  2000          /* ... after this pause */
#define UPD_NET_CHECK_MS  60000         /* the manifest's tries: none is begun this long after the first */
#define UPD_NET_HEAD_MAX  1536          /* the answer's status line and headers */
#define UPD_NET_PATH_MAX  96

/* why the last call failed (upd_net_why) */
enum upd_net_err {
    UPN_OK,
    UPN_NO_WIFI,                        /* no network address: Wi-Fi off or not joined */
    UPN_BUSY,                           /* another page has the one connection (WEATHER ...) */
    UPN_NO_MEM,                         /* no heap for the connection's rings */
    UPN_NO_HOST,                        /* the name not found */
    UPN_REFUSED,                        /* the connection refused or failed */
    UPN_TLS,                            /* the module's TLS failed */
    UPN_TIMEOUT,
    UPN_LOST,                           /* the connection or Wi-Fi lost mid-way */
    UPN_HTTP,                           /* an answer other than 200 (upd_net.http) */
    UPN_REDIRECT,                       /* a redirect to another host, or too many */
    UPN_TOO_BIG,                        /* longer than the manifest (or 8192 bytes) allows */
    UPN_SIZE,                           /* Content-Length is not the manifest's size */
    UPN_SHORT,                          /* closed before all of it came */
    UPN_BAD_ANSWER,                     /* not an HTTP answer, headers too long, chunked */
    UPN_N
};

/* a packed file being read, on the heap while it is open */
struct upd_net_pack {
    struct inflate f;
    uint8_t in[512];                    /* its bytes as they came */
    int in_n, in_at;
};

struct upd_net {
    int channel;                        /* the folder: 0 release, 1 beta, UPD_NET_TEST */
    uint32_t utc;                       /* Unix seconds for the module's clock, 0 unknown */
    uint32_t (*now_ms)(void);           /* a millisecond clock */
    void (*nap)(void);                  /* a short wait: the Wi-Fi task runs */
    /* what happened */
    int err;                            /* enum upd_net_err of the last failure */
    int http;                           /* its HTTP status, if any */
    int code;                           /* the Wi-Fi module's own code for it, 0 none */
    uint32_t addr;                      /* ... the address it went to (the first number highest), 0 none */
    int unchecked;                      /* the last link's server not checked (#108) */
    uint32_t size;                      /* the open file's, 0 the manifest (asked for again from its start) */
    uint32_t from;                      /* the byte the answer starts at: not 0 after a cut */
    int tries;                          /* times this file was asked for */
    uint32_t got;                       /* bytes of the open file so far */
    uint32_t got_all;                   /* bytes of every file this session (progress) */
    /* packed files */
    int sized;                          /* size is what the answer must be; 0: at most that (the first of a packed file) */
    int packed_seen;                    /* the server gave one this session */
    int no_packed;                      /* the server has none: not asked for again */
    struct upd_net_pack *z;             /* the open one's, 0 a plain file (upd_net_close gives it back) */
    /* the open answer */
    int open;
    int32_t left;                       /* body bytes still to come; -1 to the close */
    char path[UPD_NET_PATH_MAX];
    uint8_t head[UPD_NET_HEAD_MAX];
    int head_n, carry_at;               /* the body's first bytes, after the headers */
};

/* @channel 0 release, 1 beta, UPD_NET_TEST the beta builds; @now_ms and @nap as above */
void upd_net_init(struct upd_net *n, int channel, uint32_t utc, uint32_t (*now_ms)(void), void (*nap)(void));

/* struct upd_io's, with @ctx a struct upd_net */
int upd_net_manifest(void *ctx, uint8_t *buf, uint32_t room, uint32_t *len);
int upd_net_open(void *ctx, uint32_t index, const char *card_path, uint32_t size);
int upd_net_read(void *ctx, uint8_t *buf, uint32_t room);
void upd_net_close(void *ctx);

/* the last failure in words ("Wi-Fi is not joined", "the server answered
 * 404" ...), English, for the log and the console */
const char *upd_net_why(const struct upd_net *n);

#endif
