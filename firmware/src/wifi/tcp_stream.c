/* One long TCP (or TLS) connection: see tcp_stream.h */
#define LOG_TAG "tcps"
#include "FreeRTOS.h"
#include "task.h"
#include "bring.h"
#include "dns_msg.h"
#include "heap_room.h"
/* not lib.h: simplelink.h brings string.h (memcpy, strlen), and the host
 * test sees one declaration of each */
#include "log.h"
#include "nwp.h"
#include "tcp_stream.h"
#include "wifi_roots.h"
#include <ti/drivers/net/wifi/simplelink.h>

enum { P_IDLE, P_START, P_ASK, P_CONNECT, P_OPEN };

struct rings {
    struct bring tx, rx;
    uint8_t tx_buf[TCP_STREAM_RING], rx_buf[TCP_STREAM_RING];
};

/* shared, under the critical section */
static struct {
    uint32_t gen;                       /* counts open and close */
    char host[TCP_STREAM_HOST_MAX + 1];
    uint16_t port;
    int secure;
    uint32_t utc;
} req;
static struct rings *rings;             /* while open; freed by whoever lets go last */
static int using;                       /* the Wi-Fi task is in the rings */
static int free_later;                  /* closed while it was: it gives them back */
static volatile enum tcp_stream_state state;
static volatile int last_err;

/* the Wi-Fi task's own */
static int phase = P_IDLE, sd = -1;
static uint32_t applied, t0;
static volatile uint32_t dest;          /* the address it goes to; 0 not looked up yet */
static int looks;                      /* times the name was looked up in vain */
static char host[TCP_STREAM_HOST_MAX + 1];
static uint16_t port;
static int secure;
static volatile int checked;           /* the open link's server checked */
static uint32_t utc;
static const char *volatile ca;         /* the root of ours this link named; 0 none */

