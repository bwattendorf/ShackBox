/* tcp_stream.c with the Wi-Fi module's host driver stood in for: a plain
 * connection opened (the name, the socket, a connect that takes a few
 * turns), bytes both ways through the rings in order (a send the module
 * takes in part or not at once), the server's close (what came still
 * read), closed (the socket shut, the rings back to the heap); TLS: the
 * module told TLS 1.2 and the host's name to check, its clock set from
 * the GPS's time, a server it could not check refused before any byte
 * is sent (no root, a date error), a checked one opened; no network, an
 * unknown name (shackbox.app's asked at a public name server, no other),
 * refused, timed out, no heap, two at once refused. No
 * byte that passes through is logged. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
/* the rings as they go back to the heap: nothing that went over is in them */
static int given, dirty_;
static void looked_free(void *p)
{
    given++;
    for (size_t i = 0; i < 8192; i++)
        dirty_ += ((uint8_t *)p)[i] != 0;
    vPortFree(p);
}
#define vPortFree looked_free
#include "../wifi/tcp_stream.c"
#undef vPortFree

void nwp_wake(void) {}
/* no root of ours: SET > WLAN Set > Root certificates OFF (with them: test_tls_roots) */
const char *wifi_roots_ca_for_host(const char *h) { (void)h; return 0; }
_u16 sl_Htons(_u16 v) { return (_u16)(v >> 8 | v << 8); }
_u32 sl_Htonl(_u32 v) { return v >> 24 | (v >> 8 & 0xFF00) | (v << 8 & 0xFF0000) | v << 24; }

/* ------------------------------------------------------------ the module */

static int dns_ok = 1, sockets, closes, open_sd = -1;
static int last_proto, set_method = -1, set_nb;
static char set_domain[80];
static SlDateTime_t set_date;
static int date_sets, refuse_opt = -1, refuse_date;     /* the option, or the clock, the module says no to */
static int connect_script[8], connect_n, connect_at;
static uint8_t sent[8192];
static int sent_n, send_limit = 1 << 30, send_error;
static uint8_t to_recv[8192];
static int recv_n, recv_at, recv_closed, recv_error;

static int looked;
static uint32_t look_ticks;              /* how long the module takes over a name */
static _u32 dns_ip = 0x0A000001, went_to;

_i16 sl_NetAppDnsGetHostByName(_i8 *name, const _u16 len, _u32 *ip, const _u8 family)
{
    (void)name, (void)len, (void)family;
    looked++;
    host_rtos_ticks += look_ticks;
    if (!dns_ok)
        return -1;
    *ip = dns_ip;
    return 0;
}

/* the public name servers, over UDP */
static int udp_opens, udp_closes, asks, binds, say_n, say_ok[2], ask_busy, ask_error, no_udp;
static _u32 asked[16], say_from[2] = { 0x01010101, 0x08080808 }, say_ip = 0xB9C76C99;
static _u16 asked_port, say_port = 53;
static uint8_t question[64];
static int question_n, answered, spoil;

_i16 sl_Socket(_i16 domain, _i16 type, _i16 proto)
{
    (void)domain;
    if (type == SL_SOCK_DGRAM) {
        if (no_udp)
            return SL_ERROR_BSD_ENSOCK;
        udp_opens++;
        return 6;
    }
    last_proto = proto;
    sockets++;
    return open_sd = 5;
}

_i16 sl_SetSockOpt(_i16 sd, _i16 level, _i16 name, const void *val, SlSocklen_t len)
{
    (void)sd, (void)level;
    if (name == SL_SO_SECMETHOD)
        set_method = ((const SlSockSecureMethod_t *)val)->SecureMethod;
    else if (name == SL_SO_SECURE_DOMAIN_NAME_VERIFICATION) {
        memcpy(set_domain, val, len);
        set_domain[len] = 0;
    } else if (name == SL_SO_NONBLOCKING)
        set_nb = ((const SlSockNonblocking_t *)val)->NonBlockingEnabled;
    return name == refuse_opt ? SL_ERROR_BSD_EINVAL : 0;
}

_i16 sl_DeviceSet(const _u8 id, const _u8 opt, const _u16 len, const _u8 *v)
{
    (void)id;
    if (opt == SL_DEVICE_GENERAL_DATE_TIME && len == sizeof set_date) {
        memcpy(&set_date, v, sizeof set_date);
        date_sets++;
    }
    return refuse_date ? SL_ERROR_BSD_EINVAL : 0;
}

