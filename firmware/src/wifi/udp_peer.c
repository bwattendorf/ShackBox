/* One UDP socket to one peer: see udp_peer.h */
#define LOG_TAG "udp"
#include "FreeRTOS.h"
#include "task.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "nwp.h"
#include "udp_peer.h"
#include <ti/drivers/net/wifi/simplelink.h>

#define OUT_N        8                  /* datagrams queued to send: the relay sends voice */
#define RETRY_MS     5000               /* the first wait after a failure; doubles */
#define RETRY_MAX_MS 60000
#define HOST_MAX     40

/* one peer: what was asked, what waits to go, what is shown, the socket */
struct upeer {
    struct {                            /* asked for (any task), under the critical section */
        int want;
        char host[HOST_MAX];
        uint32_t ip;
        uint16_t port, local_port;
        udp_peer_rx_fn rx;
        uint32_t gen;                   /* counts the requests */
        uint32_t from;                  /* out_wr as it was made: what was queued before is another host's */
    } req;
    struct {
        uint16_t n;
        uint8_t b[UDP_PEER_MAX_OUT];
    } out[OUT_N];
    volatile uint32_t out_wr, out_rd;
    struct udp_peer_info info;          /* shown; under the critical section */
    /* the Wi-Fi task's own */
    int sd;                             /* -1 none */
    uint32_t applied;                   /* the request done */
    uint32_t dest_ip, next_try, backoff;
};

static struct upeer first = { .sd = -1, .applied = 0xFFFFFFFFu, .backoff = RETRY_MS };
static struct upeer *volatile peers[UDP_PEERS] = { &first };     /* the others: the heap, never freed */
static uint8_t in_buf[UDP_PEER_BIG_IN + 1];     /* 1 more: a longer one shows */

static uint32_t now_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}

static void set_state(struct upeer *u, enum udp_peer_state s, uint32_t ip)
{
    taskENTER_CRITICAL();
    u->info.state = s;
    u->info.ip = ip;
    u->info.retry_ms = s == UDPP_NO_ADDRESS && (int32_t)(u->next_try - now_ms()) > 0 ? u->next_try - now_ms() : 0;
    if (s != UDPP_NO_ADDRESS)
        u->info.no_socket = 0;
    taskEXIT_CRITICAL();
}

static struct upeer *peer(int k)
{
    return k >= 0 && k < UDP_PEERS ? peers[k] : 0;
}

int udp_peer_open_n(int k, const char *host, uint32_t ip, uint16_t port, uint16_t local_port, udp_peer_rx_fn rx)
{
    struct upeer *u = peer(k);
    int changed = 0;

    if (!u) {
        if (k < 0 || k >= UDP_PEERS || !heap_room(sizeof *u + 256) || !(u = pvPortMalloc(sizeof *u)))
            return 0;
        memset(u, 0, sizeof *u);
        u->sd = -1;
        u->applied = 0xFFFFFFFFu;
        u->backoff = RETRY_MS;
        __asm__ volatile("" ::: "memory");      /* made before the Wi-Fi task sees it */
        peers[k] = u;
    }
    taskENTER_CRITICAL();
    if (!u->req.want || ip != u->req.ip || port != u->req.port || local_port != u->req.local_port || rx != u->req.rx ||
        strncmp(host ? host : "", u->req.host, HOST_MAX)) {
        u->req.want = 1;
        format(u->req.host, sizeof u->req.host, "%s", host ? host : "");
        u->req.ip = ip;
        u->req.port = port;
        u->req.local_port = local_port;
        u->req.rx = rx;
        u->req.gen++;
        u->req.from = u->out_wr;
        changed = 1;
    }
    taskEXIT_CRITICAL();
    if (changed)
        nwp_wake();
    return 1;
}

void udp_peer_close_n(int k)
{
    struct upeer *u = peer(k);

    if (!u)
        return;
    taskENTER_CRITICAL();
    if (u->req.want) {
        u->req.want = 0;
        u->req.gen++;
        u->req.from = u->out_wr;
    }
    taskEXIT_CRITICAL();
    nwp_wake();
}

