/* One UDP socket to one peer: see udp_peer.h */
#define LOG_TAG "udp"
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "log.h"
#include "nwp.h"
#include "udp_peer.h"
#include <ti/drivers/net/wifi/simplelink.h>

#define OUT_N        8                  /* datagrams queued to send: the relay sends voice */
#define RETRY_MS     5000               /* the first wait after a failure; doubles */
#define RETRY_MAX_MS 60000
#define HOST_MAX     40

/* what was asked (any task), under the critical section */
static struct {
    int want;
    char host[HOST_MAX];
    uint32_t ip;
    uint16_t port, local_port;
    udp_peer_rx_fn rx;
    uint32_t gen;                       /* counts the requests */
} req;

static struct {
    uint16_t n;
    uint8_t b[UDP_PEER_MAX_OUT];
} out[OUT_N];
static volatile uint32_t out_wr, out_rd;

static struct udp_peer_info info;       /* shown; under the critical section */

/* the Wi-Fi task's own */
static int sd = -1;
static uint32_t applied = 0xFFFFFFFFu;  /* the request done */
static uint32_t dest_ip, next_try, backoff = RETRY_MS;
static uint8_t in_buf[UDP_PEER_MAX_IN];

static uint32_t now_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}

static void set_state(enum udp_peer_state s, uint32_t ip)
{
    taskENTER_CRITICAL();
    info.state = s;
    info.ip = ip;
    info.retry_ms = s == UDPP_NO_ADDRESS && (int32_t)(next_try - now_ms()) > 0 ? next_try - now_ms() : 0;
    taskEXIT_CRITICAL();
}

void udp_peer_open(const char *host, uint32_t ip, uint16_t port, uint16_t local_port, udp_peer_rx_fn rx)
{
    int changed = 0;

    taskENTER_CRITICAL();
    if (!req.want || ip != req.ip || port != req.port || local_port != req.local_port || rx != req.rx ||
        strncmp(host ? host : "", req.host, HOST_MAX)) {
        req.want = 1;
        format(req.host, sizeof req.host, "%s", host ? host : "");
        req.ip = ip;
        req.port = port;
        req.local_port = local_port;
        req.rx = rx;
        req.gen++;
        changed = 1;
    }
    taskEXIT_CRITICAL();
    if (changed)
        nwp_wake();
}

void udp_peer_close(void)
{
    taskENTER_CRITICAL();
    if (req.want) {
        req.want = 0;
        req.gen++;
    }
    taskEXIT_CRITICAL();
    nwp_wake();
}

int udp_peer_send(const void *p, int n)
{
    int ok = 0;

    taskENTER_CRITICAL();
    if (req.want && n > 0 && n <= UDP_PEER_MAX_OUT && out_wr - out_rd < OUT_N) {
        out[out_wr % OUT_N].n = (uint16_t)n;
        memcpy(out[out_wr % OUT_N].b, p, (unsigned)n);
        out_wr++;
        ok = 1;
    }
    taskEXIT_CRITICAL();
    if (ok)
        nwp_wake();
    return ok;
}

int udp_peer_idle(void)
{
    return out_wr == out_rd;
}

void udp_peer_info(struct udp_peer_info *i)
{
    taskENTER_CRITICAL();
    *i = info;
    taskEXIT_CRITICAL();
}

/* ------------------------------------------------------------ the Wi-Fi task */

static void close_socket(void)
{
    if (sd >= 0) {
        sl_Close(sd);
        sd = -1;
        LOGI("socket closed");
    }
}

static void failed(const char *what, int r)
{
    LOGW("%s: %d; again in %lu s", what, r, (unsigned long)(backoff / 1000));
    next_try = now_ms() + backoff;
    backoff = backoff * 2 > RETRY_MAX_MS ? RETRY_MAX_MS : backoff * 2;
    set_state(UDPP_NO_ADDRESS, 0);
}

/* the socket, bound to @port (any if it is taken): 0 or < 0 */
static int open_socket(uint16_t port)
{
    SlSockAddrIn_t a;
    SlSockNonblocking_t nb = { .NonBlockingEnabled = 1 };
    int s = sl_Socket(SL_AF_INET, SL_SOCK_DGRAM, SL_IPPROTO_UDP), r;

    if (s < 0)
        return s;
    memset(&a, 0, sizeof a);
    a.sin_family = SL_AF_INET;
    a.sin_port = sl_Htons(port);
    a.sin_addr.s_addr = SL_INADDR_ANY;
    r = sl_Bind(s, (SlSockAddr_t *)&a, sizeof a);
    if (r < 0 && port) {
        LOGW("port %u not free (%d): any port", port, r);
        a.sin_port = 0;
        r = sl_Bind(s, (SlSockAddr_t *)&a, sizeof a);
    }
    if (r < 0) {
        sl_Close(s);
        return r;
    }
    sl_SetSockOpt(s, SL_SOL_SOCKET, SL_SO_NONBLOCKING, &nb, sizeof nb);
    sd = s;
    return 0;
}