_i16 sl_Connect(_i16 sd, const SlSockAddr_t *a, _i16 len)
{
    (void)sd, (void)len;
    went_to = sl_Htonl(((const SlSockAddrIn_t *)a)->sin_addr.s_addr);
    return (_i16)(connect_at < connect_n ? connect_script[connect_at++] : 0);
}

_i16 sl_Send(_i16 sd, const void *buf, _i16 len, _i16 flags)
{
    int n = len < send_limit ? len : send_limit;

    (void)sd, (void)flags;
    if (send_error)
        return (_i16)send_error;
    if (!n)
        return SL_ERROR_BSD_EAGAIN;
    memcpy(sent + sent_n, buf, (unsigned)n);
    sent_n += n;
    return (_i16)n;
}

_i16 sl_Recv(_i16 sd, void *buf, _i16 len, _i16 flags)
{
    int n = recv_n - recv_at;

    (void)sd, (void)flags;
    if (recv_error)
        return (_i16)recv_error;
    if (!n)
        return recv_closed ? 0 : SL_ERROR_BSD_EAGAIN;
    if (n > len)
        n = len;
    memcpy(buf, to_recv + recv_at, (unsigned)n);
    recv_at += n;
    return (_i16)n;
}

_i16 sl_Bind(_i16 sd, const SlSockAddr_t *a, _i16 len)
{
    (void)a, (void)len;
    binds += sd == 6;
    return 0;
}

_i16 sl_SendTo(_i16 sd, const void *buf, _i16 len, _i16 flags, const SlSockAddr_t *to, SlSocklen_t tolen)
{
    const SlSockAddrIn_t *a = (const SlSockAddrIn_t *)to;

    (void)flags, (void)tolen;
    CHECK_EQ(sd, 6);
    if (ask_busy) {
        ask_busy--;
        return SL_ERROR_BSD_EAGAIN;
    }
    if (ask_error)
        return (_i16)ask_error;
    asked[asks++ & 15] = sl_Htonl(a->sin_addr.s_addr);
    asked_port = sl_Htons(a->sin_port);
    memcpy(question, buf, (unsigned)len);
    question_n = len;
    answered = 0;
    return len;
}

/* say_ok[k]: 1 the k-th server gives say_ip, 2 it has no such name, 0 silent */
_i16 sl_RecvFrom(_i16 sd, void *buf, _i16 len, _i16 flags, SlSockAddr_t *from, SlSocklen_t *fromlen)
{
    SlSockAddrIn_t *a = (SlSockAddrIn_t *)from;
    _u32 to = asks ? asked[(asks - 1) & 15] : 0;
    int k = to == 0x08080808, n = question_n;
    uint8_t *b = buf;

    (void)flags, (void)len;
    CHECK_EQ(sd, 6);
    if (answered || !asks || !say_ok[k])
        return SL_ERROR_BSD_EAGAIN;
    answered = 1;
    say_n++;
    memset(a, 0, sizeof *a);
    a->sin_family = SL_AF_INET;
    a->sin_addr.s_addr = sl_Htonl(say_from[k]);
    a->sin_port = sl_Htons(say_port);
    *fromlen = sizeof *a;
    memcpy(b, question, (unsigned)n);
    b[2] |= 0x80;
    if (say_ok[k] == 2) {
        b[3] = 3;
        return (_i16)n;
    }
    b[7] = 1;
    memcpy(b + n, "\xC0\x0C\0\1\0\1\0\0\0\0\0\4", 12);
    for (int i = 0; i < 4; i++)
        b[n + 12 + i] = (uint8_t)(say_ip >> (24 - 8 * i));
    if (spoil)
        b[0] ^= 1;
    return (_i16)(n + 16);
}

_i16 sl_Close(_i16 sd)
{
    if (sd == 6) {
        udp_closes++;
        return 0;
    }
    closes++;
    open_sd = -1;
    return 0;
}

static void reset(void)
{
    dns_ok = 1;
    sockets = closes = 0;
    set_method = -1;
    set_domain[0] = 0;
    date_sets = 0;
    connect_n = connect_at = 0;
    sent_n = 0;
    send_limit = 1 << 30;
    send_error = 0;
    recv_n = recv_at = recv_closed = recv_error = 0;
    refuse_opt = -1;
    refuse_date = 0;
}

static void polls(int n)
{
    for (int i = 0; i < n; i++) {
        tcp_stream_poll(1);
        host_rtos_ticks += 10;
    }
}

