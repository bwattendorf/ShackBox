/* LOG SEND's one way out: a file posted to LoTW, or a contact to one of the
 * other log services, over the Wi-Fi module's TLS (wifi/tcp_stream.h), a
 * request and its answer, then closed. The worker's: it waits. Nothing else in
 * the app opens a connection.
 *
 * The server is checked by the module (TCP_STREAM_TLS); a link whose server
 * was not is closed before a byte, and nobody can allow it. To LoTW goes the
 * signed file: no password, key or passphrase. To the others the owner's own
 * login goes with the contact: it is in ls_post's @body and @head, the
 * caller's to wipe, and is copied into nothing here. */
#ifndef LOGSEND_NET_H
#define LOGSEND_NET_H

#include <stdint.h>

#define LS_HOST "lotw.arrl.org"
#define LS_PATH "/lotw/upload"
/* to the others: QRZ asks for a name and a version (in pieces: no path on the card) */
#define LS_AGENT "ShackBox" "/" "1.0.0"
#define LS_NET_QUIET_MS 60000           /* no byte either way for that long: given up */
#define LS_NET_ALL_MS  180000           /* the whole of it, at most */

enum {
    LSN_ANSWER,                         /* an answer came: @reply */
    /* nothing was sent: */
    LSN_NO_NET,                         /* no network, no such name, refused, too late */
    LSN_NOT_CHECKED,                    /* the server could not be checked */
    LSN_STOPPED,                        /* the operator, before a byte went */
    LSN_NOT_BEGUN,                      /* @begin said no */
    /* sent, or a part of it, and no answer: nobody knows */
    LSN_LOST
};

/* how the last link came about, or did not: for the page and the log */
enum {
    LSL_OK,                             /* it did, or none was tried */
    LSL_NET, LSL_HOST, LSL_REFUSED, LSL_LATE, LSL_MEM,  /* no connection */
    LSL_ROOT, LSL_FILE, LSL_LIST, LSL_SIGNER, LSL_DATE, LSL_NAME, LSL_REVOKED, LSL_TLS  /* tcp_stream.h TCPS_CERT_* */
};
enum { LSR_OFF, LSR_THERE, LSR_NOT };   /* SET > WLAN Set > Root certificates: OFF; ON; ON and not on the module */
struct ls_link {
    uint8_t why;                        /* LSL_* */
    uint8_t ours;                       /* a root certificate of ShackBox's was named to the module */
    uint8_t roots;                      /* LSR_* */
    int err;                            /* the module's code, 0 none */
    int roots_err;                      /* LSR_NOT: its code for that */
};
const struct ls_link *ls_net_link(void);
/* CHECK LINK: connected to LoTW with the server checked, and closed. Not one
 * byte is given to the link: LSN_ANSWER, or as ls_net_post's first four */
int ls_net_check(uint32_t utc, const volatile int *stop);

struct ls_post {
    const char *host;                   /* 0: LoTW's, with its port and path */
    uint16_t port;
    const char *path;
    const char *head;                   /* 0, or more lines of the head, each with its end (SECRET) */
    const char *type;                   /* the Content-Type's value */
    const uint8_t *body;
    uint32_t len;
    uint32_t utc;                       /* Unix seconds, for the module's clock */
    /* the link is there, the server checked, and nothing sent yet: 0 go
     * on; else it is closed and LSN_NOT_BEGUN */
    int (*begin)(void *ctx);
    void *ctx;
    const volatile int *stop;           /* not 0: the operator wants no more */
    volatile uint32_t *sent;            /* bytes of @body gone, for the screen */
};
/* 10 ms of nothing: between two requests */
void ls_net_rest(void);
/* the answer, headers and all, into @reply (@cap bytes, *@n of them) */
int ls_net_post(const struct ls_post *p, uint8_t *reply, uint32_t cap, uint32_t *n);

#endif
