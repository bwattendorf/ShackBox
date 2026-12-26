/* LOG SEND's certificate page (wifi/cert_web.c, #included; docs/
 * LOGGING_DESIGN.md B5.1, B5.7) with the Wi-Fi module's host driver stood in
 * for: it listens only while the operator waits for a file, and never on an
 * open network, without CONSOLE=ON or without a password; a file is taken
 * only from a browser that is logged in, whose Host is the radio and whose
 * page is the radio's; only one, of 16 kB at most, whole; a cut one, a late
 * one, a second one and one for a window that has shut leave nothing behind.
 * After every way the file's bytes and the password are looked for in all of
 * this module's memory and in what it logs. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
/* porting/user.h asks for the PC's <string.h>, whose size_t is not lib.h's:
 * lib.h's does for it here */
#define _STRING_H 1
#include "host.h"
#include "lib.h"
char *strstr(const char *a, const char *b);
/* the test's own (the host's FreeRTOS.h has none) */
static int held;
static void vTaskSuspendAll(void) { held++; }
static int xTaskResumeAll(void) { held--; return 0; }
#include "FreeRTOS.h"
static void vTaskDelay(TickType_t t) { host_rtos_ticks += t; }
#include "../wifi/cert_web.c"

/* (cert_page.S's, one after the other) */
__asm__(".section .rodata\n.globl cert_page, cert_page_end\n"
        "cert_page: .ascii \"THE PAGE\"\ncert_page_end: .byte 0\n.text\n");
static const char PASS[] = "horse battery";

/* ------------------------------------------------------------- the radio */

static struct wifi_status st;
static char logged[8192];
static int logged_n, no_random;

void wifi_status(struct wifi_status *s) { *s = st; }
uint32_t wifi_address(int *on) { (void)on; return 0xC0A80132u; }
void nwp_wake(void) {}
int nwp_random(uint8_t *out, int n)
{
    static uint32_t x = 7;

    for (int i = 0; i < n; i++)
        out[i] = (uint8_t)((x = x * 1664525u + 1013904223u) >> 16);
    return no_random;
}
void log_write(enum log_level level, const char *tag, const char *fmt, ...)
{
    va_list ap;

    (void)level, (void)tag;
    va_start(ap, fmt);
    logged_n += vsnprintf(logged + logged_n, sizeof logged - (size_t)logged_n, fmt, ap);
    va_end(ap);
    CHECK(logged_n < (int)sizeof logged - 200);
    CHECK_EQ(held, 0);                  /* never with the scheduler held */
}

/* ------------------------------------------------------------- the module */

#define LISTEN_SD 3
#define SOCKS 16
static struct sock {
    const uint8_t *in;                  /* what the browser sends */
    uint32_t n, off, step;              /* @step bytes a time */
    int gone, hang;                     /* after it: closed, or silent */
    int open;
    char out[4096];
    int out_n;
} socks[SOCKS];
static int waiting_sd = -1, listens;