static void plain(size_t used0)
{
    uint8_t b[64];
    int err;

    reset();
    connect_script[0] = SL_ERROR_BSD_EALREADY;
    connect_script[1] = SL_ERROR_BSD_EALREADY;
    connect_n = 2;
    CHECK_EQ(tcp_stream_open("cms.example.org", 8772, 0, 0), 0);
    CHECK_EQ(tcp_stream_state(0), TCPS_OPENING);
    CHECK_EQ(tcp_stream_open("cms.example.org", 8772, 0, 0), -1);   /* one at a time */
    CHECK_EQ(tcp_stream_write((const uint8_t *)"x", 1), 0);         /* not open yet */
    polls(2);
    CHECK_EQ(tcp_stream_state(0), TCPS_OPENING);
    polls(2);
    CHECK_EQ(tcp_stream_state(&err), TCPS_OPEN);
    CHECK_EQ(err, 0);
    CHECK_EQ(last_proto, SL_IPPROTO_TCP);
    CHECK_EQ(set_method, -1);
    CHECK_EQ(set_nb, 1);
    CHECK_EQ(date_sets, 0);

    /* both ways, in order; a send taken a few bytes at a time */
    send_limit = 3;
    CHECK_EQ(tcp_stream_write((const uint8_t *)"N0CALL\r", 7), 7);
    CHECK_EQ(tcp_stream_unsent(), 7);
    polls(3);
    CHECK_EQ(sent_n, 7);
    CHECK(!memcmp(sent, "N0CALL\r", 7));
    CHECK_EQ(tcp_stream_unsent(), 0);
    send_limit = 0;                     /* the module full: kept */
    CHECK_EQ(tcp_stream_write((const uint8_t *)"ab", 2), 2);
    polls(2);
    CHECK_EQ(tcp_stream_unsent(), 2);
    send_limit = 1 << 30;
    polls(1);
    CHECK_EQ(sent_n, 9);
    /* the send ring full: only what fits taken */
    {
        static uint8_t big[TCP_STREAM_RING + 100];

        send_limit = 0;
        CHECK_EQ(tcp_stream_write(big, sizeof big), TCP_STREAM_RING);
        send_limit = 1 << 30;
        polls(TCP_STREAM_RING / 512 + 1);
        CHECK_EQ(tcp_stream_unsent(), 0);
    }
    memcpy(to_recv, "Callsign :\r", 11);
    recv_n = 11;
    polls(1);
    CHECK_EQ(tcp_stream_read(b, 4), 4);
    CHECK(!memcmp(b, "Call", 4));
    CHECK_EQ(tcp_stream_read(b, sizeof b), 7);
    CHECK(!memcmp(b, "sign :\r", 7));
    /* the server closes: what came is still read */
    memcpy(to_recv + 11, "bye", 3);
    recv_n = 14;
    recv_closed = 1;
    polls(2);
    CHECK_EQ(tcp_stream_state(0), TCPS_CLOSED);
    CHECK_EQ(closes, 1);
    CHECK_EQ(tcp_stream_read(b, sizeof b), 3);
    CHECK_EQ(tcp_stream_write((const uint8_t *)"x", 1), 0);
    tcp_stream_close();
    polls(1);
    CHECK_EQ(tcp_stream_state(0), TCPS_IDLE);
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(closes, 1);
}

static void closed_by_us(size_t used0)
{
    reset();
    CHECK_EQ(tcp_stream_open("cms.example.org", 8772, 0, 0), 0);
    polls(2);
    CHECK_EQ(tcp_stream_state(0), TCPS_OPEN);
    tcp_stream_close();
    CHECK_EQ(host_heap_used, used0);    /* the rings back at once */
    polls(1);
    CHECK_EQ(closes, 1);                /* the socket shut at the Wi-Fi task's turn */
    CHECK_EQ(open_sd, -1);
    polls(3);
    CHECK_EQ(sockets, 1);               /* nothing opened again */
}

