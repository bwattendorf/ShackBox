/* PSKReporter's UDP sender: see udp_psk.h */
#define LOG_TAG "pskrep"
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "log.h"
#include "nwp.h"
#include "udp_psk.h"
#include "shackbox_pskreport.h"
#include "../app/pskrep.h"
#include <ti/drivers/net/wifi/simplelink.h>

#if PSKREP_BUILD

#define RETRY_MS     5000               /* the first wait after a failure; doubles */
#define RETRY_MAX_MS 60000

enum { B_FREE, B_CLAIMED, B_READY };

/* shared, under the critical section */
static volatile int want;
static volatile int buf_state;
static volatile int buf_n;
static volatile int open_now;
static volatile uint32_t openings;
static struct udp_psk_info info;
static uint8_t buf[UDP_PSK_MAX];

/* the Wi-Fi task's own */
static int sd = -1;
static uint32_t dest_ip, next_try, backoff = RETRY_MS;

_Static_assert(UDP_PSK_MAX == SBX_PSK_REP_MAX_DATAGRAM, "a datagram fits");

static uint32_t now_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}

void udp_psk_want(int on)
{
    int changed;

    taskENTER_CRITICAL();
    changed = want != !!on;
    want = !!on;
    if (!on && buf_state == B_READY)
        buf_state = B_FREE;             /* not wanted: nothing left to send */
    taskEXIT_CRITICAL();
    if (changed)
        nwp_wake();
}

uint8_t *udp_psk_claim(void)
{
    uint8_t *b = 0;

    taskENTER_CRITICAL();
    if (want && open_now && buf_state == B_FREE) {
        buf_state = B_CLAIMED;
        b = buf;
    }
    taskEXIT_CRITICAL();
    return b;
}

void udp_psk_commit(int n)
{
    int ready = 0;

    taskENTER_CRITICAL();
    if (buf_state == B_CLAIMED) {
        ready = n > 0 && n <= UDP_PSK_MAX && want;
        buf_n = ready ? n : 0;
        buf_state = ready ? B_READY : B_FREE;
    }
    taskEXIT_CRITICAL();
    if (ready)
        nwp_wake();
}

uint32_t udp_psk_opened(void)
{
    return openings;
}

void udp_psk_info(struct udp_psk_info *i)
{
    taskENTER_CRITICAL();
    *i = info;
    i->open = open_now;
    taskEXIT_CRITICAL();
}

/* ------------------------------------------------------------ the Wi-Fi task */

static void set_open(int on)
{
    taskENTER_CRITICAL();
    if (on && !open_now)
        openings++;
    open_now = on;
    if (!on && buf_state == B_READY)
        buf_state = B_FREE;             /* the network gone: the library's spots were in it, lost */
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

static void failed(const char *what, int r)
{
    LOGW("%s: %d; again in %lu s", what, r, (unsigned long)(backoff / 1000));
    next_try = now_ms() + backoff;
    backoff = backoff * 2 > RETRY_MAX_MS ? RETRY_MAX_MS : backoff * 2;
}

/* the socket, bound to our port (any if it is taken): 0 or < 0 */
static int open_socket(void)
{
    SlSockAddrIn_t a;
    SlSockNonblocking_t nb = { .NonBlockingEnabled = 1 };
    int s = sl_Socket(SL_AF_INET, SL_SOCK_DGRAM, SL_IPPROTO_UDP), r;

    if (s < 0)
        return s;
    memset(&a, 0, sizeof a);
    a.sin_family = SL_AF_INET;
    a.sin_port = sl_Htons(UDP_PSK_LOCAL_PORT);
    a.sin_addr.s_addr = SL_INADDR_ANY;
    r = sl_Bind(s, (SlSockAddr_t *)&a, sizeof a);
    if (r < 0) {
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

int udp_psk_poll(int have_ip)
{
    SlSockAddrIn_t to;
    int r, n;

    if (!want || !have_ip) {
        close_socket();
        dest_ip = 0;
        backoff = RETRY_MS;
        next_try = now_ms();
        return 0;
    }
    if (!dest_ip || sd < 0) {
        if ((int32_t)(now_ms() - next_try) < 0)
            return 0;
        if (!dest_ip) {
            _u32 found = 0;

            /* blocks this task until the NWP answers (its DNS client's
             * timeout); asked again only after a backoff */
            r = sl_NetAppDnsGetHostByName((_i8 *)SBX_PSK_REP_HOST, (_u16)strlen(SBX_PSK_REP_HOST), &found,
                                          SL_AF_INET);
            if (r < 0 || !found) {
                failed(SBX_PSK_REP_HOST, r);
                return 0;
            }
            dest_ip = found;
        }
        if ((r = open_socket()) < 0) {
            failed("no socket", r);
            return 0;
        }
        backoff = RETRY_MS;
        set_open(1);
        LOGI("ready: %s port %d", SBX_PSK_REP_HOST, SBX_PSK_REP_PORT);
    }
    if (buf_state != B_READY)
        return 0;
    n = buf_n;
    memset(&to, 0, sizeof to);
    to.sin_family = SL_AF_INET;
    to.sin_port = sl_Htons(SBX_PSK_REP_PORT);
    to.sin_addr.s_addr = sl_Htonl(dest_ip);
    r = sl_SendTo(sd, buf, (_u16)n, 0, (SlSockAddr_t *)&to, sizeof to);
    if (r == SL_ERROR_BSD_EAGAIN || r == SL_ERROR_BSD_ENOBUFS)
        return 0;                       /* the NWP is busy: next time */
    taskENTER_CRITICAL();
    if (r < 0)
        info.failed++;
    else
        info.sent++;
    buf_state = B_FREE;
    taskEXIT_CRITICAL();
    if (r < 0)
        LOGW("send: %d", r);
    else
        LOGI("%d bytes sent", n);
    return 1;
}

void udp_psk_lost(void)
{
    sd = -1;                            /* the module stopped: its sockets with it */
    dest_ip = 0;
    set_open(0);
}

#else /* !PSKREP_BUILD (app/pskrep.h): no socket, no buffer */

void udp_psk_want(int on)
{
    (void)on;
}

uint8_t *udp_psk_claim(void)
{
    return 0;
}

void udp_psk_commit(int n)
{
    (void)n;
}

uint32_t udp_psk_opened(void)
{
    return 0;
}

void udp_psk_info(struct udp_psk_info *i)
{
    *i = (struct udp_psk_info){ 0 };
}

int udp_psk_poll(int have_ip)
{
    (void)have_ip;
    return 0;
}

void udp_psk_lost(void)
{
}

#endif