_i16 sl_NetAppStop(_u32 id) { (void)id; return 0; }
_i16 sl_Socket(_i16 domain, _i16 type, _i16 proto) { (void)domain, (void)type, (void)proto; return LISTEN_SD; }
_i16 sl_Bind(_i16 sd, const SlSockAddr_t *a, _i16 len)
{
    (void)sd, (void)len;
    CHECK_EQ(((const SlSockAddrIn_t *)a)->sin_port, __builtin_bswap16(80));
    return 0;
}
_i16 sl_Listen(_i16 sd, _i16 backlog) { (void)sd, (void)backlog; listens++; return 0; }
_i16 sl_SetSockOpt(_i16 sd, _i16 level, _i16 name, const void *val, SlSocklen_t len)
{
    (void)sd, (void)level, (void)name, (void)val, (void)len;
    return 0;
}
_i16 sl_Accept(_i16 sd, SlSockAddr_t *a, SlSocklen_t *len)
{
    int r = waiting_sd;

    (void)sd, (void)len;
    if (r < 0)
        return SL_ERROR_BSD_EAGAIN;
    waiting_sd = -1;
    memset(a, 0, sizeof(SlSockAddrIn_t));
    ((SlSockAddrIn_t *)a)->sin_addr.s_addr = 0x0201A8C0;        /* 192.168.1.2 */
    return (_i16)r;
}
_i16 sl_Send(_i16 sd, const void *buf, _i16 len, _i16 flags)
{
    struct sock *s = &socks[sd];

    (void)flags;
    if (len > 100)
        len = 100;                      /* the module takes less than asked */
    CHECK(s->out_n + len < (int)sizeof s->out);
    memcpy(s->out + s->out_n, buf, (size_t)len);
    s->out_n += len;
    return len;
}
_i16 sl_Recv(_i16 sd, void *buf, _i16 len, _i16 flags)
{
    struct sock *s = &socks[sd];
    uint32_t n = s->n - s->off;

    (void)flags;
    if (!n)
        return s->gone ? 0 : SL_ERROR_BSD_EAGAIN;
    if (n > (uint32_t)len)
        n = (uint32_t)len;
    if (s->step && n > s->step)
        n = s->step;
    memcpy(buf, s->in + s->off, n);
    s->off += n;
    return (_i16)n;
}
_i16 sl_Close(_i16 sd)
{
    if (sd != LISTEN_SD) {
        CHECK(socks[sd].open);
        socks[sd].open = 0;
    }
    return 0;
}
void SL_SOCKET_FD_SET(_i16 sd, SlFdSet_t *s) { (void)sd, (void)s; }
void SL_SOCKET_FD_ZERO(SlFdSet_t *s) { (void)s; }
_i16 SL_SOCKET_FD_ISSET(_i16 sd, SlFdSet_t *s)
{
    (void)s;
    return sd == LISTEN_SD ? waiting_sd >= 0 : socks[sd].off < socks[sd].n || socks[sd].gone;
}
_i16 sl_Select(_i16 nfds, SlFdSet_t *rd, SlFdSet_t *wr, SlFdSet_t *ex, struct SlTimeval_t *tv)
{
    (void)nfds, (void)rd, (void)wr, (void)ex;
    host_rtos_ticks += pdMS_TO_TICKS(tv->tv_usec / 1000);
    return 1;
}

static void turns(int n)
{
    while (n--) {
        netcon_poll(1);
        CHECK_EQ(held, 0);
    }
}

/* ------------------------------------------------------------- the browser */

static uint8_t file[20000], wire[90000];
static char cookie[128];
static int next = 4;

/* a request goes out on a new connection: its socket */
static struct sock *ask(const char *head, const void *body, uint32_t n, uint32_t step)
{
    static uint8_t mine[SOCKS][sizeof wire];
    int sd = next;
    struct sock *s = &socks[sd];

    next = next + 1 < SOCKS ? next + 1 : 4;
    CHECK(!s->open);
    memset(s, 0, sizeof *s);
    s->n = (uint32_t)strlen(head);
    memcpy(mine[sd], head, s->n);
    if (n)
        memcpy(mine[sd] + s->n, body, n);
    s->n += n;
    s->in = mine[sd];
    s->step = step;
    s->open = 1;
    waiting_sd = sd;
    return s;
}

static int status(const struct sock *s)
{
    return s->out_n > 12 ? atoi(s->out + 9) : 0;
}

static int done(struct sock *s)
{
    for (int i = 0; i < 400 && s->open; i++)
        turns(1);
    CHECK(!s->open);
    return status(s);
}

static int log_in(const char *pass)
{
    char h[300], *p;
    struct sock *s;

    snprintf(h, sizeof h, "POST /login HTTP/1.1\r\nHost: 192.168.1.50\r\nOrigin: http://192.168.1.50\r\n"
             "Content-Length: %u\r\n\r\n", (unsigned)strlen(pass));
    s = ask(h, pass, (uint32_t)strlen(pass), 0);
    if (done(s) != 204)
        return status(s);
    p = strstr(s->out, WEB_SESS_COOKIE "=");
    CHECK(p && strstr(s->out, "HttpOnly") && strstr(s->out, "SameSite=Strict"));
    if (p)
        snprintf(cookie, sizeof cookie, "Cookie: %.40s\r\n", p);
    return 204;
}