static void tls(size_t used0)
{
    int err;

    /* the module could not check the server: closed, nothing sent */
    reset();
    connect_script[0] = SL_ERROR_BSD_EALREADY;
    connect_script[1] = SL_ERROR_BSD_ESECUNKNOWNROOTCA;
    connect_n = 2;
    CHECK_EQ(tcp_stream_open("api.example.org", 443, 1, 1797600000u), 0);
    polls(4);
    CHECK_EQ(tcp_stream_state(&err), TCPS_NOT_VERIFIED);
    CHECK_EQ(err, SL_ERROR_BSD_ESECUNKNOWNROOTCA);
    CHECK_EQ(last_proto, SL_SEC_SOCKET);
    CHECK_EQ(set_method, SL_SO_SEC_METHOD_TLSV1_2);
    CHECK_STR(set_domain, "api.example.org");
    CHECK_EQ(date_sets, 1);
    CHECK_EQ(set_date.tm_year, 2026);
    CHECK_EQ(set_date.tm_mon, 12);
    CHECK_EQ(set_date.tm_day, 18);           /* 1797600000: 2026-12-18 13:20:00 UTC */
    CHECK_EQ(set_date.tm_hour, 13);
    CHECK_EQ(set_date.tm_min, 20);
    CHECK_EQ(tcp_stream_write((const uint8_t *)"key=secret", 10), 0);
    polls(2);
    CHECK_EQ(sent_n, 0);
    CHECK_EQ(closes, 1);
    tcp_stream_close();
    CHECK_EQ(host_heap_used, used0);

    /* a date error, no CA file, no verify: the same */
    for (int k = 0; k < 12; k++) {
        int timed = k >= 6;             /* no time: stopped before it connects; a time: the module's own word */
        static const int codes[] = { SL_ERROR_BSD_ESECDATEERROR, SL_ERROR_BSD_ESECSNOVERIFY, SL_ERROR_BSD_ESECNOCAFILE,
                                     SL_ERROR_BSD_ESEC_ASN_BEFORE_DATE_E, SL_ERROR_BSD_ESEC_ASN_AFTER_DATE_E,
                                     SL_ERROR_BSD_ESEC_ASN_NO_SIGNER_E };

        reset();
        connect_script[0] = codes[k % 6];
        connect_n = 1;
        CHECK_EQ(tcp_stream_open("api.example.org", 443, 1, timed ? 1798720000u : 0), 0);
        polls(3);
        CHECK_EQ(tcp_stream_state(0), TCPS_NOT_VERIFIED);
        CHECK_EQ(date_sets, timed);     /* no time known: the clock not set */
        CHECK_EQ(connect_at, timed);
        CHECK_EQ(sent_n, 0);
        tcp_stream_close();
    }
    /* a check the module will not make is not made: no link at all, and the
     * reason. WEATHER's mode, which says that it is not checked, goes on */
    for (int k = 0; k < 5; k++) {
        for (int un = 0; un < 2; un++) {
            reset();
            if (k == 0)
                refuse_opt = SL_SO_SECMETHOD;
            if (k == 1)
                refuse_opt = SL_SO_SECURE_DOMAIN_NAME_VERIFICATION;
            if (k == 2)
                refuse_date = 1;
            if (k == 4) {               /* connected, and no word on the server */
                connect_script[0] = SL_ERROR_BSD_EALREADY;
                connect_script[1] = SL_ERROR_BSD_EISCONN;
                connect_n = 2;
            }
            CHECK_EQ(tcp_stream_open("api.example.org", 443, un ? TCP_STREAM_TLS_UNCHECKED : TCP_STREAM_TLS,
                                     k == 3 ? 0 : 1797600000u), 0);
            polls(4);
            CHECK_EQ(tcp_stream_state(&err), un ? TCPS_OPEN : TCPS_NOT_VERIFIED);
            CHECK_EQ(tcp_stream_checked(), un && k != 4);
            tcp_stream_write((const uint8_t *)"key=secret", 10);
            polls(2);
            CHECK_EQ(sent_n, un ? 10 : 0);
            if (!un) {
                CHECK_EQ(err, k == 3 ? 0 : k == 4 ? SL_ERROR_BSD_EISCONN : SL_ERROR_BSD_EINVAL);
                CHECK_EQ(connect_at, k == 4 ? 2 : 0);
                CHECK_EQ(open_sd, -1);
            }
            tcp_stream_close();
            polls(1);
            CHECK_EQ(host_heap_used, used0);
        }
    }
    /* checked: open */
    reset();
    CHECK_EQ(tcp_stream_open("api.example.org", 443, 1, 1797600000u), 0);
    polls(2);
    CHECK_EQ(tcp_stream_state(0), TCPS_OPEN);
    CHECK_EQ(tcp_stream_checked(), 1);
    CHECK_EQ(tcp_stream_write((const uint8_t *)"POST", 4), 4);
    polls(1);
    CHECK_EQ(sent_n, 4);
    tcp_stream_close();
    polls(1);
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(tcp_stream_checked(), 0);  /* closed */
    CHECK(sizeof(struct rings) >= 8192 && given > 5);
    CHECK_EQ(dirty_, 0);                /* a login that went over it (LOG SEND's) is not in the heap after it */

    /* Bruce 2026-12-23 (issue #108): the WEATHER page's mode keeps a
     * link the module made with no root given (-453), marked unchecked */
    reset();
    connect_script[0] = SL_ERROR_BSD_EALREADY;
    connect_script[1] = SL_ERROR_BSD_ESECSNOVERIFY;
    connect_n = 2;
    CHECK_EQ(tcp_stream_open("api.example.org", 443, TCP_STREAM_TLS_UNCHECKED, 1797600000u), 0);
    polls(4);
    CHECK_EQ(tcp_stream_state(0), TCPS_OPEN);
    CHECK_EQ(tcp_stream_checked(), 0);
    CHECK_EQ(last_proto, SL_SEC_SOCKET);
    CHECK_EQ(set_method, SL_SO_SEC_METHOD_TLSV1_2);
    CHECK_STR(set_domain, "api.example.org");
    CHECK_EQ(tcp_stream_write((const uint8_t *)"GET ", 4), 4);
    polls(1);
    CHECK_EQ(sent_n, 4);
    tcp_stream_close();
    polls(1);
    CHECK_EQ(host_heap_used, used0);
    /* ... but nothing else: a known-bad answer is still refused */
    for (int k = 0; k < 4; k++) {
        static const int codes[] = { SL_ERROR_BSD_ESECDATEERROR, SL_ERROR_BSD_ESECUNKNOWNROOTCA,
                                     SL_ERROR_BSD_ESECNOCAFILE, SL_ERROR_BSD_ESECBADCAFILE };

        reset();
        connect_script[0] = codes[k];
        connect_n = 1;
        CHECK_EQ(tcp_stream_open("api.example.org", 443, TCP_STREAM_TLS_UNCHECKED, 0), 0);
        polls(3);
        CHECK_EQ(tcp_stream_state(0), TCPS_NOT_VERIFIED);
        CHECK_EQ(tcp_stream_checked(), 0);
        CHECK_EQ(sent_n, 0);
        tcp_stream_close();
    }
    /* plain TCP is never "checked"; an unknown mode is refused */
    reset();
    CHECK_EQ(tcp_stream_open("cms.example.org", 8772, TCP_STREAM_PLAIN, 0), 0);
    polls(2);
    CHECK_EQ(tcp_stream_state(0), TCPS_OPEN);
    CHECK_EQ(tcp_stream_checked(), 0);
    tcp_stream_close();
    polls(1);
    CHECK_EQ(tcp_stream_open("api.example.org", 443, 3, 0), -1);
    CHECK_EQ(tcp_stream_open("api.example.org", 443, -1, 0), -1);
    CHECK_EQ(host_heap_used, used0);
}