int udp_peer_send_n(int k, const void *p, int n)
{
    struct upeer *u = peer(k);
    int ok = 0;

    if (!u)
        return 0;
    taskENTER_CRITICAL();
    if (u->req.want && n > 0 && n <= UDP_PEER_MAX_OUT && u->out_wr - u->out_rd < OUT_N) {
        u->out[u->out_wr % OUT_N].n = (uint16_t)n;
        memcpy(u->out[u->out_wr % OUT_N].b, p, (unsigned)n);
        u->out_wr++;
        ok = 1;
    }
    taskEXIT_CRITICAL();
    if (ok)
        nwp_wake();
    return ok;
}

int udp_peer_idle_n(int k)
{
    struct upeer *u = peer(k);

    return !u || u->out_wr == u->out_rd;
}

void udp_peer_info_n(int k, struct udp_peer_info *i)
{
    struct upeer *u = peer(k);

    if (!u) {
        memset(i, 0, sizeof *i);        /* never opened: UDPP_CLOSED */
        return;
    }
    taskENTER_CRITICAL();
    *i = u->info;
    taskEXIT_CRITICAL();
}

int udp_peer_any(void)
{
    for (int k = 0; k < UDP_PEERS; k++)
        if (peers[k] && peers[k]->info.state != UDPP_CLOSED)
            return 1;
    return 0;
}

/* peer 0: the hotspot's one network, as before there were more */
void udp_peer_open(const char *host, uint32_t ip, uint16_t port, uint16_t local_port, udp_peer_rx_fn rx)
{
    udp_peer_open_n(0, host, ip, port, local_port, rx);
}

void udp_peer_close(void)
{
    udp_peer_close_n(0);
}

int udp_peer_send(const void *p, int n)
{
    return udp_peer_send_n(0, p, n);
}

int udp_peer_idle(void)
{
    return udp_peer_idle_n(0);
}

void udp_peer_info(struct udp_peer_info *i)
{
    udp_peer_info_n(0, i);
}

/* ------------------------------------------------------------ the Wi-Fi task */

static void close_socket(struct upeer *u)
{
    if (u->sd >= 0) {
        sl_Close(u->sd);
        u->sd = -1;
        LOGI("socket closed");
    }
}

static void failed(struct upeer *u, const char *what, int r)
{
    LOGW("%s: %d; again in %lu s", what, r, (unsigned long)(u->backoff / 1000));
    u->next_try = now_ms() + u->backoff;
    u->backoff = u->backoff * 2 > RETRY_MAX_MS ? RETRY_MAX_MS : u->backoff * 2;
    set_state(u, UDPP_NO_ADDRESS, 0);
}

/* the socket, bound to @port (any if it is taken): 0 or < 0 */
static int open_socket(struct upeer *u, uint16_t port)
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
    u->sd = s;
    return 0;
}