int udp_peer_poll(int have_ip)
{
    char host[HOST_MAX];
    uint32_t gen, ip;
    uint16_t port, local_port;
    udp_peer_rx_fn rx;
    int want, moved = 0, r;

    taskENTER_CRITICAL();
    want = req.want;
    gen = req.gen;
    memcpy(host, req.host, sizeof host);
    ip = req.ip;
    port = req.port;
    local_port = req.local_port;
    rx = req.rx;
    taskEXIT_CRITICAL();
    if (gen != applied) {               /* a new request: from the start */
        close_socket();
        applied = gen;
        dest_ip = 0;
        next_try = now_ms();
        backoff = RETRY_MS;
    }
    if (!want || !have_ip) {
        close_socket();
        if (!want)
            out_rd = out_wr;            /* nothing left for a peer no longer asked for */
        set_state(want ? UDPP_NO_NET : UDPP_CLOSED, dest_ip);
        return 0;
    }
    if (!dest_ip || sd < 0) {
        if ((int32_t)(now_ms() - next_try) < 0) {
            set_state(UDPP_NO_ADDRESS, 0);
            return 0;
        }
        if (!dest_ip && ip) {
            dest_ip = ip;
        } else if (!dest_ip) {
            _u32 found = 0;

            set_state(UDPP_RESOLVING, 0);
            /* blocks this task until the NWP answers (its DNS client's
             * timeout); asked again only after a backoff */
            r = sl_NetAppDnsGetHostByName((_i8 *)host, (_u16)strlen(host), &found, SL_AF_INET);
            if (r < 0 || !found) {
                failed(host, r);
                return 0;
            }
            dest_ip = found;
            LOGI("%s is %lu.%lu.%lu.%lu", host, (unsigned long)(dest_ip >> 24), (unsigned long)(dest_ip >> 16 & 255),
                 (unsigned long)(dest_ip >> 8 & 255), (unsigned long)(dest_ip & 255));
        }
        if (sd < 0 && (r = open_socket(local_port)) < 0) {
            failed("no socket", r);
            return 0;
        }
        backoff = RETRY_MS;
        set_state(UDPP_OPEN, dest_ip);
    }
    /* out */
    while (out_rd != out_wr) {
        SlSockAddrIn_t to;

        memset(&to, 0, sizeof to);
        to.sin_family = SL_AF_INET;
        to.sin_port = sl_Htons(port);
        to.sin_addr.s_addr = sl_Htonl(dest_ip);
        r = sl_SendTo(sd, out[out_rd % OUT_N].b, out[out_rd % OUT_N].n, 0, (SlSockAddr_t *)&to, sizeof to);
        if (r == SL_ERROR_BSD_EAGAIN || r == SL_ERROR_BSD_ENOBUFS)
            break;                      /* the NWP is busy: next time */
        if (r < 0)
            LOGW("send: %d", r);
        else
            info.sent++;
        out_rd++;
        moved = 1;
    }
    /* in: what came, from the peer only */
    for (int i = 0; i < 32 && sd >= 0; i++) {
        SlSockAddrIn_t from;
        SlSocklen_t len = sizeof from;

        r = sl_RecvFrom(sd, in_buf, sizeof in_buf, 0, (SlSockAddr_t *)&from, &len);
        if (r == SL_ERROR_BSD_EAGAIN)
            break;
        if (r < 0) {
            LOGW("receive: %d: the socket again", r);
            close_socket();
            break;
        }
        moved = 1;
        if (len < (SlSocklen_t)sizeof from || from.sin_addr.s_addr != sl_Htonl(dest_ip) ||
            from.sin_port != sl_Htons(port) || r >= (int)sizeof in_buf) {
            info.dropped++;             /* someone else's, or too long */
            continue;
        }
        info.received++;
        if (rx)
            rx(in_buf, r);
    }
    return moved;
}

void udp_peer_lost(void)
{
    sd = -1;                            /* the module stopped: its sockets with it */
    applied = 0xFFFFFFFFu;              /* found and opened again when it is back */
    out_rd = out_wr;
    set_state(req.want ? UDPP_NO_NET : UDPP_CLOSED, 0);
}
