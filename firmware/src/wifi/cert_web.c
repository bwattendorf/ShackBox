/* LOG SEND's certificate page: see cert_web.h. In the place of ShackBox's
 * network console and web page (netcon.c), whose names wifi.c calls and
 * kit_wifi.c leaves empty. The Wi-Fi task alone calls SimpleLink and has
 * the connections; the window (app/cert_recv.h) is the gui task's too, each
 * look at it with the scheduler held. */
#define LOG_TAG "cert"
#include "FreeRTOS.h"
#include "task.h"
#include "../app/cert_recv.h"
#include "cert_web.h"
#include "lib.h"
#include "log.h"
#include "netcon.h"
#include "nwp.h"
#include "web_enc.h"
#include "web_guard.h"
#include "web_sess.h"
#include "wifi.h"
#include <ti/drivers/net/wifi/simplelink.h>

#define PORT      80
#define CONNS     3                     /* the page, its request, and one the browser opens to spare */
#define REQ_MAX   2048                  /* a request's header, and the console password */
#define OUT_MAX   1460                  /* one TCP segment */
#define IDLE_MS   10000                 /* a request, a file or an answer not over after this: closed */
#define LINGER_MS 10000                 /* the window shut: a second file is still told so */
#define RETRY_MS  5000                  /* the server socket again after a failure */
#define SELECT_MS 20
#define DUMP_MAX  65536                 /* a refused file read and thrown away, or its answer is lost */

extern const char cert_page[], cert_page_end[];

enum state { C_FREE, C_REQUEST, C_BODY, C_REPLY };

static struct conn {
    int sd;
    enum state st;
    uint32_t at, ip;
    char req[REQ_MAX + 1];              /* wiped when it closes: the console password may be in it */
    int req_len;
    uint32_t left;                      /* C_BODY: still to come */
    const char *refuse;                 /* ... and what is answered then; 0: the file is taken */
    char out[OUT_MAX];
    int out_len, out_off;
    const char *src, *src_end;          /* after @out: the page */
} conns[CONNS];

/* the file as it comes, one connection's */
static uint8_t up[CERT_RECV_MAX];
static uint32_t up_len;
static struct conn *up_of;

/* both tasks', with the scheduler held */
static struct cert_recv window;
static uint32_t from_ip, shut_at;
static volatile int wanted, shut;       /* the WAITING screen is open; it was, @shut_at */

static int listen_sd = -1, started, failed, ti_server_stopped;
static volatile int listening;
static uint32_t failed_at;
static int enabled;
static char password[WIFI_PASS_MAX + 1];
static struct web_throttle throttle;

static uint32_t now_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* ------------------------------------------------------------ the gui task's */

enum cert_web_why cert_web_why(void)
{
    struct wifi_status s;

    wifi_status(&s);
    return !s.on ? CERT_WEB_WLAN_OFF : s.state != WIFI_CONNECTED ? CERT_WEB_NOT_JOINED :
           !s.have_pass ? CERT_WEB_OPEN_NET : !s.console_on || !s.console_has_pass ? CERT_WEB_NO_PASS :
           CERT_WEB_READY;
}

void cert_web_open(void)
{
    vTaskSuspendAll();
    cert_recv_open(&window, now_ms());
    wanted = 1;
    xTaskResumeAll();
    nwp_wake();
}

void cert_web_close(void)
{
    if (!wanted)
        return;
    vTaskSuspendAll();
    cert_recv_close(&window);
    shut_at = now_ms();
    shut = 1;
    wanted = 0;
    xTaskResumeAll();
}

uint32_t cert_web_secs(void)
{
    uint32_t s;

    vTaskSuspendAll();
    cert_recv_tick(&window, now_ms());
    s = cert_recv_secs_left(&window, now_ms());
    xTaskResumeAll();
    return s;
}

int cert_web_up(void)
{
    return listening;
}

uint32_t cert_web_ip(void)
{
    return wifi_address(0);
}