static struct sock *upload(const char *host, const char *origin, const char *ck, const char *len, uint32_t n, uint32_t step)
{
    char h[500];

    snprintf(h, sizeof h, "POST /cert/p12 HTTP/1.1\r\nHost: %s\r\nOrigin: %s\r\n%s%s\r\n", host, origin, ck, len);
    return ask(h, file, n, step);
}

static int put(uint32_t n, uint32_t step)
{
    char len[40];

    snprintf(len, sizeof len, "Content-Length: %u\r\n", (unsigned)n);
    return done(upload("192.168.1.50", "http://192.168.1.50", cookie, len, n, step));
}

/* ------------------------------------------------------------- the search */

static int in(const void *mem, size_t size, const void *what, size_t n)
{
    for (size_t i = 0; i + n <= size; i++)
        if (!memcmp((const char *)mem + i, what, n))
            return 1;
    return 0;
}

/* nothing of the file here any more, the password in its own place only */
static void gone(int line)
{
    int bad = in(up, sizeof up, file, 16) || in(up, sizeof up, file + 400, 16) || in(&window, sizeof window, file, 16) ||
              in(&window, sizeof window, file + 400, 16) || in(conns, sizeof conns, file, 16) ||
              in(conns, sizeof conns, file + 400, 16) || in(conns, sizeof conns, PASS, sizeof PASS - 1) ||
              up_len || up_of;

    if (bad)
        printf("line %d: something of the file or the password is left\n", line);
    CHECK(!bad);
}
#define GONE() gone(__LINE__)

static void network(void)
{
    memset(&st, 0, sizeof st);
    CHECK_EQ(cert_web_why(), CERT_WEB_WLAN_OFF);
    st.on = 1;
    CHECK_EQ(cert_web_why(), CERT_WEB_NOT_JOINED);
    st.state = WIFI_CONNECTED;
    CHECK_EQ(cert_web_why(), CERT_WEB_OPEN_NET);
    st.have_pass = 1;
    CHECK_EQ(cert_web_why(), CERT_WEB_NO_PASS);
    st.console_on = 1;
    CHECK_EQ(cert_web_why(), CERT_WEB_NO_PASS);
    st.console_has_pass = 1;
    CHECK_EQ(cert_web_why(), CERT_WEB_READY);
}

/* listens only when all of it is right */
static void when_open(void)
{
    netcon_config(1, PASS);
    turns(3);
    CHECK(!cert_web_up() && !listens);          /* nobody waits */
    cert_web_open();
    CHECK_EQ(cert_web_secs(), 300);
    netcon_poll(0);
    CHECK(!cert_web_up());                      /* no address */
    st.have_pass = 0;
    turns(2);
    CHECK(!cert_web_up() && !listens);          /* an open network */
    st.have_pass = 1;
    netcon_config(1, "");
    turns(2);
    CHECK(!cert_web_up() && !listens);          /* no password */
    netcon_config(0, PASS);
    turns(2);
    CHECK(!cert_web_up() && !listens);          /* CONSOLE=OFF */
    netcon_config(1, PASS);
    turns(2);
    CHECK(cert_web_up() && listens == 1);
    cert_web_close();
    turns(2);
    CHECK(cert_web_up());                       /* some seconds more, to answer */
    host_rtos_ticks += pdMS_TO_TICKS(LINGER_MS);
    turns(2);
    CHECK(!cert_web_up());
}

static void page(void)
{
    struct sock *s = ask("GET /cert HTTP/1.1\r\nHost: 192.168.1.50\r\nAccept-Encoding: gzip\r\n\r\n", 0, 0, 0);

    CHECK_EQ(done(s), 200);
    CHECK(strstr(s->out, "THE PAGE") && strstr(s->out, "no-store") && strstr(s->out, "X-Frame-Options: DENY"));
    s = ask("GET / HTTP/1.1\r\nHost: evil.example.com\r\nAccept-Encoding: gzip\r\n\r\n", 0, 0, 0);
    CHECK_EQ(done(s), 403);                     /* a name that is made to point here */
    CHECK(!strstr(s->out, "THE PAGE"));
    CHECK_EQ(done(ask("GET /SHACKBOX/CONFIG HTTP/1.1\r\nHost: 192.168.1.50\r\n\r\n", 0, 0, 0)), 404);
    CHECK_EQ(done(ask("POST /cmd HTTP/1.1\r\nHost: 192.168.1.50\r\n\r\n", 0, 0, 0)), 404);
    CHECK_EQ(done(ask("GET /cert/p12 HTTP/1.1\r\nHost: 192.168.1.50\r\n\r\n", 0, 0, 0)), 404);
    /* a header without an end */
    memset(wire, 'a', REQ_MAX + 100);
    s = ask("GET /", wire, REQ_MAX, 0);
    CHECK_EQ(done(s), 431);
}

