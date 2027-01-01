/* One outgoing TCP exchange at a time (tcp_client.c), for MENU > TOOLS >
 * HOME (app/home.c) and DMM (app/dmm.c): connect, send a request, read
 * the start of the answer, close. Plain TCP: no TLS.
 *
 * The asking tasks take turns: a job started gets a ticket, and only its
 * ticket reads its result or cancels it. No other job starts while one
 * is under way, nor while a finished one's result waits for its asker
 * (TCP_CLIENT_KEEP_MS at most; a cancelled one's not at all), so an
 * asker that polls finds its own result, never another's. A refused
 * start (0) is tried again later.
 *
 * The asking task (tcp_client_start, tcp_client_result, tcp_client_cancel);
 * the Wi-Fi task, which alone calls SimpleLink, does it in
 * tcp_client_poll(): the peer's address (the NWP's DNS client unless an
 * address was given; that call waits for the NWP), a non-blocking TCP
 * socket, sl_Connect until it is through, the request, then sl_Recv until
 * enough came (@stop_n bytes, or a line's end if @stop_lf), the peer
 * closed, or the time ran out; then the socket closed. The request and the
 * answer are copied into buffers of its own (from the heap at the first
 * job), so the asking task's are free at once. */
#ifndef TCP_CLIENT_H
#define TCP_CLIENT_H

#include <stdint.h>

#define TCP_CLIENT_OUT_MAX 640          /* bytes: the longest request */
#define TCP_CLIENT_IN_MAX  128          /* bytes of the answer kept */
#define TCP_CLIENT_HOST_MAX 63
#define TCP_CLIENT_KEEP_MS 2000         /* a result kept that long for its asker */

enum tcp_client_state {
    TCPC_IDLE,          /* nothing asked yet */
    TCPC_RUNNING,
    TCPC_DONE,          /* sent; the answer (what came of it) kept */
    TCPC_NO_NET,        /* no network address */
    TCPC_NO_HOST,       /* the name not found */
    TCPC_NO_SOCKET,     /* the NWP had none to give */
    TCPC_REFUSED,       /* the connection refused or failed */
    TCPC_TIMEOUT,
    TCPC_BROKEN,        /* the connection broke, nothing answered */
    TCPC_CANCELLED,
};

struct tcp_client_job {
    const char *host;                   /* a name, or "" with @ip */
    uint32_t ip;                        /* host order; 0: look @host up */
    uint16_t port;
    const void *out;                    /* the request */
    int out_n;
    int stop_n;                         /* stop reading at this many bytes (1..TCP_CLIENT_IN_MAX) */
    int stop_lf;                        /* ... or at the first '\n' */
    uint32_t timeout_ms;                /* the whole exchange */
};

/* the asking task: the job's ticket (not 0); 0 if not started: another
 * job under way or its result not yet read, too big, or no memory */
uint32_t tcp_client_start(const struct tcp_client_job *j);
/* job @ticket's state; once over, the answer's first bytes into @in
 * (@cap), their count in *@in_n, and *@err the SimpleLink code of a
 * failure (0 none). TCPC_CANCELLED for a ticket no longer current. */
enum tcp_client_state tcp_client_result(uint32_t ticket, uint8_t *in, int cap, int *in_n, int *err);
void tcp_client_cancel(uint32_t ticket);        /* the asking task: its job given up */
const char *tcp_client_name(enum tcp_client_state s);

/* the Wi-Fi task */
int tcp_client_poll(int have_ip);       /* 1 if something moved: again soon */
void tcp_client_lost(void);             /* the module stopped: its sockets gone */

#endif