int cert_web_held(uint32_t *len, uint32_t *ip)
{
    int r;

    vTaskSuspendAll();
    if ((r = cert_recv_held(&window, 0, len)) && ip)
        *ip = from_ip;
    xTaskResumeAll();
    return r;
}

uint32_t cert_web_take(uint8_t *out, uint32_t size)
{
    const uint8_t *p;
    uint32_t n = 0;

    vTaskSuspendAll();
    if (cert_recv_held(&window, &p, &n)) {
        if (n <= size)
            memcpy(out, p, n);
        else
            n = 0;
    }
    xTaskResumeAll();
    cert_web_close();
    return n;
}

/* ------------------------------------------------------------ connections */

static void up_drop(struct conn *c)
{
    if (up_of != c)
        return;
    memset(up, 0, sizeof up);
    up_len = 0;
    up_of = 0;
}

static void conn_close(struct conn *c)
{
    if (c->st != C_FREE && c->sd >= 0)
        sl_Close((_i16)c->sd);
    up_drop(c);
    memset(c, 0, sizeof *c);
    c->sd = -1;
}

static void set_nonblocking(int sd)
{
    SlSockNonblocking_t nb = { .NonBlockingEnabled = 1 };

    sl_SetSockOpt((_i16)sd, SL_SOL_SOCKET, SL_SO_NONBLOCKING, &nb, sizeof nb);
}

static struct conn *free_conn(void)
{
    for (int i = 0; i < CONNS; i++)
        if (conns[i].st == C_FREE)
            return &conns[i];
    return 0;
}

static void accept_one(struct conn *c)
{
    SlSockAddrIn_t from;
    SlSocklen_t len = sizeof from;
    int sd = sl_Accept((_i16)listen_sd, (SlSockAddr_t *)&from, &len);

    if (sd < 0) {
        if (sd != SL_ERROR_BSD_EAGAIN) {
            sl_Close((_i16)listen_sd);  /* a new server socket next time */
            listen_sd = -1;
            listening = 0;
        }
        return;
    }
    set_nonblocking(sd);
    c->sd = sd;
    c->st = C_REQUEST;
    c->at = now_ms();
    c->ip = __builtin_bswap32(from.sin_addr.s_addr);
}

/* @more: further header lines, each ending "\r\n"; the page after it if @src */
static void reply(struct conn *c, const char *status, const char *more, const char *src, const char *end)
{
    uint32_t n = src ? (uint32_t)(end - src) : 0;

    c->out_len = format(c->out, OUT_MAX,
                        "HTTP/1.1 %s\r\n%sContent-Length: %lu\r\nCache-Control: no-store\r\n"
                        "Connection: close\r\n\r\n", status, more ? more : "", (unsigned long)n);
    c->out_off = 0;
    c->src = src;
    c->src_end = end;
    c->st = C_REPLY;
    c->at = now_ms();
}

/* the value of the header @name in the request @h, up to the end of its
 * line; 0 if it is not there (as web.c's) */
static const char *header(const char *h, const char *name)
{
    int len = (int)strlen(name);

    for (const char *p = h; (p = strchr(p, '\n')); ) {
        int i;

        p++;
        for (i = 0; i < len; i++) {
            char a = p[i], b = name[i];

            if (a >= 'A' && a <= 'Z')
                a += 32;
            if (b >= 'A' && b <= 'Z')
                b += 32;
            if (a != b)
                break;
        }
        if (i == len && p[len] == ':') {
            for (p += len + 1; *p == ' '; p++)
                ;
            return p;
        }
    }
    return 0;
}

