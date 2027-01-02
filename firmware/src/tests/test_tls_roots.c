/* The shipped root certificates and a TLS connection together: the real
 * wifi/tcp_stream.c on the real wifi/wifi_roots.c, with the Wi-Fi module's
 * host driver stood in for (issue #108). Every call to the module is written
 * down in order. With SET > WLAN Set > Root certificates OFF, or for a host
 * with no root of ours, or for a link that may stay unchecked, that record is
 * exactly what it was before the roots; ON, a link that must be checked names
 * its host's CA file and nothing else changes: the name is still checked, the
 * date, and the module's own list of known roots, and any of the three says
 * no: nothing is sent. No call that switches a check off is ever made. No
 * network: the module is a few lines here. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../wifi/tcp_stream.c"
#undef LOG_TAG
#include "launch.h"
static uint8_t kept[LAUNCH_KEPT_SIZE];
#define WIFI_ROOTS_KEPT kept
#include "../wifi/wifi_roots.c"

void settings_read(size_t off, void *dst, size_t n) { memset(dst, 0, n); }      /* (the row is wifi_roots_poll's @want here) */

void nwp_wake(void) {}
_u16 sl_Htons(_u16 v) { return (_u16)(v >> 8 | v << 8); }
_u32 sl_Htonl(_u32 v) { return v >> 24 | (v >> 8 & 0xFF00) | (v << 8 & 0xFF0000) | v << 24; }

/* ------------------------------------------------------------ the module */

static char calls[4000];                /* what it was asked, in order */
static int calls_n, connect_says, name_says, file_says, sent_n, weaker, opened;
static struct { char name[40]; uint8_t data[1500]; int len; } file[8];
static int w_at = -1, w_len, write_says, fs_calls, fs_writes;
static uint8_t w_data[1500];