static void failures(size_t used0)
{
    reset();
    CHECK_EQ(tcp_stream_open("cms.example.org", 8772, 0, 0), 0);
    tcp_stream_poll(0);
    CHECK_EQ(tcp_stream_state(0), TCPS_NO_NET);
    tcp_stream_close();

    reset();
    dns_ok = 0;
    CHECK_EQ(tcp_stream_open("nowhere.example", 8772, 0, 0), 0);
    looked = 0;
    polls(1);
    CHECK_EQ(tcp_stream_state(0), TCPS_OPENING);        /* not yet given up */
    polls(50);
    CHECK_EQ(looked, 1);
    polls(170);
    CHECK_EQ(looked, 3);                                /* a second apart */
    CHECK_EQ(tcp_stream_state(0), TCPS_NO_HOST);
    CHECK_EQ(sockets, 0);
    tcp_stream_close();

    reset();                                            /* the second lookup gives it */
    dns_ok = 0;
    CHECK_EQ(tcp_stream_open("cms.example.org", 8772, 0, 0), 0);
    polls(1);
    dns_ok = 1;
    polls(110);
    CHECK_EQ(sockets, 1);
    CHECK_EQ(tcp_stream_state(0), TCPS_OPEN);
    tcp_stream_close();
    polls(1);

    reset();
    connect_script[0] = SL_ERROR_BSD_ECONNREFUSED;
    connect_n = 1;
    CHECK_EQ(tcp_stream_open("cms.example.org", 8772, 0, 0), 0);
    polls(2);
    CHECK_EQ(tcp_stream_state(0), TCPS_REFUSED);
    tcp_stream_close();

    reset();
    for (int i = 0; i < 8; i++)
        connect_script[i] = SL_ERROR_BSD_EALREADY;
    connect_n = 8;
    CHECK_EQ(tcp_stream_open("cms.example.org", 8772, 0, 0), 0);
    polls(2);
    host_rtos_ticks += TCP_STREAM_CONNECT_MS + 1;
    polls(1);
    CHECK_EQ(tcp_stream_state(0), TCPS_TIMEOUT);
    tcp_stream_close();

    /* the connection breaks */
    reset();
    CHECK_EQ(tcp_stream_open("cms.example.org", 8772, 0, 0), 0);
    polls(2);
    recv_error = SL_ERROR_BSD_ECONNREFUSED;
    polls(1);
    CHECK_EQ(tcp_stream_state(0), TCPS_BROKEN);
    tcp_stream_close();

    /* the module stops */
    reset();
    CHECK_EQ(tcp_stream_open("cms.example.org", 8772, 0, 0), 0);
    polls(2);
    tcp_stream_lost();
    CHECK_EQ(tcp_stream_state(0), TCPS_BROKEN);
    tcp_stream_close();
    polls(1);
    CHECK_EQ(host_heap_used, used0);

    /* no heap: refused, nothing held */
    host_heap_largest = 100;
    CHECK_EQ(tcp_stream_open("cms.example.org", 8772, 0, 0), -1);
    CHECK_EQ(tcp_stream_state(0), TCPS_NO_MEM);
    CHECK_EQ(host_heap_full, 0);
    host_heap_largest = (size_t)-1;
    CHECK_EQ(host_heap_used, used0);
    /* bad arguments */
    CHECK_EQ(tcp_stream_open("", 8772, 0, 0), -1);
    CHECK_EQ(tcp_stream_open("cms.example.org", 0, 0, 0), -1);
    CHECK_EQ(tcp_stream_open(0, 1, 0, 0), -1);
    /* and it opens again after all that */
    reset();
    CHECK_EQ(tcp_stream_open("cms.example.org", 8772, 0, 0), 0);
    polls(2);
    CHECK_EQ(tcp_stream_state(0), TCPS_OPEN);
    tcp_stream_close();
    polls(1);
    CHECK_EQ(host_heap_used, used0);
}