static void login(struct conn *c, char *body, int n)
{
    char tok[WEB_SESS_TOK_HEX + 1], more[128];
    uint32_t now = now_ms();
    uint8_t rnd[16];

    if (!web_throttle_allow(&throttle, now)) {
        reply(c, "429 Too Many Requests", 0, 0, 0);
        return;
    }
    while (n > 0 && (body[n - 1] == '\r' || body[n - 1] == '\n'))
        n--;
    body[n] = 0;
    if (!web_guard_secret_eq(body, password)) {
        web_throttle_fail(&throttle, now);
        LOGW("a wrong web password");
        reply(c, "403 Forbidden", 0, 0, 0);
        return;
    }
    web_throttle_ok(&throttle);
    if (nwp_random(rnd, sizeof rnd) || !web_sess_new(rnd, now, tok, sizeof tok)) {
        reply(c, "500 Internal Server Error", 0, 0, 0);
        return;
    }
    format(more, sizeof more, "Set-Cookie: " WEB_SESS_COOKIE "=%s; Max-Age=28800; Path=/; HttpOnly; SameSite=Strict\r\n",
           tok);
    reply(c, "204 No Content", more, 0, 0);
}

/* the whole file is there */
static void taken(struct conn *c)
{
    static const char *const status[] = {
        [CERT_RECV_OK] = "204 No Content", [CERT_RECV_CLOSED] = "409 Conflict",
        [CERT_RECV_TOOBIG] = "413 Content Too Large", [CERT_RECV_EMPTY] = "400 Bad Request",
    };
    uint32_t n = up_len;
    int r;

    vTaskSuspendAll();
    if ((r = cert_recv_offer(&window, up, up_len, now_ms())) == CERT_RECV_OK)
        from_ip = c->ip;
    xTaskResumeAll();
    up_drop(c);
    if (r == CERT_RECV_OK)
        LOGI("a file of %lu bytes came", (unsigned long)n);
    reply(c, status[r], 0, 0, 0);
}

/* @n more bytes of the file at @p */
static void body_in(struct conn *c, const uint8_t *p, uint32_t n)
{
    if (n > c->left)
        n = c->left;
    if (!c->refuse) {
        memcpy(up + up_len, p, n);
        up_len += n;
    }
    c->left -= n;
    if (c->left)
        return;
    if (c->refuse)
        reply(c, c->refuse, 0, 0, 0);
    else
        taken(c);
}

static void file_begin(struct conn *c, const uint8_t *have, uint32_t n, long len)
{
    uint32_t now = now_ms();
    int waiting;

    vTaskSuspendAll();
    waiting = cert_recv_waiting(&window, now);
    xTaskResumeAll();
    c->refuse = !web_sess_ok(header(c->req, "Cookie"), now) ? "403 Forbidden" :
                len < 0 ? "411 Length Required" : !len ? "400 Bad Request" :
                len > (long)CERT_RECV_MAX ? "413 Content Too Large" :
                !waiting || up_of ? "409 Conflict" : 0;
    if (c->refuse && (len <= 0 || len > DUMP_MAX)) {
        reply(c, c->refuse, 0, 0, 0);
        return;
    }
    if (!c->refuse) {
        up_of = c;
        up_len = 0;
    }
    c->left = (uint32_t)len;
    c->st = C_BODY;
    body_in(c, have, n);
}

static int is(const char *req, const char *what)
{
    int n = (int)strlen(what);

    return !strncmp(req, what, n) && (req[n] == ' ' || req[n] == '?');
}

