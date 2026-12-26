/* LOG SEND's one way out: a file posted to LoTW over the Wi-Fi module's TLS
 * (wifi/tcp_stream.h), a request and its answer, then closed. The worker's:
 * it waits. Nothing else in the app opens a connection.
 *
 * The server is checked by the module (TCP_STREAM_TLS); only when the owner
 * allowed it (@unchecked) is a link kept whose server was not. Then nothing
 * secret goes over it: the request is the signed file, which LoTW shows the
 * public's half of anyway, and no password, key or passphrase is ever here. */
#ifndef LOGSEND_NET_H
#define LOGSEND_NET_H

#include <stdint.h>

#define LS_HOST "lotw.arrl.org"
#define LS_PATH "/lotw/upload"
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

struct ls_post {
    const char *type;                   /* the Content-Type's value */
    const uint8_t *body;
    uint32_t len;
    int unchecked;                      /* the owner lets it go to a server not checked */
    uint32_t utc;                       /* Unix seconds, for the module's clock */
    /* the link is there and nothing sent yet: @checked says which kind it
     * is. 0 go on; else it is closed and LSN_NOT_BEGUN */
    int (*begin)(void *ctx, int checked);
    void *ctx;
    const volatile int *stop;           /* not 0: the operator wants no more */
    volatile uint32_t *sent;            /* bytes of @body gone, for the screen */
};
/* the answer, headers and all, into @reply (@cap bytes, *@n of them) */
int ls_net_post(const struct ls_post *p, uint8_t *reply, uint32_t cap, uint32_t *n);

#endif
