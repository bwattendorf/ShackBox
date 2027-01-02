/* One question to a time server: see udp_ntp.h */
#define LOG_TAG "ntp"
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "log.h"
#include "nwp.h"
#include "udp_ntp.h"
#include <ti/drivers/net/wifi/simplelink.h>

#define LOOKS         3                 /* the NWP's DNS client fails now and then (tcp_stream.c) */
#define LOOK_AGAIN_MS 1000u
#define TX_AT         40                /* the transmit time in a datagram */
#define ORIGIN_AT     24                /* ... and where the answer carries it back */

/* shared, under the critical section */
static volatile enum udp_ntp_state state;
static uint32_t gen;                    /* counts asks and cancels */
static char req_host[UDP_NTP_HOST];
static uint8_t req_pkt[UDP_NTP_LEN];
static struct udp_ntp_result result;

/* the Wi-Fi task's own */
static enum { P_IDLE, P_LOOK, P_SEND, P_WAIT } phase;
static int sd = -1;
static uint32_t applied, t0;
static int looks;
static _u32 dest;
static char host[UDP_NTP_HOST];
static uint8_t pkt[UDP_NTP_LEN];
static uint32_t sent_ms;

static uint32_t now_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}

int udp_ntp_ask(const char *h, const uint8_t *req)
{
    int r = -1;

    if (!h[0] || strlen(h) >= sizeof req_host)
        return -1;
    taskENTER_CRITICAL();
    if (state != UDP_NTP_BUSY) {
        memcpy(req_host, h, strlen(h) + 1);
        memcpy(req_pkt, req, sizeof req_pkt);
        gen++;
        state = UDP_NTP_BUSY;
        r = 0;
    }
    taskEXIT_CRITICAL();
    if (!r)
        nwp_wake();
    return r;
}

enum udp_ntp_state udp_ntp_take(struct udp_ntp_result *r)
{
    enum udp_ntp_state s;

    taskENTER_CRITICAL();
    s = state;
    if (s == UDP_NTP_ANSWER)
        *r = result;
    if (s != UDP_NTP_BUSY)
        state = UDP_NTP_IDLE;
    taskEXIT_CRITICAL();
    return s;
}

void udp_ntp_cancel(void)
{
    taskENTER_CRITICAL();
    gen++;
    state = UDP_NTP_IDLE;
    taskEXIT_CRITICAL();
}

/* ------------------------------------------------------------ the Wi-Fi task */

static void shut(void)
{
    if (sd >= 0)
        sl_Close(sd);
    sd = -1;
    phase = P_IDLE;
}

/* over: @s, if it is still wanted */
static void end(enum udp_ntp_state s, const uint8_t *answer, uint32_t at_ms)
{
    shut();
    taskENTER_CRITICAL();
    if (applied == gen && state == UDP_NTP_BUSY) {
        if (answer) {
            memcpy(result.pkt, answer, sizeof result.pkt);
            memcpy(result.tx, pkt + TX_AT, sizeof result.tx);
            result.sent_ms = sent_ms;
            result.at_ms = at_ms;
        }
        state = s;
    }
    taskEXIT_CRITICAL();
}

/* @h, four numbers 0..255 with dots between, into @ip: 1. (The module takes
 * even "192.168.1.50" for a name: tcp_stream.c) */
static int numeric(const char *h, _u32 *ip)
{
    _u32 a = 0;

    for (int part = 0; part < 4; part++) {
        unsigned v = 0, n = 0;

        for (; *h >= '0' && *h <= '9' && n < 3; h++, n++)
            v = v * 10 + (unsigned)(*h - '0');
        if (!n || v > 255 || *h != (part < 3 ? '.' : 0))
            return 0;
        h++;
        a = a << 8 | v;
    }
    *ip = a;
    return a != 0;
}