static void request_in(struct conn *c)
{
    static const char to_gzip[] = "Content-Type: text/html; charset=utf-8\r\nContent-Encoding: gzip\r\n"
                                  "Vary: Accept-Encoding\r\nX-Frame-Options: DENY\r\n";
    const char *cl, *host;
    char *end;
    long len = -1;
    int page, post, r = sl_Recv((_i16)c->sd, c->req + c->req_len, (_i16)(REQ_MAX - c->req_len), 0);

    if (r == SL_ERROR_BSD_EAGAIN)
        return;
    if (r <= 0) {
        conn_close(c);
        return;
    }
    c->req_len += r;
    c->req[c->req_len] = 0;
    for (end = c->req; (end = strchr(end, '\r')); end++)
        if (!strncmp(end, "\r\n\r\n", 4))
            break;
    if (!end) {
        if (c->req_len >= REQ_MAX)
            reply(c, "431 Request Header Fields Too Large", 0, 0, 0);
        return;
    }
    end[2] = 0;                         /* the header alone, for header() */
    if ((cl = header(c->req, "Content-Length")) && *cl >= '0' && *cl <= '9')
        for (len = 0; *cl >= '0' && *cl <= '9' && len <= DUMP_MAX; cl++)
            len = len * 10 + (*cl - '0');
    r = (int)(c->req + c->req_len - (end + 4));         /* of the body, here already */

    page = is(c->req, "GET /cert") || is(c->req, "GET /");
    post = is(c->req, "POST /cert/p12");
    host = header(c->req, "Host");
    if (!web_guard_host_ok(host) ||
        (!page && !web_guard_same_origin(host, header(c->req, "Origin"), header(c->req, "Sec-Fetch-Site")))) {
        LOGW("a request from another site refused");
        reply(c, "403 Forbidden", 0, 0, 0);
    } else if (page) {
        if (web_takes_gzip(header(c->req, "Accept-Encoding")))
            reply(c, "200 OK", to_gzip, cert_page, cert_page_end);
        else
            reply(c, "406 Not Acceptable", 0, 0, 0);
    } else if (post) {
        file_begin(c, (const uint8_t *)end + 4, (uint32_t)r, len);
    } else if (is(c->req, "POST /login")) {
        if (len < 0 || len > WIFI_PASS_MAX + 2 || end + 4 + len > c->req + REQ_MAX)
            reply(c, "413 Content Too Large", 0, 0, 0);
        else if (r < len)
            end[2] = '\r';              /* not all here yet */
        else
            login(c, end + 4, (int)len);
    } else {
        reply(c, "404 Not Found", 0, 0, 0);
    }
}

static void file_in(struct conn *c)
{
    uint8_t seg[512];

    while (c->st == C_BODY) {
        int r = sl_Recv((_i16)c->sd, seg, sizeof seg, 0);

        if (r == SL_ERROR_BSD_EAGAIN)
            break;
        if (r <= 0) {                   /* cut: what came is wiped, the window stays open */
            conn_close(c);
            break;
        }
        body_in(c, seg, (uint32_t)r);
    }
    memset(seg, 0, sizeof seg);
}

/* what there is to say; 1 if some is left that the module does not take now */
static int answer(struct conn *c)
{
    for (int k = 0; k < 16; k++) {
        int r;

        if (c->out_off == c->out_len) {
            uint32_t n = (uint32_t)(c->src_end - c->src);

            if (!n) {
                conn_close(c);
                return 0;
            }
            if (n > OUT_MAX)
                n = OUT_MAX;
            memcpy(c->out, c->src, n);
            c->src += n;
            c->out_len = (int)n;
            c->out_off = 0;
        }
        r = sl_Send((_i16)c->sd, c->out + c->out_off, (_i16)(c->out_len - c->out_off), 0);
        if (r == SL_ERROR_BSD_EAGAIN || r == SL_ERROR_BSD_ENOBUFS)
            break;
        if (r < 0) {
            conn_close(c);
            return 0;
        }
        c->out_off += r;
    }
    return 1;
}

/* ------------------------------------------------------------ the Wi-Fi task's calls (netcon.h) */

void netcon_config(int on, const char *pass)
{
    pass = pass ? pass : "";
    if (!web_guard_secret_eq(pass, password)) {
        format(password, sizeof password, "%s", pass);
        web_sess_reset();               /* no login outlives the password it was made under */
    }
    enabled = on;
}

void netcon_stop(void)
{
    if (!started)
        return;
    for (int i = 0; i < CONNS; i++)
        conn_close(&conns[i]);
    if (listen_sd >= 0) {
        sl_Close((_i16)listen_sd);
        LOGI("the certificate page is closed");
    }
    listen_sd = -1;
    listening = started = failed = 0;
    web_sess_reset();
}