static int poll_one(struct upeer *u, int max_in, int have_ip)
{
    char host[HOST_MAX];
    uint32_t gen, ip, from, end;
    uint16_t port, local_port;
    udp_peer_rx_fn rx;
    int want, moved = 0, r;

    taskENTER_CRITICAL();
    want = u->req.want;
    gen = u->req.gen;
    memcpy(host, u->req.host, sizeof host);
    ip = u->req.ip;
    port = u->req.port;
    local_port = u->req.local_port;
    rx = u->req.rx;
    from = u->req.from;
    end = u->out_wr;                    /* these are for this host; one queued later may be for the next */
    taskEXIT_CRITICAL();
    if (gen != u->applied) {            /* a new request: from the start */
        close_socket(u);
        if ((int32_t)(from - u->out_rd) > 0)
            u->out_rd = from;           /* never to a host it was not made for (a login's digest) */
        u->applied = gen;
        u->dest_ip = 0;
        u->next_try = now_ms();
        u->backoff = RETRY_MS;
    }
    if (!want || !have_ip) {
        close_socket(u);
        if (!want)
            u->out_rd = end;            /* nothing left for a peer no longer asked for */
        set_state(u, want ? UDPP_NO_NET : UDPP_CLOSED, u->dest_ip);
        return 0;
    }
    if (!u->dest_ip || u->sd < 0) {
        if ((int32_t)(now_ms() - u->next_try) < 0) {
            set_state(u, UDPP_NO_ADDRESS, 0);
            return 0;
        }
        if (!u->dest_ip && ip) {
            u->dest_ip = ip;
        } else if (!u->dest_ip) {
            _u32 found = 0;

            set_state(u, UDPP_RESOLVING, 0);
            /* blocks this task until the NWP answers (its DNS client's
             * timeout); asked again only after a backoff */
            r = sl_NetAppDnsGetHostByName((_i8 *)host, (_u16)strlen(host), &found, SL_AF_INET);
            if (r < 0 || !found) {
                failed(u, host, r);
                return 0;
            }
            u->dest_ip = found;
            LOGI("%s is %lu.%lu.%lu.%lu", host, (unsigned long)(found >> 24), (unsigned long)(found >> 16 & 255),
                 (unsigned long)(found >> 8 & 255), (unsigned long)(found & 255));
        }
        if (u->sd < 0 && (r = open_socket(u, local_port)) < 0) {
            u->info.no_socket = 1;      /* all 16 in use (udp_peer.h) */
            failed(u, "no socket", r);
            return 0;
        }
        u->backoff = RETRY_MS;
        set_state(u, UDPP_OPEN, u->dest_ip);
    }
    /* out */
    while (u->out_rd != end) {
        SlSockAddrIn_t to;

        memset(&to, 0, sizeof to);
        to.sin_family = SL_AF_INET;
        to.sin_port = sl_Htons(port);
        to.sin_addr.s_addr = sl_Htonl(u->dest_ip);
        r = sl_SendTo(u->sd, u->out[u->out_rd % OUT_N].b, u->out[u->out_rd % OUT_N].n, 0, (SlSockAddr_t *)&to, sizeof to);
        if (r == SL_ERROR_BSD_EAGAIN || r == SL_ERROR_BSD_ENOBUFS)
            break;                      /* the NWP is busy: next time */
        if (r < 0)
            LOGW("send: %d", r);
        else
            u->info.sent++;
        u->out_rd++;
        moved = 1;
    }
    /* in: what came, from the peer only */
    for (int i = 0; i < 32 && u->sd >= 0; i++) {
        SlSockAddrIn_t from;
        SlSocklen_t len = sizeof from;

        r = sl_RecvFrom(u->sd, in_buf, (_i16)max_in, 0, (SlSockAddr_t *)&from, &len);
        if (r == SL_ERROR_BSD_EAGAIN)
            break;
        if (r < 0) {
            LOGW("receive: %d: the socket again", r);
            close_socket(u);
            break;
        }
        moved = 1;
        if (len < (SlSocklen_t)sizeof from || from.sin_addr.s_addr != sl_Htonl(u->dest_ip) ||
            from.sin_port != sl_Htons(port) || r >= max_in) {
            u->info.dropped++;          /* someone else's, or too long */
            continue;
        }
        u->info.received++;
        if (rx)
            rx(in_buf, r);
    }
    return moved;
}

int udp_peer_poll(int have_ip)
{
    int moved = 0;

    for (int k = 0; k < UDP_PEERS; k++)
        if (peers[k])
            moved |= poll_one(peers[k], k == 3 ? UDP_PEER_BIG_IN + 1 : UDP_PEER_MAX_IN, have_ip);
    return moved;
}

void udp_peer_lost(void)
{
    for (int k = 0; k < UDP_PEERS; k++) {
        struct upeer *u = peers[k];

        if (!u)
            continue;
        u->sd = -1;                     /* the module stopped: its sockets with it */
        u->applied = 0xFFFFFFFFu;       /* found and opened again when it is back */
        u->out_rd = u->out_wr;
        set_state(u, u->req.want ? UDPP_NO_NET : UDPP_CLOSED, 0);
    }
}