/* an address in numbers needs no DNS server; anything else is a name */
static void test_numeric(void)
{
    static const char *const names[] = { "1.2.3", "1.2.3.4.5", "1.2.3.256", "1.2.3.4x", "1..3.4", "1.2.3.", ".1.2.3",
                                         "1.2.3.0004", "0.0.0.0", "a.b.c.d", "1.2.3.4:80", "" };
    _u32 ip = 0;

    CHECK(numeric("192.168.1.50", &ip) && ip == 0xC0A80132);
    CHECK(numeric("255.255.255.255", &ip) && ip == 0xFFFFFFFF);
    CHECK(numeric("10.0.0.1", &ip) && ip == 0x0A000001);
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++)
        CHECK(!numeric(names[i], &ip));
}

/* shackbox.app's four addresses: the next one after a connect that failed */
static void other_address(void)
{
    unsigned seen = 0;
    _u32 good;

    reset();
    dns_ip = 0xB9C76E99;                                /* 185.199.110.153 */
    for (int i = 0; i < 4; i++) {
        connect_at = 0;
        connect_script[0] = SL_ERROR_BSD_ECONNREFUSED;
        connect_n = 1;
        CHECK_EQ(tcp_stream_open("shackbox.app", 443, 0, 0), 0);
        polls(2);
        CHECK_EQ(tcp_stream_state(0), TCPS_REFUSED);
        CHECK_EQ(went_to & 0xFFFFFCFF, 0xB9C76C99);
        CHECK_EQ(tcp_stream_address(), went_to);        /* for the page: where it failed */
        seen |= 1u << (went_to >> 8 & 3);
        tcp_stream_close();
        polls(1);
    }
    CHECK(host_text_has("shackbox.app: no connection at 185.199.110.153"));
    CHECK_EQ(seen, 15);                                 /* each of the four, once */
    connect_n = 0;
    CHECK_EQ(tcp_stream_open("shackbox.app", 443, 0, 0), 0);
    polls(2);
    CHECK_EQ(tcp_stream_state(0), TCPS_OPEN);
    good = went_to;
    tcp_stream_close();
    polls(1);
    CHECK_EQ(tcp_stream_open("shackbox.app", 443, 0, 0), 0);    /* it stays with the one that answers */
    polls(2);
    CHECK_EQ(went_to, good);
    tcp_stream_close();
    polls(1);
    for (unsigned n = 0; n < 5; n++) {                  /* nobody else's address is changed */
        CHECK_EQ(next_address(0x0A000001, n), 0x0A000001);
        CHECK_EQ(next_address(0xB9C76C98, n), 0xB9C76C98);
        CHECK_EQ(next_address(0xB9C77099, n), 0xB9C77099);
    }
    dns_ip = 0x0A000001;
}