void netcon_lost(void)                  /* the module stopped: its sockets with it */
{
    for (int i = 0; i < CONNS; i++) {
        conns[i].sd = -1;
        conn_close(&conns[i]);
    }
    listen_sd = -1;
    listening = started = failed = ti_server_stopped = 0;
    web_sess_reset();
}

static void server_open(void)
{
    struct wifi_status s;
    SlSockAddrIn_t a;
    int sd, r;

    if (!started) {
        for (int i = 0; i < CONNS; i++)
            conns[i].sd = -1;
        started = 1;
    }
    if (failed && now_ms() - failed_at < RETRY_MS)
        return;
    wifi_status(&s);
    if (!s.have_pass)
        return;                         /* an open network: never */
    if (!ti_server_stopped) {           /* TI's own server has port 80 */
        sl_NetAppStop(SL_NETAPP_HTTP_SERVER_ID);
        ti_server_stopped = 1;
    }
    r = sd = sl_Socket(SL_AF_INET, SL_SOCK_STREAM, SL_IPPROTO_TCP);
    if (sd >= 0) {
        memset(&a, 0, sizeof a);
        a.sin_family = SL_AF_INET;
        a.sin_port = __builtin_bswap16(PORT);
        a.sin_addr.s_addr = SL_INADDR_ANY;
        if ((r = sl_Bind((_i16)sd, (SlSockAddr_t *)&a, sizeof a)) >= 0 && (r = sl_Listen((_i16)sd, CONNS)) >= 0) {
            set_nonblocking(sd);
            listen_sd = sd;
            listening = 1;
            failed = 0;
            LOGI("the certificate page is open");
            return;
        }
        sl_Close((_i16)sd);
    }
    if (!failed)
        LOGW("no certificate page (%d); again in %d s", r, RETRY_MS / 1000);
    failed = 1;
    failed_at = now_ms();
}

/* 1 while serving: sl_Select is the wait (as netcon.c's) */
int netcon_poll(int have_ip)
{
    struct SlTimeval_t tv = { 0, SELECT_MS * 1000 };
    SlFdSet_t rd;
    int nfds = 0, left = 0, r;

    if (!have_ip || !enabled || !web_guard_open(password) ||
        (!wanted && !(shut && now_ms() - shut_at < LINGER_MS))) {
        netcon_stop();
        return 0;
    }
    if (listen_sd < 0) {
        server_open();
        if (listen_sd < 0)
            return 0;
    }
    SL_SOCKET_FD_ZERO(&rd);
    if (free_conn()) {
        SL_SOCKET_FD_SET((_i16)listen_sd, &rd);
        nfds = listen_sd + 1;
    }
    for (int i = 0; i < CONNS; i++) {
        struct conn *c = &conns[i];

        if (c->st != C_FREE && now_ms() - c->at > IDLE_MS)
            conn_close(c);
        if (c->st == C_REPLY)
            left |= answer(c);
        if (c->st == C_REQUEST || c->st == C_BODY) {
            SL_SOCKET_FD_SET((_i16)c->sd, &rd);
            if (c->sd + 1 > nfds)
                nfds = c->sd + 1;
        }
    }
    if (left)
        tv.tv_usec = 10000;             /* the least the module takes: more to send */
    if (!nfds) {
        vTaskDelay(pdMS_TO_TICKS(5));
        return 1;
    }
    r = sl_Select((_i16)nfds, &rd, 0, 0, &tv);
    if (r < 0) {
        vTaskDelay(pdMS_TO_TICKS(SELECT_MS));
        return 1;
    }
    if (!r)
        return 1;
    for (int i = 0; i < CONNS; i++) {
        struct conn *c = &conns[i];

        if ((c->st != C_REQUEST && c->st != C_BODY) || !SL_SOCKET_FD_ISSET((_i16)c->sd, &rd))
            continue;
        if (c->st == C_REQUEST)
            request_in(c);
        else
            file_in(c);
    }
    if (free_conn() && SL_SOCKET_FD_ISSET((_i16)listen_sd, &rd))
        accept_one(free_conn());
    return 1;
}