static void note(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void note(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    calls_n += vsnprintf(calls + calls_n, sizeof calls - (size_t)calls_n, fmt, ap);
    va_end(ap);
}

_i16 sl_NetAppDnsGetHostByName(_i8 *name, const _u16 len, _u32 *ip, const _u8 family)
{
    note("dns %.*s/%d;", len, (const char *)name, family == SL_AF_INET);
    *ip = 0x0A000001;
    return 0;
}

_i16 sl_Socket(_i16 domain, _i16 type, _i16 proto)
{
    note("socket %d %d %d;", domain, type, proto);
    opened++;
    return 5;
}

_i16 sl_SetSockOpt(_i16 s, _i16 level, _i16 name, const void *val, SlSocklen_t len)
{
    note("opt %d %d %d len %d", s, level, name, (int)len);
    if (level == SL_SOL_SOCKET && (name == SL_SO_SECURE_FILES_CA_FILE_NAME || name == SL_SO_SECURE_DOMAIN_NAME_VERIFICATION))
        note(" %.*s", (int)len, (const char *)val);
    else
        for (int i = 0; i < (int)len; i++)
            note(" %02x", ((const uint8_t *)val)[i]);
    note(";");
    if (name == SL_SO_SECURE_DISABLE_CERTIFICATE_STORE || name == SL_SO_SECURE_MASK)
        weaker++;
    return (_i16)(name == SL_SO_SECURE_DOMAIN_NAME_VERIFICATION ? name_says : name == SL_SO_SECURE_FILES_CA_FILE_NAME ? file_says : 0);
}

_i16 sl_DeviceSet(const _u8 id, const _u8 opt, const _u16 len, const _u8 *v)
{
    note("device %d %d", id, opt);
    for (int i = 0; i < len; i++)
        note(" %02x", v[i]);
    note(";");
    return 0;
}

/* the second way to a name (test_tcp_stream.c): never gone here, the name is always found */
_i16 sl_Bind(_i16 s, const SlSockAddr_t *a, _i16 len) { (void)a, (void)len; note("bind %d;", s); return 0; }
_i16 sl_SendTo(_i16 s, const void *b, _i16 n, _i16 f, const SlSockAddr_t *to, SlSocklen_t tn)
{
    (void)b, (void)f, (void)to, (void)tn;
    note("sendto %d;", s);
    return n;
}
_i16 sl_RecvFrom(_i16 s, void *b, _i16 n, _i16 f, SlSockAddr_t *from, SlSocklen_t *fn)
{
    (void)b, (void)n, (void)f, (void)from, (void)fn;
    note("recvfrom %d;", s);
    return SL_ERROR_BSD_EAGAIN;
}

_i16 sl_Connect(_i16 s, const SlSockAddr_t *a, _i16 len)
{
    note("connect %d", s);
    for (int i = 0; i < len; i++)
        note(" %02x", ((const uint8_t *)a)[i]);
    note(";");
    return (_i16)connect_says;
}

_i16 sl_Send(_i16 s, const void *buf, _i16 len, _i16 flags)
{
    (void)s, (void)buf, (void)flags;
    sent_n += len;
    return len;
}
_i16 sl_Recv(_i16 s, void *buf, _i16 len, _i16 flags)
{
    (void)s, (void)buf, (void)len, (void)flags;
    return SL_ERROR_BSD_EAGAIN;
}
_i16 sl_Close(_i16 s)
{
    note("close %d;", s);
    return 0;
}

/* its files */
static int at(const char *name)
{
    for (int i = 0; i < 8; i++)
        if (file[i].name[0] && !strcmp(file[i].name, name))
            return i;
    return -1;
}
_i32 sl_FsOpen(const _u8 *name, const _u32 mode, _u32 *token)
{
    int i = at((const char *)name);

    (void)token;
    fs_calls++;
    if (mode == SL_FS_READ)
        return i < 0 ? SL_ERROR_FS_FILE_NOT_EXISTS : 100 + i;
    CHECK(mode & SL_FS_CREATE_FAILSAFE);        /* a cut leaves the old one, or none */
    CHECK(!(mode & SL_FS_CREATE_SECURE));
    if (i < 0)
        for (i = 0; file[i].name[0]; i++)
            ;
    strcpy(file[i].name, (const char *)name);
    w_at = i;
    w_len = 0;
    return 200 + i;
}
_i32 sl_FsWrite(const _i32 h, _u32 off, _u8 *d, _u32 n)
{
    (void)h;
    fs_calls++;
    fs_writes++;
    if (write_says)
        return write_says;
    memcpy(w_data + off, d, n);
    w_len = (int)(off + n);
    return (_i32)n;
}
_i16 sl_FsClose(const _i32 h, const _u8 *cert, const _u8 *sig, const _u32 sig_len)
{
    (void)cert;
    fs_calls++;
    if (h < 200)
        return 0;
    if (sig_len == 1 && sig[0] == 'A') {
        if (!file[w_at].len)
            file[w_at].name[0] = 0;
        return 0;
    }
    memcpy(file[w_at].data, w_data, (unsigned)w_len);
    file[w_at].len = w_len;
    return 0;
}
_i32 sl_FsRead(const _i32 h, _u32 off, _u8 *d, _u32 n)
{
    int left = file[h - 100].len - (int)off;

    fs_calls++;
    if (left <= 0)
        return 0;
    if (left < (int)n)
        n = (_u32)left;
    memcpy(d, file[h - 100].data + off, n);
    return (_i32)n;
}

/* ------------------------------------------------------------- the tests */

#define LOTW "lotw.arrl.org"
#define G2   "shackbox_go_daddy_root_g2.der"
#define UTC  1798308000u                /* 2026-12-26 18:00 UTC */

/* a connection to @host: how it ends, *@err the module's code; what the
 * module was asked is in @calls */
static int link_to(const char *host_, int secure_, int *err)
{
    int s;

    calls_n = sent_n = opened = 0;
    calls[0] = 0;
    CHECK_EQ(tcp_stream_open(host_, 443, secure_, UTC), 0);
    for (int i = 0; i < 3; i++)
        tcp_stream_poll(1);
    s = tcp_stream_state(err);
    tcp_stream_write((const uint8_t *)"secret", 6);
    tcp_stream_poll(1);
    tcp_stream_close();
    tcp_stream_poll(1);
    CHECK_EQ(sent_n, s == TCPS_OPEN ? 6 : 0);
    return s;
}

/* what the module is asked for an open at UTC, as it was before there were
 * roots (taken down from b489c769's tcp_stream.c) */
#define BEFORE(host_, len_) \
    "dns " host_ "/1;" \
    "device 1 11 00 00 00 00 00 00 00 00 12 00 00 00 1a 00 00 00 0c 00 00 00 ea 07 00 00" \
    " 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00;" \
    "socket 2 1 100;" \
    "opt 5 1 25 len 1 03;" \
    "opt 5 1 42 len " len_ " " host_ ";"
#define AFTER \
    "opt 5 1 24 len 4 01 00 00 00;" \
    "connect 5 02 00 01 bb 0a 00 00 01 00 00 00 00 00 00 00 00;"
#define CA "opt 5 1 32 len 29 " G2 ";"

static void off_is_as_before(void)
{
    int err;

    for (int i = 0; i < 3; i++)
        wifi_roots_poll(0);
    CHECK_EQ(fs_calls, 0);              /* not one call to its storage */
    connect_says = 0;
    for (int k = 0; k < 2; k++) {
        CHECK_EQ(link_to(LOTW, k ? TCP_STREAM_TLS_UNCHECKED : TCP_STREAM_TLS, &err), TCPS_OPEN);
        CHECK_STR(calls, BEFORE(LOTW, "13") AFTER "close 5;");
    }
    connect_says = SL_ERROR_BSD_ESECSNOVERIFY;
    CHECK_EQ(link_to(LOTW, TCP_STREAM_TLS, &err), TCPS_NOT_VERIFIED);
    CHECK_EQ(err, -453);
    CHECK_STR(calls, BEFORE(LOTW, "13") AFTER "close 5;");
    CHECK(!tcp_stream_ca());
    CHECK_EQ(fs_calls, 0);
}

static void on_names_the_root(void)
{
    struct wifi_roots_status s;
    int err;

    connect_says = 0;
    wifi_roots_poll(1);                 /* the row turned ON */
    wifi_roots_status(&s);
    CHECK_EQ(s.result, WIFI_ROOTS_OK);
    CHECK(s.all == 6 && s.present == 6 && s.err == 0);
    CHECK(at(G2) >= 0 && file[at(G2)].len == 969);
    err = fs_calls;
    wifi_roots_poll(1);                 /* once: not at every turn */
    CHECK_EQ(fs_calls, err);
    CHECK_EQ(link_to(LOTW, TCP_STREAM_TLS, &err), TCPS_OPEN);
    CHECK_STR(calls, BEFORE(LOTW, "13") CA AFTER "close 5;");
    CHECK_STR(tcp_stream_ca(), G2);
    /* a host not in our list (the owner's Wavelog): Let's Encrypt's root, the
     * name checked as ever; signed by anybody else, it is refused */
    CHECK_EQ(link_to("nowhere.example", TCP_STREAM_TLS, &err), TCPS_OPEN);
    CHECK_STR(calls, BEFORE("nowhere.example", "15") "opt 5 1 32 len 25 " WIFI_ROOTS_ANY_HOST ";" AFTER "close 5;");
    CHECK_STR(tcp_stream_ca(), WIFI_ROOTS_ANY_HOST);
    connect_says = SL_ERROR_BSD_ESECSNOVERIFY;
    CHECK(link_to("nowhere.example", TCP_STREAM_TLS, &err) != TCPS_OPEN);
    CHECK_EQ(err, SL_ERROR_BSD_ESECSNOVERIFY);
    /* WEATHER and the online update, ON too: as before, kept unchecked as they are */
    connect_says = SL_ERROR_BSD_ESECSNOVERIFY;
    CHECK_EQ(link_to("api.weather.gov", TCP_STREAM_TLS_UNCHECKED, &err), TCPS_OPEN);
    CHECK_STR(calls, BEFORE("api.weather.gov", "15") AFTER "close 5;");
    CHECK(!tcp_stream_ca());
}

/* every no of the module's, with our file named: closed, nothing sent */
static void a_no_is_a_no(void)
{
    static const struct { int code; enum tcp_stream_cert why; } no[] = {
        { SL_ERROR_BSD_ESECSNOVERIFY, TCPS_CERT_NO_ROOT }, { SL_ERROR_BSD_ESECNOCAFILE, TCPS_CERT_FILE },
        { SL_ERROR_BSD_ESECBADCAFILE, TCPS_CERT_FILE }, { SL_ERROR_BSD_ESECUNKNOWNROOTCA, TCPS_CERT_LIST },
        { SL_ERROR_BSD_ESEC_ASN_NO_SIGNER_E, TCPS_CERT_SIGNER }, { SL_ERROR_BSD_ESEC_ASN_SIG_CONFIRM_E, TCPS_CERT_SIGNER },
        { SL_ERROR_BSD_ESECDATEERROR, TCPS_CERT_DATE }, { SL_ERROR_BSD_ESEC_ASN_BEFORE_DATE_E, TCPS_CERT_DATE },
        { SL_ERROR_BSD_ESEC_ASN_AFTER_DATE_E, TCPS_CERT_DATE }, { SL_ERROR_BSD_ESEC_DOMAIN_NAME_MISMATCH, TCPS_CERT_NAME },
        { SL_ERROR_BSD_ESECWRONGPEERCERT, TCPS_CERT_NAME }, { SL_ERROR_BSD_ESECCERTIFICATEREVOKED, TCPS_CERT_REVOKED },
        { SL_ERROR_BSD_ESEC_HANDSHAKE_FAILURE, TCPS_CERT_OTHER }, { SL_ERROR_BSD_ESECHANDSHAKETIMEDOUT, TCPS_CERT_OTHER },
        { SL_ERROR_BSD_ESEC_VERIFY_CERT_ERROR, TCPS_CERT_OTHER },
    };
    int err, s;

    for (unsigned i = 0; i < sizeof no / sizeof no[0]; i++) {
        host_text_clear();
        connect_says = no[i].code;
        s = link_to(LOTW, TCP_STREAM_TLS, &err);
        CHECK(s == TCPS_NOT_VERIFIED || s == TCPS_REFUSED);
        CHECK_EQ(err, no[i].code);
        CHECK_EQ(tcp_stream_cert(err), no[i].why);
        CHECK_STR(calls, BEFORE(LOTW, "13") CA AFTER "close 5;");       /* once: not again some other way */
        CHECK(host_text_has(tcp_stream_cert_say(err)) && host_text_has(G2));
        CHECK_EQ(opened, 1);
    }
    CHECK_EQ(tcp_stream_cert(0), TCPS_CERT_NONE);
    CHECK_EQ(tcp_stream_cert(SL_ERROR_BSD_ECONNREFUSED), TCPS_CERT_NONE);
    /* the module will not check the name: not even connected */
    connect_says = 0;
    name_says = SL_ERROR_BSD_EINVAL;
    CHECK_EQ(link_to(LOTW, TCP_STREAM_TLS, &err), TCPS_NOT_VERIFIED);
    CHECK_EQ(err, SL_ERROR_BSD_EINVAL);
    CHECK(!strstr(calls, "connect"));
    name_says = 0;
    /* it will not take the file's name: no link either */
    file_says = SL_ERROR_BSD_EINVAL;
    CHECK_EQ(link_to(LOTW, TCP_STREAM_TLS, &err), TCPS_NOT_VERIFIED);
    CHECK_EQ(err, SL_ERROR_BSD_EINVAL);
    CHECK(!strstr(calls, "connect"));
    CHECK(!tcp_stream_ca());
    file_says = 0;
}

static void storage(void)
{
    struct wifi_roots_status s;
    int err, was = fs_writes;

    /* the module stopped and started: read again, not written again */
    wifi_roots_lost();
    wifi_roots_status(&s);
    CHECK(s.result == WIFI_ROOTS_WAITING && s.present == 0);
    CHECK(wifi_roots_ca_for_host(LOTW) == 0);
    wifi_roots_poll(1);
    CHECK_EQ(fs_writes, was);
    CHECK_STR(wifi_roots_ca_for_host(LOTW), G2);
    /* OFF again: the files stay, nobody names them */
    connect_says = 0;
    err = fs_calls;
    wifi_roots_poll(0);
    wifi_roots_poll(0);
    CHECK_EQ(fs_calls, err);
    CHECK(at(G2) >= 0);
    CHECK_EQ(link_to(LOTW, TCP_STREAM_TLS, &err), TCPS_OPEN);
    CHECK_STR(calls, BEFORE(LOTW, "13") AFTER "close 5;");
    wifi_roots_lost();
    wifi_roots_status(&s);
    CHECK_EQ(s.result, WIFI_ROOTS_DISABLED);
    /* a module that takes no file: said with its code, tried once, no file named */
    memset(file, 0, sizeof file);
    write_says = SL_ERROR_FS_NOT_ENOUGH_STORAGE_SPACE;
    was = fs_writes;
    for (int i = 0; i < 5; i++)
        wifi_roots_poll(1);
    CHECK_EQ(fs_writes - was, 6);
    wifi_roots_status(&s);
    CHECK(s.result == WIFI_ROOTS_MODULE_ERR && s.present == 0 && s.err == SL_ERROR_FS_NOT_ENOUGH_STORAGE_SPACE);
    connect_says = SL_ERROR_BSD_ESECSNOVERIFY;
    CHECK_EQ(link_to(LOTW, TCP_STREAM_TLS, &err), TCPS_NOT_VERIFIED);
    CHECK_STR(calls, BEFORE(LOTW, "13") AFTER "close 5;");
    write_says = 0;
    /* the row OFF and ON again: once more */
    wifi_roots_poll(0);
    wifi_roots_poll(1);
    wifi_roots_status(&s);
    CHECK(s.result == WIFI_ROOTS_OK && s.present == 6 && s.err == 0);
}

int main(void)
{
    host_text_clear();
    off_is_as_before();
    on_names_the_root();
    a_no_is_a_no();
    storage();
    CHECK_EQ(weaker, 0);                /* nothing ever switched a check off */
    return check_done("test_tls_roots");
}
