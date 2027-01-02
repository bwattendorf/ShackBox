/* A pretended Wi-Fi chip with one time server: see ntp_host.h */
#include <string.h>
#include "rtos.h"
#include "host.h"
#include "gps.h"
#include "ntp_host.h"
#include "nwp.h"
#include "qso_ntp.h"
#include "settings.h"
#include "udp_ntp.h"
#include <ti/drivers/net/wifi/simplelink.h>

struct gps_state gps;
enum nh_how nh_how;
char nh_kiss[5];
int64_t nh_utc0, nh_wrong;
uint32_t nh_there, nh_back, nh_held, nh_sent_at[64];
int nh_joined, nh_dns_bad, nh_no_random, nh_busy, nh_ready, nh_gone, nh_looked, nh_sent, nh_open, nh_bad_sent, nh_saves;
uint8_t nh_last[48];
char nh_name[64];
static struct settings set;
static uint32_t seed = 1;
static int sock;
static struct { uint32_t at, from; uint16_t port; uint8_t b[96]; int n, sd; } way[8];

int remote_local(void) { return 1; }
int same_text(const char *a, const char *b) { return !strcmp(a, b); }
uint32_t parse_number(const char *s, int base, int *ok) { (void)s; (void)base; *ok = 0; return 0; }
void settings_read(size_t off, void *dst, size_t n) { memcpy(dst, (const char *)&set + off, n); }
void settings_update(int (*fn)(struct settings *s, void *arg), void *arg) { nh_saves += fn(&set, arg) != 0; }
int settings_ready(void) { return nh_ready; }
uint32_t wifi_address(int *on) { (void)on; return nh_joined ? 0x0A010277u : 0; }
void nwp_wake(void) {}
int nwp_random(uint8_t *out, int n)
{
    if (nh_no_random)
        return -1;
    for (int i = 0; i < n; i++)
        out[i] = (uint8_t)((seed = seed * 1103515245u + 12345u) >> 16);
    return 0;
}

void nh_reset(void)
{
    memset(&set, 0, sizeof set);
    memset(&gps, 0, sizeof gps);
    memset(way, 0, sizeof way);
    nh_how = NH_ANSWER;
    nh_wrong = 0;
    nh_there = nh_back = 20;
    nh_held = 1;
    nh_joined = nh_ready = 1;
    nh_dns_bad = nh_no_random = nh_busy = nh_gone = nh_looked = nh_sent = nh_bad_sent = nh_saves = 0;
    nh_name[0] = 0;
}

int64_t nh_truth(void) { return nh_utc0 + host_rtos_ticks; }

void nh_deliver(uint32_t in, uint32_t from, uint16_t port, const uint8_t *b, int n)
{
    for (int i = 0; i < 8; i++)
        if (!way[i].n) {
            way[i].at = host_rtos_ticks + in;
            way[i].from = from;
            way[i].port = port;
            memcpy(way[i].b, b, (size_t)n);
            way[i].n = n;
            way[i].sd = sock;
            return;
        }
}

static void be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24), p[1] = (uint8_t)(v >> 16), p[2] = (uint8_t)(v >> 8), p[3] = (uint8_t)v; }
static void ntp(uint8_t *p, int64_t ms)
{
    be32(p, (uint32_t)(ms / 1000 + 2208988800LL));
    be32(p + 4, (uint32_t)(((uint64_t)(ms % 1000) << 32) / 1000 + 1));
}

/* the server's answer to @q */
static void serve(const uint8_t *q)
{
    int64_t came = nh_truth() + nh_there + nh_wrong;
    uint32_t in = nh_there + nh_held + nh_back;
    uint8_t b[48] = { 0x24, 1, 6, 0xEC };
    uint32_t from = NH_SERVER;
    uint16_t port = 123;

    if (nh_how == NH_LOST)
        return;
    be32(b + 4, 655);                   /* root delay 10 ms, dispersion 2 ms */
    be32(b + 8, 131);
    memcpy(b + 12, "GPS", 3);
    ntp(b + 16, came - 60000);
    memcpy(b + 24, q + 40, 8);
    ntp(b + 32, came);
    ntp(b + 40, came + nh_held);
    switch (nh_how) {
    case NH_WRONG_ORIGIN:  b[31] ^= 1; break;
    case NH_WRONG_ADDRESS: from = NH_OTHER; break;
    case NH_WRONG_PORT:    port = 1123; break;
    case NH_KISS:          b[0] = 0xE4, b[1] = 0, memcpy(b + 12, nh_kiss, 4); break;
    case NH_UNSYNC:        b[0] = 0xE4; break;
    case NH_MODE:          b[0] = 0x23; break;
    case NH_VERSION:       b[0] = 0x0C; break;
    case NH_FAR:           be32(b + 8, 2u << 16); break;
    case NH_NEGATIVE:      ntp(b + 40, came + 60000); break;    /* had it longer than we waited */
    default: break;
    }
    nh_deliver(in, from, port, b, nh_how == NH_SHORT ? 47 : 48);
    if (nh_how == NH_TWICE)
        nh_deliver(in + 1, from, port, b, 48);
}

