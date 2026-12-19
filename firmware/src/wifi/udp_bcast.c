/* One UDP socket for broadcasts: see udp_bcast.h */
#define LOG_TAG "bcast"
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "log.h"
#include "nwp.h"
#include "udp_bcast.h"
#include <ti/drivers/net/wifi/simplelink.h>

#define OUT_N 4                         /* datagrams queued to send */
#define IN_N 8                          /* and heard, until the page takes them */
#define RETRY_MS 5000

struct dgram {
    uint8_t n;
    uint8_t b[UDP_BCAST_MAX];
};

/* what was asked (any task), under the critical section */
static struct {
    int want;
    uint16_t port;
    uint32_t gen;
} req;

static struct dgram out[OUT_N], in[IN_N];
static volatile uint32_t out_wr, out_rd, in_wr, in_rd;
static struct udp_bcast_info info;      /* under the critical section */

/* the Wi-Fi task's own */
static int sd = -1;
static uint32_t applied = 0xFFFFFFFFu, next_try, dest_ip;

static uint32_t now_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}

void udp_bcast_open(uint16_t port)
{
    int changed = 0;

    taskENTER_CRITICAL();
    if (!req.want || port != req.port) {
        req.want = 1;
        req.port = port;
        req.gen++;
        changed = 1;
    }
    taskEXIT_CRITICAL();
    if (changed)
        nwp_wake();
}

void udp_bcast_close(void)
{
    taskENTER_CRITICAL();
    if (req.want) {
        req.want = 0;
        req.gen++;
    }
    taskEXIT_CRITICAL();
    nwp_wake();
}

int udp_bcast_send(const void *p, int n)
{
    int ok = 0;

    taskENTER_CRITICAL();
    if (req.want && n > 0 && n <= UDP_BCAST_MAX && out_wr - out_rd < OUT_N) {
        out[out_wr % OUT_N].n = (uint8_t)n;
        memcpy(out[out_wr % OUT_N].b, p, (unsigned)n);
        out_wr++;
        ok = 1;
    } else if (req.want) {
        info.dropped++;
    }
    taskEXIT_CRITICAL();
    if (ok)
        nwp_wake();
    return ok;
}

int udp_bcast_recv(void *p, int cap)
{
    int n = 0;

    taskENTER_CRITICAL();
    if (in_rd != in_wr) {
        n = in[in_rd % IN_N].n;
        if (n > cap)
            n = 0;                      /* too long for the caller: dropped */
        else
            memcpy(p, in[in_rd % IN_N].b, (unsigned)n);
        in_rd++;
    }
    taskEXIT_CRITICAL();
    return n;
}

void udp_bcast_info(struct udp_bcast_info *i)
{
    taskENTER_CRITICAL();
    *i = info;
    taskEXIT_CRITICAL();
}

/* ------------------------------------------------------------ the Wi-Fi task */

static void set_open(int open)
{
    taskENTER_CRITICAL();
    info.open = open;
    taskEXIT_CRITICAL();
}

static void close_socket(void)
{
    if (sd >= 0) {
        sl_Close(sd);
        sd = -1;
        LOGI("socket closed");
    }
    set_open(0);
}

/* the network's broadcast address, host order: from the station's address
 * and mask, else all ones */
static uint32_t broadcast_ip(void)
{
    SlNetCfgIpV4Args_t a;
    _u16 len = sizeof a, dhcp = 0;

    memset(&a, 0, sizeof a);
    if (sl_NetCfgGet(SL_NETCFG_IPV4_STA_ADDR_MODE, &dhcp, &len, (_u8 *)&a) < 0 || !a.Ip || !a.IpMask)
        return 0xFFFFFFFFu;
    return (uint32_t)a.Ip | ~(uint32_t)a.IpMask;
}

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
    if (r < 0) {
        sl_Close(s);
        return r;
    }
    sl_SetSockOpt(s, SL_SOL_SOCKET, SL_SO_NONBLOCKING, &nb, sizeof nb);
    sd = s;
    dest_ip = broadcast_ip();
    LOGI("port %u open, to %lu.%lu.%lu.%lu", port, (unsigned long)(dest_ip >> 24),
         (unsigned long)(dest_ip >> 16 & 255), (unsigned long)(dest_ip >> 8 & 255), (unsigned long)(dest_ip & 255));
    set_open(1);
    return 0;
}

int udp_bcast_poll(int have_ip)
{
    uint8_t buf[UDP_BCAST_MAX + 1];
    uint32_t gen;
    uint16_t port;
    int want, moved = 0, r;

    taskENTER_CRITICAL();
    want = req.want;
    gen = req.gen;
    port = req.port;
    taskEXIT_CRITICAL();
    if (gen != applied) {               /* a new request: from the start */
        close_socket();
        applied = gen;
        next_try = now_ms();
        taskENTER_CRITICAL();
        in_rd = in_wr;                  /* nothing heard before it was asked */
        taskEXIT_CRITICAL();
    }
    if (!want || !have_ip) {
        close_socket();
        out_rd = out_wr;                /* nothing to send to a network not there */
        return 0;
    }
    if (sd < 0) {
        if ((int32_t)(now_ms() - next_try) < 0)
            return 0;
        if ((r = open_socket(port)) < 0) {
            LOGW("port %u: %d; again in %u s", port, r, RETRY_MS / 1000);
            next_try = now_ms() + RETRY_MS;
            return 0;
        }
    }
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
    for (int i = 0; i < 16 && sd >= 0; i++) {
        SlSockAddrIn_t from;
        SlSocklen_t len = sizeof from;

        r = sl_RecvFrom(sd, buf, sizeof buf, 0, (SlSockAddr_t *)&from, &len);
        if (r == SL_ERROR_BSD_EAGAIN)
            break;
        if (r < 0) {
            LOGW("receive: %d: the socket again", r);
            close_socket();
            break;
        }
        moved = 1;
        taskENTER_CRITICAL();
        if (r > 0 && r <= UDP_BCAST_MAX && in_wr - in_rd < IN_N) {
            in[in_wr % IN_N].n = (uint8_t)r;
            memcpy(in[in_wr % IN_N].b, buf, (unsigned)r);
            in_wr++;
            info.received++;
        } else {
            info.dropped++;             /* too long, or the queue full */
        }
        taskEXIT_CRITICAL();
    }
    return moved;
}

void udp_bcast_lost(void)
{
    sd = -1;                            /* the module stopped: its sockets with it */
    applied = 0xFFFFFFFFu;              /* opened again when it is back */
    out_rd = out_wr;
    set_open(0);
}