static uint32_t now_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* @h, four numbers 0..255 with dots between and nothing more, into @ip (the
 * module's order: the first number highest): 1; else 0 */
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

/* a host name into a TCP_STREAM_HOST_MAX + 1 buffer (checked before) */
static void copy_host(char *to, const char *from)
{
    int i = 0;

    for (; from[i] && i < TCP_STREAM_HOST_MAX; i++)
        to[i] = from[i];
    to[i] = 0;
}

/* zeros the compiler may not leave out: what went over a checked link may be
 * a login (LOG SEND's, the call look-up's, Winlink's key), and neither the heap nor a stack keeps it */
static void wipe(void *p, size_t n)
{
    volatile uint8_t *b = p;

    while (n--)
        *b++ = 0;
}

/* the rings back to the heap, with nothing in them */
static void give_back(struct rings *r)
{
    wipe(r, sizeof *r);
    vPortFree(r);
}

int tcp_stream_open(const char *h, uint16_t p, int sec, uint32_t when)
{
    struct rings *r;
    int ok = 0;

    if (!h || !h[0] || strlen(h) > TCP_STREAM_HOST_MAX || !p || sec < TCP_STREAM_PLAIN ||
        sec > TCP_STREAM_TLS_UNCHECKED)
        return -1;
    taskENTER_CRITICAL();
    ok = !rings && state != TCPS_OPENING && state != TCPS_OPEN;
    taskEXIT_CRITICAL();
    if (!ok)
        return -1;
    if (!heap_room(sizeof *r) || !(r = pvPortMalloc(sizeof *r))) {
        state = TCPS_NO_MEM;
        return -1;
    }
    bring_init(&r->tx, r->tx_buf, TCP_STREAM_RING);
    bring_init(&r->rx, r->rx_buf, TCP_STREAM_RING);
    taskENTER_CRITICAL();
    rings = r;
    copy_host(req.host, h);
    req.port = p;
    req.secure = sec;
    req.utc = when;
    req.gen++;
    state = TCPS_OPENING;
    last_err = 0;
    checked = 0;
    ca = 0;
    taskEXIT_CRITICAL();
    nwp_wake();
    return 0;
}

enum tcp_stream_state tcp_stream_state(int *err)
{
    if (err)
        *err = last_err;
    return state;
}

int tcp_stream_write(const uint8_t *data, int n)
{
    int k = 0;

    if (rings && state == TCPS_OPEN) {
        k = bring_put(&rings->tx, data, n);
        if (k)
            nwp_wake();
    }
    return k;
}

int tcp_stream_read(uint8_t *out, int cap)
{
    return rings ? bring_get(&rings->rx, out, cap) : 0;
}

int tcp_stream_unsent(void)
{
    return rings ? (int)bring_used(&rings->tx) : 0;
}

void tcp_stream_close(void)
{
    struct rings *r = 0;

    taskENTER_CRITICAL();
    req.gen++;                          /* the Wi-Fi task closes the socket */
    if (!using) {
        r = rings;
        rings = 0;
    } else {
        free_later = 1;
    }
    state = TCPS_IDLE;
    taskEXIT_CRITICAL();
    if (r)
        give_back(r);
    nwp_wake();
}

int tcp_stream_checked(void)
{
    return state == TCPS_OPEN && checked;
}

uint32_t tcp_stream_address(void)
{
    return dest;
}

const char *tcp_stream_name(enum tcp_stream_state s)
{
    static const char *const names[] = {
        "idle", "opening", "open", "closed by the server", "no network", "name not found", "no socket",
        "connection refused", "server not verified", "connection broke", "timed out", "no memory",
    };

    return (unsigned)s < sizeof names / sizeof names[0] ? names[s] : "?";
}

const char *tcp_stream_ca(void)
{
    return ca;
}

enum tcp_stream_cert tcp_stream_cert(int err)
{
    switch (err) {
    case SL_ERROR_BSD_ESECSNOVERIFY:            return TCPS_CERT_NO_ROOT;
    case SL_ERROR_BSD_ESECNOCAFILE:
    case SL_ERROR_BSD_ESECBADCAFILE:            return TCPS_CERT_FILE;
    case SL_ERROR_BSD_ESECUNKNOWNROOTCA:        return TCPS_CERT_LIST;
    case SL_ERROR_BSD_ESEC_ASN_NO_SIGNER_E:
    case SL_ERROR_BSD_ESEC_ASN_SIG_CONFIRM_E:   return TCPS_CERT_SIGNER;
    case SL_ERROR_BSD_ESECDATEERROR:
    case SL_ERROR_BSD_ESEC_ASN_BEFORE_DATE_E:
    case SL_ERROR_BSD_ESEC_ASN_AFTER_DATE_E:    return TCPS_CERT_DATE;
    case SL_ERROR_BSD_ESECWRONGPEERCERT:
    case SL_ERROR_BSD_ESEC_DOMAIN_NAME_MISMATCH: return TCPS_CERT_NAME;
    case SL_ERROR_BSD_ESECCERTIFICATEREVOKED:   return TCPS_CERT_REVOKED;
    default:
        return err <= SL_ERROR_BSD_ESEC_CLOSE_NOTIFY && err >= SL_ERROR_BSD_ESEC_ZERO_RETURN ? TCPS_CERT_OTHER
                                                                                               : TCPS_CERT_NONE;
    }
}

const char *tcp_stream_cert_say(int err)
{
    static const char *const say_[] = {
        "", "no root certificate to check the server by", "the root certificate's file is missing or bad",
        "the root certificate is not in the module's own list of known roots",
        "the server's certificate is not signed by this root", "a certificate's dates do not fit the module's clock",
        "the certificate is for another name", "a certificate was revoked", "the TLS connection failed",
    };

    return say_[tcp_stream_cert(err)];
}

/* ------------------------------------------------------------ the Wi-Fi task */

static void shut(void)
{
    if (sd >= 0)
        sl_Close(sd);
    sd = -1;
    phase = P_IDLE;
}

/* the connection over: @s (still current) */
static void end(enum tcp_stream_state s, int err)
{
    shut();
    if (s != TCPS_CLOSED)
        LOGW("%s:%u: %s (%d)", host, (unsigned)port, tcp_stream_name(s), err);
    if (secure && tcp_stream_cert(err))
        LOGW("%s: %s; root of ours: %s", host, tcp_stream_cert_say(err), ca ? ca : "none");
    taskENTER_CRITICAL();
    if (applied == req.gen) {
        state = s;
        last_err = err;
    }
    taskEXIT_CRITICAL();
}

/* the module's clock from the GPS's, for its certificate dates */
static int set_clock(uint32_t t)
{
    SlDateTime_t d;
    uint32_t days = t / 86400u, s = t % 86400u;
    int32_t z = (int32_t)days + 719468, era = z / 146097, doe = z - era * 146097;
    int32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;

    memset(&d, 0, sizeof d);
    d.tm_day = (_u32)(doy - (153 * mp + 2) / 5 + 1);
    d.tm_mon = (_u32)(mp < 10 ? mp + 3 : mp - 9);
    d.tm_year = (_u32)(yoe + era * 400 + (d.tm_mon <= 2));
    d.tm_hour = s / 3600u;
    d.tm_min = s % 3600u / 60u;
    d.tm_sec = s % 60u;
    return sl_DeviceSet(SL_DEVICE_GENERAL, SL_DEVICE_GENERAL_DATE_TIME, sizeof d, (_u8 *)&d);
}

/* a TLS socket's option: 0 the module refused it and the link is ended
 * (TCP_STREAM_TLS_UNCHECKED goes on: it says that it is not checked) */
static int opt(const char *what, int name, const void *v, size_t n)
{
    int r = sl_SetSockOpt(sd, SL_SOL_SOCKET, (_i16)name, v, (SlSocklen_t)n);

    if (r >= 0 || secure != TCP_STREAM_TLS)
        return 1;
    LOGW("%s: the module refuses %s", host, what);
    end(TCPS_NOT_VERIFIED, r);
    return 0;
}

/* The module's lookup gives one address only. GitHub Pages, where shackbox.app
 * is, answers on four (docs.github.com, "Managing a custom domain":
 * 185.199.108.153 to 185.199.111.153); one that a network can not reach made
 * every try fail (EA5SW, 2026-12-31). After a connect that failed there, the
 * next one goes to the next of the four. The server is checked by its
 * certificate and name as ever. Any other address stays as it was given. */
#define PAGES_FIRST 0xB9C76C99u         /* 185.199.108.153 */
static unsigned hop;

static uint32_t next_address(uint32_t ip, unsigned n)
{
    if ((ip & 0xFFFFFCFFu) != PAGES_FIRST)
        return ip;
    return PAGES_FIRST | (((ip >> 8) + n) & 3) << 8;
}

/* A lookup that failed is done again, twice, a second apart: the module's DNS
 * client fails now and then, just after another lookup above all */
#define LOOKS 3
#define LOOK_AGAIN_MS 1000

/* The second way to the online update's address, when the network's own name
 * server fails (#297: a radio that could not be updated any more): one
 * question to a public name server, then to another. For SECOND_HOST alone: no
 * other name leaves the network's own server. What they answer is not trusted
 * either: the update is signed (docs/UPDATE_MANIFEST.md), and the name that
 * TLS asks for and checks stays SECOND_HOST. */
#define SECOND_HOST "shackbox.app"
static const _u32 public_dns[] = { 0x01010101u, 0x08080808u };     /* 1.1.1.1 (Cloudflare), 8.8.8.8 (Google) */
#define PUBLIC_N (int)(sizeof public_dns / sizeof public_dns[0])
#define ASK_MS 3000                     /* each, for its answer */
#define LOOK_MS 10000                   /* the module's own lookups, at most this long before the second way */
#define KEEP_MS 600000u                 /* an address found so is used this long: an update is many links */
static int ask_k, ask_sent;             /* which one is asked; the question is on its way */
static uint32_t ask_t0, look_t0;
static uint16_t ask_id;
static int look_err;                    /* what the module said of the network's own server */
static int look_skip;                   /* it took over LOOK_MS to fail: the next link goes the second way at once */
static uint32_t kept_ip, kept_at;       /* found so, and when; 0 none */

static void go(_u32 found);

/* no connection at dest: the next of the four next time. An address of no
 * such four that was found the second way is looked up again */
static void not_there(void)
{
    hop++;
    if (next_address(dest, 1) == dest)
        kept_ip = 0;
}

/* the next public name server, its question not yet sent; none left: the
 * failure is the network's own server's */
static void ask_next(int k)
{
    SlSockNonblocking_t nb = { .NonBlockingEnabled = 1 };
    SlSockAddrIn_t a;

    shut();                             /* a socket for each: no late answer of the last one in it */
    if (k < PUBLIC_N && (sd = sl_Socket(SL_AF_INET, SL_SOCK_DGRAM, SL_IPPROTO_UDP)) >= 0) {
        memset(&a, 0, sizeof a);
        a.sin_family = SL_AF_INET;
        a.sin_addr.s_addr = SL_INADDR_ANY;
        if (sl_Bind(sd, (SlSockAddr_t *)&a, sizeof a) >= 0) {       /* any port */
            sl_SetSockOpt(sd, SL_SOL_SOCKET, SL_SO_NONBLOCKING, &nb, sizeof nb);
            ask_k = k;
            ask_sent = 0;
            ask_t0 = now_ms();
            ask_id = (uint16_t)(ask_t0 * 40503u ^ applied * 9973u ^ (uint32_t)k << 7 ^ 0x5B58u);
            phase = P_ASK;
            LOGW("%s: no address here (%d): asking %u.%u.%u.%u", host, look_err, (unsigned)(public_dns[k] >> 24),
                 (unsigned)(public_dns[k] >> 16 & 255), (unsigned)(public_dns[k] >> 8 & 255),
                 (unsigned)(public_dns[k] & 255));
            return;
        }
    }
    end(TCPS_NO_HOST, look_err);
}

/* one turn of it: 1 if something moved */
static int ask_turn(void)
{
    uint8_t b[DNS_ANS_MAX];
    SlSockAddrIn_t a;
    SlSocklen_t len = sizeof a;
    uint32_t ip;
    int r;

    if (now_ms() - ask_t0 > ASK_MS) {
        ask_next(ask_k + 1);
        return 1;
    }
    memset(&a, 0, sizeof a);
    if (!ask_sent) {
        a.sin_family = SL_AF_INET;
        a.sin_port = sl_Htons(DNS_PORT);
        a.sin_addr.s_addr = sl_Htonl(public_dns[ask_k]);
        r = dns_ask(host, DNS_A, ask_id, b, sizeof b);
        r = sl_SendTo(sd, b, (_i16)r, 0, (SlSockAddr_t *)&a, sizeof a);
        if (r == SL_ERROR_BSD_EAGAIN || r == SL_ERROR_BSD_ENOBUFS)
            return 0;
        if (r < 0)
            ask_next(ask_k + 1);
        ask_sent = r >= 0;
        return 1;
    }
    r = sl_RecvFrom(sd, b, sizeof b, 0, (SlSockAddr_t *)&a, &len);
    if (r == SL_ERROR_BSD_EAGAIN)
        return 0;
    if (r < 0) {
        ask_next(ask_k + 1);
        return 1;
    }
    if (len < (SlSocklen_t)sizeof a || a.sin_addr.s_addr != sl_Htonl(public_dns[ask_k]) || a.sin_port != sl_Htons(DNS_PORT))
        return 1;                       /* someone else's */
    r = dns_a_read(b, r, host, ask_id, &ip);
    if (r == DNS_BAD)
        return 1;                       /* not an answer to this question: its own may still come */
    if (r != DNS_OK) {
        ask_next(ask_k + 1);
        return 1;
    }
    shut();
    kept_ip = ip;
    kept_at = t0 = now_ms();            /* the connection has its whole time */
    go(ip);
    return 1;
}

/* the address, by the network's own name server first */
static void begin(int have_ip)
{
    int second = !strcmp(host, SECOND_HOST), r;
    _u32 found = 0;

    if (!have_ip) {
        end(TCPS_NO_NET, 0);
        return;
    }
    if (second && kept_ip && now_ms() - kept_at < KEEP_MS) {
        go(kept_ip);
        return;
    }
    if (second && look_skip) {
        look_skip = 0;                  /* this link only */
        ask_next(0);
        return;
    }
    if (!looks)
        look_t0 = now_ms();
    /* "192.168.1.50" is an address already: no DNS server is asked for it */
    r = numeric(host, &found) ? 0 : sl_NetAppDnsGetHostByName((_i8 *)host, (_u16)strlen(host), &found, SL_AF_INET);
    if (r < 0 || !found) {
        int slow = second && now_ms() - look_t0 > LOOK_MS;

        if (++looks < LOOKS && !slow) {
            LOGW("%s: no address (%d), again", host, r);
            t0 = now_ms();
            return;                     /* P_START stays */
        }
        if (second) {
            look_err = r;
            look_skip = slow;           /* whoever asked may have given up by now (app/upd_net.h UPD_NET_OPEN_MS) */
            ask_next(0);
            return;
        }
        end(TCPS_NO_HOST, r);
        return;
    }
    go(found);
}

/* to the address: the socket */
static void go(_u32 found)
{
    SlSockNonblocking_t nb = { .NonBlockingEnabled = 1 };
    int r;

    dest = next_address(found, hop);
    r = secure && utc ? set_clock(utc) : 0;
    if (secure == TCP_STREAM_TLS && (!utc || r < 0)) {      /* a certificate's dates can not be checked */
        LOGW("%s: the module's clock is not set", host);
        end(TCPS_NOT_VERIFIED, r);
        return;
    }
    if ((sd = sl_Socket(SL_AF_INET, SL_SOCK_STREAM, secure ? SL_SEC_SOCKET : SL_IPPROTO_TCP)) < 0) {
        r = sd;
        sd = -1;
        end(TCPS_NO_SOCKET, r);
        return;
    }
    if (secure) {
        SlSockSecureMethod_t m = { .SecureMethod = SL_SO_SEC_METHOD_TLSV1_2 };
        const char *root = secure == TCP_STREAM_TLS ? wifi_roots_ca_for_host(host) : 0;     /* 0: the owner's row is OFF */

        /* the certificate's name checked against the host's; one root more to
         * check by. What the module will not check, it does not: no link */
        if (!opt("TLS 1.2", SL_SO_SECMETHOD, &m, sizeof m) ||
            !opt("the name's check", SL_SO_SECURE_DOMAIN_NAME_VERIFICATION, host, strlen(host)) ||
            (root && !opt(root, SL_SO_SECURE_FILES_CA_FILE_NAME, root, strlen(root))))
            return;
        ca = root;
    }
    sl_SetSockOpt(sd, SL_SOL_SOCKET, SL_SO_NONBLOCKING, &nb, sizeof nb);
    phase = P_CONNECT;
}

/* a connect's answer that the module gives when it connected WITHOUT
 * checking the server (TLS): 1 */
static int unverified(int r)
{
    enum tcp_stream_cert c = tcp_stream_cert(r);

    return c != TCPS_CERT_NONE && c != TCPS_CERT_OTHER;     /* OTHER may be the link's own trouble */
}

/* the rings to and from the socket: 1 if bytes moved */
static int move(struct rings *g)
{
    uint8_t b[512];
    int n, r, moved = 0;

    if ((n = bring_peek(&g->tx, b, sizeof b)) > 0) {
        r = sl_Send(sd, b, (_i16)n, 0);
        if (secure == TCP_STREAM_TLS)
            wipe(b, (size_t)n);
        if (r > 0) {
            bring_drop(&g->tx, r);
            moved = 1;
        } else if (r != SL_ERROR_BSD_EAGAIN && r != SL_ERROR_BSD_ENOBUFS) {
            end(TCPS_BROKEN, r);
            return 1;
        }
    }
    n = (int)bring_room(&g->rx);
    if (n > (int)sizeof b)
        n = sizeof b;
    if (n > 0) {
        r = sl_Recv(sd, b, (_i16)n, 0);
        if (r > 0) {
            bring_put(&g->rx, b, r);
            moved = 1;
        } else if (r == 0) {
            end(TCPS_CLOSED, 0);        /* what came stays readable */
            return 1;
        } else if (r != SL_ERROR_BSD_EAGAIN) {
            end(TCPS_BROKEN, r);
            return 1;
        }
    }
    return moved;
}

int tcp_stream_poll(int have_ip)
{
    struct rings *g, *give = 0;
    int moved = 0, r, old = -1;

    if (!have_ip)
        kept_ip = look_skip = 0;        /* the next network may do better */
    taskENTER_CRITICAL();
    if (req.gen != applied) {
        applied = req.gen;
        old = sd;                       /* closed below, outside the critical section */
        sd = -1;
        phase = P_IDLE;
        if (state == TCPS_OPENING && rings) {
            copy_host(host, req.host);
            port = req.port;
            secure = req.secure;
            utc = req.utc;
            phase = P_START;
            looks = 0;
            dest = 0;
        }
    }
    g = rings;
    using = phase != P_IDLE && g;
    taskEXIT_CRITICAL();
    if (old >= 0)
        sl_Close(old);                  /* the last connection's socket */
    if (!using)
        return old >= 0;

    if (phase == P_START && looks && have_ip && now_ms() - t0 < LOOK_AGAIN_MS) {
        ;                               /* the next lookup waits */
    } else if (phase == P_START) {
        t0 = now_ms();
        begin(have_ip);
        moved = 1;
    } else if (!have_ip) {
        end(TCPS_NO_NET, 0);
        moved = 1;
    } else if (phase == P_ASK) {
        moved = ask_turn();
    } else if (phase == P_CONNECT) {
        if (now_ms() - t0 > TCP_STREAM_CONNECT_MS) {
            not_there();
            end(TCPS_TIMEOUT, 0);
        } else {
            SlSockAddrIn_t a;

            memset(&a, 0, sizeof a);
            a.sin_family = SL_AF_INET;
            a.sin_port = sl_Htons(port);
            a.sin_addr.s_addr = sl_Htonl(dest);
            r = sl_Connect(sd, (SlSockAddr_t *)&a, sizeof a);
            if (r == SL_ERROR_BSD_EALREADY) {
                /* still connecting */
            } else if (r >= 0 || (secure != TCP_STREAM_TLS && r == SL_ERROR_BSD_EISCONN) ||
                       (secure == TCP_STREAM_TLS_UNCHECKED && r == SL_ERROR_BSD_ESECSNOVERIFY)) {
                int ok = secure && r >= 0;      /* EISCONN: connected, and no word on the server */

                phase = P_OPEN;
                taskENTER_CRITICAL();
                if (applied == req.gen) {
                    state = TCPS_OPEN;
                    checked = ok;
                }
                taskEXIT_CRITICAL();
                LOGI("%s:%u: open%s%s", host, (unsigned)port, ok ? " (TLS, server checked)" : secure
                     ? " (TLS, server NOT checked: no root certificate yet)" : "", ca ? ", by our root" : "");
                moved = 1;
            } else {
                not_there();
                LOGW("%s: no connection at %u.%u.%u.%u", host, (unsigned)(dest >> 24), (unsigned)(dest >> 16 & 255),
                     (unsigned)(dest >> 8 & 255), (unsigned)(dest & 255));     /* a wrong DNS answer shows here */
                end(unverified(r) || r == SL_ERROR_BSD_EISCONN ? TCPS_NOT_VERIFIED : TCPS_REFUSED, r);
                moved = 1;
            }
        }
    } else if (phase == P_OPEN) {
        moved = move(g);
    }

    taskENTER_CRITICAL();
    using = 0;
    if (free_later) {
        free_later = 0;
        give = rings;
        rings = 0;
    }
    taskEXIT_CRITICAL();
    if (give)
        give_back(give);
    return moved;
}

void tcp_stream_lost(void)
{
    sd = -1;                            /* the module stopped: its sockets with it */
    if (phase != P_IDLE)
        end(TCPS_BROKEN, 0);
}