/* ------------------------------------------------------------ the chip */

_i16 sl_Socket(_i16 d, _i16 t, _i16 p)
{
    (void)d; (void)t; (void)p;
    if (nh_gone)
        return -1;
    nh_open++;
    return (_i16)(++sock & 0xFF);
}
_i16 sl_Close(_i16 sd) { CHECK_EQ(sd, sock & 0xFF); nh_open--; return 0; }
_i16 sl_Bind(_i16 sd, const SlSockAddr_t *a, _i16 n)
{
    (void)sd; (void)n;
    CHECK_EQ(((const SlSockAddrIn_t *)a)->sin_port, 0);         /* any port: the chip's choice */
    return 0;
}
_i16 sl_SetSockOpt(_i16 sd, _i16 l, _i16 o, const void *v, SlSocklen_t n) { (void)sd; (void)l; (void)o; (void)v; (void)n; return 0; }
_i16 sl_NetAppDnsGetHostByName(_i8 *h, _u16 n, _u32 *ip, uint8_t f)
{
    (void)f;
    nh_looked++;
    memset(nh_name, 0, sizeof nh_name);
    memcpy(nh_name, h, n);
    if (nh_dns_bad)
        return -161;
    *ip = NH_SERVER;
    return 0;
}
_i16 sl_SendTo(_i16 sd, const void *p, _i16 n, _i16 f, const SlSockAddr_t *to, SlSocklen_t tn)
{
    const SlSockAddrIn_t *a = (const SlSockAddrIn_t *)to;
    const uint8_t *q = p;

    (void)sd; (void)f; (void)tn;
    if (nh_busy) {
        nh_busy--;
        return SL_ERROR_BSD_EAGAIN;
    }
    CHECK_EQ(n, 48);
    CHECK_EQ(a->sin_addr.s_addr, sl_Htonl(NH_SERVER));
    CHECK_EQ(a->sin_port, sl_Htons(123));
    CHECK_EQ(q[0] & 7, 3);              /* a client's */
    for (int i = 1; i < 40; i++)
        nh_bad_sent += q[i] != 0;       /* nothing about this radio goes out */
    if (nh_sent < 64)
        nh_sent_at[nh_sent] = host_rtos_ticks;
    nh_sent++;
    memcpy(nh_last, p, sizeof nh_last);
    serve(p);
    return n;
}
_i16 sl_RecvFrom(_i16 sd, void *p, _i16 n, _i16 f, SlSockAddr_t *to, SlSocklen_t *l)
{
    SlSockAddrIn_t *a = (SlSockAddrIn_t *)to;

    (void)f;
    for (int i = 0; i < 8; i++)
        if (way[i].n && (int32_t)(host_rtos_ticks - way[i].at) >= 0) {
            int k = way[i].n < n ? way[i].n : n;

            way[i].n = 0;
            if ((way[i].sd & 0xFF) != sd)
                continue;               /* for a socket closed since: nowhere to go */
            memcpy(p, way[i].b, (size_t)k);
            a->sin_family = SL_AF_INET;
            a->sin_addr.s_addr = sl_Htonl(way[i].from);
            a->sin_port = sl_Htons(way[i].port);
            *l = sizeof *a;
            return (_i16)k;
        }
    return SL_ERROR_BSD_EAGAIN;
}

void nh_run(uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 5) {
        host_rtos_ticks += 5;
        udp_ntp_poll(nh_joined);
        qso_ntp_poll();
    }
}