/* The network's name server fails (#297): shackbox.app's address, and no other
 * host's, is asked for at a public one, then at another; for a while it is
 * kept; the name that TLS checks stays the same */
static void second_start(int first, int next)
{
    tcp_stream_poll(0);                                 /* a network lost: what was found is forgotten */
    reset();
    dns_ok = 0;
    hop = 0;
    looked = asks = binds = udp_opens = udp_closes = say_n = ask_busy = ask_error = no_udp = spoil = 0;
    say_ok[0] = first;
    say_ok[1] = next;
    say_from[0] = 0x01010101;
    say_port = 53;
    say_ip = 0xB9C76C99;
    went_to = 0;
}

static enum tcp_stream_state second_open(const char *h, int n)
{
    CHECK_EQ(tcp_stream_open(h, 443, TCP_STREAM_TLS_UNCHECKED, 1797600000u), 0);
    polls(n);
    return tcp_stream_state(0);
}

static void second_end(void)
{
    tcp_stream_close();
    polls(1);
    CHECK_EQ(udp_closes, udp_opens);                    /* no socket left behind */
}

static void second_way(size_t used0)
{
    int err;

    second_start(1, 1);
    CHECK_EQ(second_open("shackbox.app", 190), TCPS_OPENING);
    CHECK_EQ(asks, 0);                                  /* the network's own first, as ever */
    polls(30);
    CHECK_EQ(tcp_stream_state(0), TCPS_OPEN);
    CHECK_EQ(looked, 3);
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked[0], 0x01010101);
    CHECK_EQ(asked_port, 53);
    CHECK_EQ(binds, 1);
    CHECK_EQ(question_n, 30);
    CHECK(!memcmp(question + 12, "\10shackbox\3app\0\0\1\0\1", 18));
    CHECK_EQ(went_to, 0xB9C76C99);
    CHECK_STR(set_domain, "shackbox.app");              /* the name asked of the server and checked */
    CHECK_EQ(last_proto, SL_SEC_SOCKET);
    second_end();
    CHECK_EQ(second_open("shackbox.app", 3), TCPS_OPEN);        /* the next file: the address kept */
    CHECK_EQ(looked, 3);
    CHECK_EQ(asks, 1);
    second_end();
    host_rtos_ticks += 11 * 60 * 1000;                  /* not for ever: the network's own again */
    dns_ok = 1;
    CHECK_EQ(second_open("shackbox.app", 3), TCPS_OPEN);
    CHECK_EQ(looked, 4);
    CHECK_EQ(asks, 1);
    second_end();

    second_start(1, 1);                                 /* an address that does not connect: one of the four is kept */
    connect_script[0] = SL_ERROR_BSD_ECONNREFUSED;
    connect_n = 1;
    CHECK_EQ(second_open("shackbox.app", 220), TCPS_REFUSED);
    second_end();
    CHECK_EQ(second_open("shackbox.app", 3), TCPS_OPEN);
    CHECK_EQ(asks, 1);
    CHECK_EQ(went_to, 0xB9C76D99);                      /* ... and the next of them tried */
    second_end();
    second_start(1, 1);                                 /* any other: looked up again */
    say_ip = 0x05060708;
    connect_script[0] = SL_ERROR_BSD_ECONNREFUSED;
    connect_n = 1;
    CHECK_EQ(second_open("shackbox.app", 220), TCPS_REFUSED);
    CHECK_EQ(went_to, 0x05060708);
    second_end();
    dns_ok = 1;
    CHECK_EQ(second_open("shackbox.app", 3), TCPS_OPEN);
    CHECK_EQ(looked, 4);
    CHECK_EQ(asks, 1);
    CHECK_EQ(went_to, 0x0A000001);
    second_end();

    second_start(0, 1);                                 /* the first is silent: the other after 3 s */
    CHECK_EQ(second_open("shackbox.app", 490), TCPS_OPENING);
    CHECK_EQ(asks, 1);
    polls(50);
    CHECK_EQ(tcp_stream_state(0), TCPS_OPEN);
    CHECK_EQ(asks, 2);
    CHECK_EQ(asked[1], 0x08080808);
    second_end();

    second_start(2, 1);                                 /* ... it has no such name: at once */
    CHECK_EQ(second_open("shackbox.app", 220), TCPS_OPEN);
    CHECK_EQ(asks, 2);
    second_end();

    second_start(0, 0);                                 /* neither: the same failure as before, within 6 s more */
    CHECK_EQ(second_open("shackbox.app", 820), TCPS_NO_HOST);
    tcp_stream_state(&err);
    CHECK_EQ(err, -1);                                  /* the network's own code */
    CHECK_EQ(asks, 2);
    CHECK_EQ(sockets, 0);
    second_end();

    second_start(1, 1);                                 /* nobody else's name is asked there */
    CHECK_EQ(second_open("api.example.org", 820), TCPS_NO_HOST);
    second_end();
    CHECK_EQ(second_open("www.shackbox.app", 820), TCPS_NO_HOST);
    second_end();
    CHECK_EQ(asks, 0);
    CHECK_EQ(udp_opens, 0);

    for (int k = 0; k < 4; k++) {                       /* not from that server, port or question, or no address: not taken */
        second_start(1, 0);
        if (k == 0)
            say_from[0] = 0x01000001;
        if (k == 1)
            say_port = 5353;
        if (k == 2)
            spoil = 1;
        if (k == 3)
            say_ip = 0xC0A80101;
        CHECK_EQ(second_open("shackbox.app", 820), TCPS_NO_HOST);
        CHECK_EQ(say_n, 1);
        CHECK_EQ(went_to, 0);
        second_end();
    }

    second_start(1, 1);                                 /* the module busy for a moment; no socket; a send that fails */
    ask_busy = 5;
    CHECK_EQ(second_open("shackbox.app", 225), TCPS_OPEN);
    second_end();
    second_start(1, 1);
    no_udp = 1;
    CHECK_EQ(second_open("shackbox.app", 220), TCPS_NO_HOST);
    second_end();
    second_start(1, 1);
    ask_error = SL_ERROR_BSD_ENETUNREACH;
    CHECK_EQ(second_open("shackbox.app", 220), TCPS_NO_HOST);
    second_end();

    second_start(0, 0);                                 /* closed, or the network or the module gone, while asked */
    CHECK_EQ(second_open("shackbox.app", 250), TCPS_OPENING);
    CHECK_EQ(asks, 1);
    second_end();
    CHECK_EQ(tcp_stream_state(0), TCPS_IDLE);
    second_start(0, 0);
    CHECK_EQ(second_open("shackbox.app", 250), TCPS_OPENING);
    tcp_stream_poll(0);
    CHECK_EQ(tcp_stream_state(0), TCPS_NO_NET);
    second_end();
    second_start(0, 0);
    CHECK_EQ(second_open("shackbox.app", 250), TCPS_OPENING);
    tcp_stream_lost();
    udp_closes++;                                       /* the module's sockets went with it */
    CHECK_EQ(tcp_stream_state(0), TCPS_BROKEN);
    second_end();

    second_start(1, 1);                                 /* a lookup that takes 12 s is not done three times, */
    look_ticks = 12000;
    CHECK_EQ(second_open("shackbox.app", 5), TCPS_OPEN);
    CHECK_EQ(looked, 1);
    second_end();
    second_start(1, 1);                                 /* ... and one that outlasts who asked helps the next try */
    look_ticks = 40000;
    CHECK_EQ(tcp_stream_open("shackbox.app", 443, TCP_STREAM_TLS_UNCHECKED, 0), 0);
    tcp_stream_poll(1);
    tcp_stream_close();
    polls(2);
    CHECK_EQ(second_open("shackbox.app", 5), TCPS_OPEN);
    CHECK_EQ(looked, 1);
    second_end();
    look_ticks = 0;
    dns_ok = 1;
    CHECK_EQ(host_heap_used, used0);
}

int main(void)
{
    test_numeric();
    size_t used0 = host_heap_used;

    host_text_clear();
    plain(used0);
    closed_by_us(used0);
    tls(used0);
    failures(used0);
    CHECK(!host_text_has("key=secret"));
    CHECK(!host_text_has("N0CALL"));
    host_text_clear();                                  /* the text kept is full by now */
    other_address();
    host_text_clear();
    second_way(used0);
    CHECK(!host_text_has("key=secret"));
    CHECK(!host_text_has("N0CALL"));
    return check_done("test_tcp_stream");
}