static void logins(void)
{
    cookie[0] = 0;
    CHECK_EQ(put(600, 0), 403);                 /* not logged in */
    CHECK_EQ(log_in("horse batterx"), 403);
    CHECK_EQ(log_in(PASS), 429);                 /* the wait after a wrong one, the right one too */
    host_rtos_ticks += pdMS_TO_TICKS(1100);
    CHECK_EQ(log_in("no"), 403);
    host_rtos_ticks += pdMS_TO_TICKS(1100);
    CHECK_EQ(log_in(PASS), 429);                 /* longer now */
    host_rtos_ticks += pdMS_TO_TICKS(1000);
    no_random = -1;
    CHECK_EQ(log_in(PASS), 500);                 /* no random number: no login by a guessable one */
    no_random = 0;
    CHECK_EQ(log_in(PASS), 204);
    CHECK(cookie[0]);
    GONE();
    /* a cookie of the wrong value, and one letter off */
    CHECK_EQ(done(upload("192.168.1.50", "http://192.168.1.50",
                         "Cookie: sbxauth=00000000000000000000000000000000\r\n", "Content-Length: 600\r\n", 600, 0)), 403);
    CHECK(!cert_web_held(0, 0));
    /* one too long never reaches the check */
    CHECK_EQ(done(ask("POST /login HTTP/1.1\r\nHost: 192.168.1.50\r\nContent-Length: 5000\r\n\r\n", 0, 0, 0)), 413);
}