/* the address, then the socket */
static void look(void)
{
    SlSockNonblocking_t nb = { .NonBlockingEnabled = 1 };
    SlSockAddrIn_t a;
    uint8_t rnd[8];
    int r;

    if (looks && now_ms() - t0 < LOOK_AGAIN_MS)
        return;
    dest = 0;
    r = numeric(host, &dest) ? 0 : sl_NetAppDnsGetHostByName((_i8 *)host, (_u16)strlen(host), &dest, SL_AF_INET);
    if (r < 0 || !dest) {
        t0 = now_ms();
        if (++looks < LOOKS)
            return;
        LOGW("%s: no address (%d)", host, r);
        end(UDP_NTP_NO_NAME, 0, 0);
        return;
    }
    if (!nwp_random(rnd, sizeof rnd))
        memcpy(pkt + TX_AT, rnd, sizeof rnd);       /* else as it came: the radio's own count in it */
    pkt[TX_AT] |= 1;                                /* never all 0: "no time" */
    if ((sd = sl_Socket(SL_AF_INET, SL_SOCK_DGRAM, SL_IPPROTO_UDP)) < 0) {
        LOGW("no socket (%d)", sd);
        sd = -1;
        end(UDP_NTP_NO_NET, 0, 0);
        return;
    }
    memset(&a, 0, sizeof a);
    a.sin_family = SL_AF_INET;
    a.sin_addr.s_addr = SL_INADDR_ANY;
    if ((r = sl_Bind(sd, (SlSockAddr_t *)&a, sizeof a)) < 0) {      /* any port */
        LOGW("no port (%d)", r);
        end(UDP_NTP_NO_NET, 0, 0);
        return;
    }
    sl_SetSockOpt(sd, SL_SOL_SOCKET, SL_SO_NONBLOCKING, &nb, sizeof nb);
    t0 = now_ms();
    phase = P_SEND;
}

static int send_it(void)
{
    SlSockAddrIn_t to;
    int r;

    memset(&to, 0, sizeof to);
    to.sin_family = SL_AF_INET;
    to.sin_port = sl_Htons(UDP_NTP_PORT);
    to.sin_addr.s_addr = sl_Htonl(dest);
    sent_ms = now_ms();
    r = sl_SendTo(sd, pkt, sizeof pkt, 0, (SlSockAddr_t *)&to, sizeof to);
    if ((r == SL_ERROR_BSD_EAGAIN || r == SL_ERROR_BSD_ENOBUFS) && now_ms() - t0 < UDP_NTP_WAIT_MS)
        return 0;                       /* the NWP is busy: next time, with that time's tick */
    if (r < 0) {
        LOGW("%s: not sent (%d)", host, r);
        end(UDP_NTP_NO_NET, 0, 0);
        return 1;
    }
    phase = P_WAIT;
    return 1;
}

static int wait_it(void)
{
    uint8_t b[96];
    SlSockAddrIn_t a;
    SlSocklen_t len;

    for (int i = 0; i < 4; i++) {       /* a turn's share: the others are waiting too */
        uint32_t at;
        int r;

        memset(&a, 0, sizeof a);
        len = sizeof a;
        r = sl_RecvFrom(sd, b, sizeof b, 0, (SlSockAddr_t *)&a, &len);
        at = now_ms();
        if (r == SL_ERROR_BSD_EAGAIN)
            break;
        if (r < 0) {
            LOGW("%s: receive %d", host, r);
            end(UDP_NTP_NO_ANSWER, 0, 0);
            return 1;
        }
        if (at - sent_ms <= UDP_NTP_WAIT_MS && len >= (SlSocklen_t)sizeof a && a.sin_addr.s_addr == sl_Htonl(dest) &&
            a.sin_port == sl_Htons(UDP_NTP_PORT) && r >= UDP_NTP_LEN && !memcmp(b + ORIGIN_AT, pkt + TX_AT, 8)) {
            end(UDP_NTP_ANSWER, b, at);
            return 1;
        }
        /* someone else's, or not an answer to this question: its own may still come */
    }
    if (now_ms() - sent_ms > UDP_NTP_WAIT_MS) {
        LOGW("%s: no answer", host);
        end(UDP_NTP_NO_ANSWER, 0, 0);
        return 1;
    }
    return 0;
}

int udp_ntp_poll(int have_ip)
{
    int fresh = 0;

    if (phase != P_IDLE && applied != gen)
        shut();                         /* cancelled, or another asked for */
    if (phase == P_IDLE) {
        if (state != UDP_NTP_BUSY)
            return 0;
        taskENTER_CRITICAL();
        if (state == UDP_NTP_BUSY) {
            applied = gen;
            memcpy(host, req_host, sizeof host);
            memcpy(pkt, req_pkt, sizeof pkt);
            fresh = 1;
        }
        taskEXIT_CRITICAL();
        if (!fresh)
            return 0;
        looks = 0;
        phase = P_LOOK;
    }
    if (!have_ip) {
        end(UDP_NTP_NO_NET, 0, 0);
        return 0;
    }
    if (phase == P_LOOK)
        look();
    if (phase == P_SEND)
        return send_it();
    return phase == P_WAIT ? wait_it() : 0;
}

void udp_ntp_lost(void)
{
    sd = -1;                            /* the module stopped: its sockets with it */
    if (phase != P_IDLE)
        end(UDP_NTP_NO_NET, 0, 0);
}