static void files(void)
{
    static uint8_t got[CERT_RECV_MAX];
    uint32_t n, ip;
    struct sock *a, *b;

    /* the wrong Host, another site's page */
    CHECK_EQ(done(upload("evil.example.com", "http://192.168.1.50", cookie, "Content-Length: 600\r\n", 600, 0)), 403);
    CHECK_EQ(done(upload("192.168.1.50", "http://evil.example.com", cookie, "Content-Length: 600\r\n", 600, 0)), 403);
    CHECK_EQ(done(upload("192.168.1.50", "null", cookie, "Content-Length: 600\r\n", 600, 0)), 403);
    CHECK_EQ(done(ask("POST /cert/p12 HTTP/1.1\r\nHost: 192.168.1.50\r\nSec-Fetch-Site: cross-site\r\n"
                      "Content-Length: 4\r\n\r\n", "abcd", 4, 0)), 403);
    /* no length, none, too much, far too much */
    CHECK_EQ(done(upload("192.168.1.50", "http://192.168.1.50", cookie, "", 0, 0)), 411);
    CHECK_EQ(put(0, 0), 400);
    CHECK_EQ(put(CERT_RECV_MAX + 1, 0), 413);
    CHECK_EQ(done(upload("192.168.1.50", "http://192.168.1.50", cookie, "Content-Length: 99999999999999999999\r\n", 600, 0)),
             413);
    CHECK(!cert_web_held(0, 0) && cert_web_secs() > 0);
    GONE();

    /* cut halfway, and silent halfway: nothing left, and the next is taken */
    a = upload("192.168.1.50", "http://192.168.1.50", cookie, "Content-Length: 3000\r\n", 1500, 0);
    a->gone = 1;
    CHECK_EQ(done(a), 0);
    CHECK(!cert_web_held(0, 0));
    GONE();
    a = upload("192.168.1.50", "http://192.168.1.50", cookie, "Content-Length: 3000\r\n", 1500, 0);
    turns(5);
    CHECK(up_len && a->open);
    /* another at the same time is refused, and does not touch the first */
    b = upload("192.168.1.50", "http://192.168.1.50", cookie, "Content-Length: 600\r\n", 600, 0);
    CHECK_EQ(done(b), 409);
    CHECK_EQ(up_len, 1500);
    host_rtos_ticks += pdMS_TO_TICKS(IDLE_MS);
    CHECK_EQ(done(a), 0);
    GONE();

    /* a whole one, a few bytes at a time, the largest there may be */
    CHECK_EQ(put(CERT_RECV_MAX, 0), 204);
    CHECK(cert_web_held(&n, &ip) && n == CERT_RECV_MAX && ip == 0xC0A80102u);
    CHECK_EQ(cert_web_secs(), 0);
    /* a second one: told so, and the first is as it was */
    file[0] ^= 0xFF;
    CHECK_EQ(put(600, 0), 409);
    file[0] ^= 0xFF;
    CHECK_EQ(cert_web_take(got, sizeof got), CERT_RECV_MAX);
    CHECK(!memcmp(got, file, CERT_RECV_MAX));
    GONE();
    /* taken: the window is shut, the page still answers for a while */
    CHECK_EQ(put(600, 0), 409);
    GONE();
    turns(2);

    cert_web_open();
    CHECK_EQ(put(600, 7), 204);
    CHECK_EQ(cert_web_take(got, 100), 0);       /* more than there is room for: none of it */
    GONE();

    /* one the operator gives up, one that comes as the screen closes */
    cert_web_open();
    CHECK_EQ(put(600, 0), 204);
    cert_web_close();
    GONE();
    cert_web_open();
    a = upload("192.168.1.50", "http://192.168.1.50", cookie, "Content-Length: 3000\r\n", 3000, 0);
    a->n -= 1500;                               /* the rest on its way still */
    turns(4);
    CHECK(up_len > 0 && up_len < 3000);
    cert_web_close();
    a->n += 1500;
    CHECK_EQ(done(a), 409);
    CHECK(!cert_web_held(0, 0));
    GONE();

    /* the five minutes over: refused, though the screen is still there */
    cert_web_open();
    host_rtos_ticks += pdMS_TO_TICKS(CERT_WIN_MS - 1000);
    CHECK_EQ(cert_web_secs(), 1);
    host_rtos_ticks += pdMS_TO_TICKS(1500);
    CHECK_EQ(cert_web_secs(), 0);
    CHECK_EQ(put(600, 0), 409);
    GONE();
    cert_web_close();
}

/* the network goes, the module stops, the password changes */
static void lost(void)
{
    struct sock *a;

    cert_web_open();
    turns(2);
    CHECK_EQ(log_in(PASS), 204);
    a = upload("192.168.1.50", "http://192.168.1.50", cookie, "Content-Length: 3000\r\n", 1500, 0);
    turns(5);
    CHECK(up_len);
    netcon_poll(0);
    CHECK(!a->open && !cert_web_up());
    GONE();
    turns(2);
    CHECK_EQ(put(600, 0), 403);                 /* the login went with it */
    CHECK_EQ(log_in(PASS), 204);
    a = upload("192.168.1.50", "http://192.168.1.50", cookie, "Content-Length: 3000\r\n", 1500, 0);
    turns(5);
    netcon_lost();
    CHECK(!cert_web_up());
    a->open = 0;                                /* (the module's sockets went with it) */
    GONE();
    turns(2);
    CHECK_EQ(log_in(PASS), 204);
    netcon_config(1, "another password");
    CHECK_EQ(put(600, 0), 403);
    CHECK_EQ(log_in(PASS), 403);
    netcon_config(1, PASS);
    cert_web_close();
}

int main(void)
{
    uint32_t x = 99;

    for (unsigned i = 0; i < sizeof file; i++)
        file[i] = (uint8_t)((x = x * 1664525u + 1013904223u) >> 16);
    network();
    when_open();
    cert_web_open();
    turns(2);
    page();
    logins();
    files();
    lost();
    /* what came and what was typed is in no log */
    CHECK(logged_n > 0);
    CHECK(!strstr(logged, "horse") && !strstr(logged, "sbxauth") && !in(logged, sizeof logged, file, 8));
    return check_done("test_cert_web");
}
