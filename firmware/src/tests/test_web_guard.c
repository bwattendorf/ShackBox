/* web_guard.c: the Host a browser sends for the radio (and a DNS
 * rebinding's), its own page's requests against another site's
 * (Sec-Fetch-Site, Origin), the password compared, and an HTTP request
 * sent to the console's port. */
#include "host.h"
#include "web_guard.h"

static void test_host(void)
{
    CHECK_EQ(web_guard_host_ok(0), 1);                          /* HTTP/1.0, a tool */
    CHECK_EQ(web_guard_host_ok("192.168.1.50\r\n"), 1);
    CHECK_EQ(web_guard_host_ok("192.168.4.1"), 1);              /* its own access point */
    CHECK_EQ(web_guard_host_ok("10.0.0.5:80\r\n"), 1);
    CHECK_EQ(web_guard_host_ok("IC705.local\r\n"), 1);
    CHECK_EQ(web_guard_host_ok("ic705.LOCAL.\r\n"), 1);
    CHECK_EQ(web_guard_host_ok("shack-radio.local:80"), 1);
    CHECK_EQ(web_guard_host_ok("ic705\r\n"), 1);                /* the router's DNS name */
    CHECK_EQ(web_guard_host_ok("ic705.lan\r\n"), 1);
    CHECK_EQ(web_guard_host_ok("ic705.home.arpa\r\n"), 1);
    CHECK_EQ(web_guard_host_ok("IC705.LocalDomain"), 1);
    CHECK_EQ(web_guard_host_ok("ic705.evil.example"), 0);
    CHECK_EQ(web_guard_host_ok("evil.lan.example"), 0);
    CHECK_EQ(web_guard_host_ok("x..local"), 0);
    /* DNS rebinding: a site's name pointed at the radio */
    CHECK_EQ(web_guard_host_ok("evil.example\r\n"), 0);
    CHECK_EQ(web_guard_host_ok("rebind.evil.example:80"), 0);
    CHECK_EQ(web_guard_host_ok("192.168.1.50.nip.io"), 0);
    CHECK_EQ(web_guard_host_ok("local"), 1);                    /* one label: as "ic705" */
    CHECK_EQ(web_guard_host_ok(".local"), 0);
    CHECK_EQ(web_guard_host_ok("evil.local.example"), 0);
    CHECK_EQ(web_guard_host_ok("1.2.3.4.5"), 0);
    CHECK_EQ(web_guard_host_ok("256.1.1.1"), 0);
    CHECK_EQ(web_guard_host_ok("[::1]"), 0);
    CHECK_EQ(web_guard_host_ok(""), 0);
    CHECK_EQ(web_guard_host_ok("\r\n"), 0);
    CHECK_EQ(web_guard_host_ok("a b.local"), 0);
}

static void test_origin(void)
{
    /* tools: neither header */
    CHECK_EQ(web_guard_same_origin("192.168.1.50\r\n", 0, 0), 1);
    /* the radio's own page */
    CHECK_EQ(web_guard_same_origin("192.168.1.50\r\n", "http://192.168.1.50\r\n", "same-origin\r\n"), 1);
    CHECK_EQ(web_guard_same_origin("ic705.local\r\n", "http://IC705.local\r\n", 0), 1);
    CHECK_EQ(web_guard_same_origin("ic705.local\r\n", 0, "same-origin\r\n"), 1);   /* a GET: no Origin */
    CHECK_EQ(web_guard_same_origin("ic705.local\r\n", 0, "none\r\n"), 1);          /* typed in */
    CHECK_EQ(web_guard_same_origin("10.0.0.5:8080\r\n", "http://10.0.0.5:8080\r\n", 0), 1);
    /* another site's page: a POST to /type, /kbd/keys, /ptt/..., a GET of /audio */
    CHECK_EQ(web_guard_same_origin("192.168.1.50\r\n", "http://evil.example\r\n", 0), 0);
    CHECK_EQ(web_guard_same_origin("192.168.1.50\r\n", "https://evil.example\r\n", "cross-site\r\n"), 0);
    CHECK_EQ(web_guard_same_origin("192.168.1.50\r\n", 0, "cross-site\r\n"), 0);
    CHECK_EQ(web_guard_same_origin("ic705.local\r\n", 0, "same-site\r\n"), 0);     /* other.local */
    CHECK_EQ(web_guard_same_origin("192.168.1.50\r\n", "null\r\n", 0), 0);         /* a sandboxed frame */
    CHECK_EQ(web_guard_same_origin("192.168.1.50\r\n", "http://192.168.1.51\r\n", 0), 0);
    CHECK_EQ(web_guard_same_origin("192.168.1.50\r\n", "http://192.168.1.50:81\r\n", 0), 0);
    CHECK_EQ(web_guard_same_origin("192.168.1.50\r\n", "http://192.168.1.5\r\n", 0), 0);
    CHECK_EQ(web_guard_same_origin("192.168.1.5\r\n", "http://192.168.1.50\r\n", 0), 0);
    CHECK_EQ(web_guard_same_origin(0, "http://192.168.1.50\r\n", 0), 0);
    CHECK_EQ(web_guard_same_origin("192.168.1.50\r\n", "http://192.168.1.50\r\n", "cross-site\r\n"), 0);
}

static void test_secret(void)
{
    CHECK_EQ(web_guard_secret_eq("hunter22", "hunter22"), 1);
    CHECK_EQ(web_guard_secret_eq("hunter2", "hunter22"), 0);
    CHECK_EQ(web_guard_secret_eq("hunter222", "hunter22"), 0);
    CHECK_EQ(web_guard_secret_eq("Hunter22", "hunter22"), 0);
    CHECK_EQ(web_guard_secret_eq("hunter23", "hunter22"), 0);
    CHECK_EQ(web_guard_secret_eq("", "hunter22"), 0);
    CHECK_EQ(web_guard_secret_eq("x", ""), 0);
    CHECK_EQ(web_guard_secret_eq("", ""), 1);
    /* no console password: the web page's data and port 7050 closed */
    CHECK_EQ(web_guard_open(""), 0);
    CHECK_EQ(web_guard_open(0), 0);
    CHECK_EQ(web_guard_open("hunter22"), 1);
}

static void test_http_line(void)
{
    static const char post[] = "POST / HTTP/1.1\r\nHost: 192.168.1.50:7050\r\n\r\nrm APP.BIN\n";
    static const char get[] = "GET /favicon.ico HTTP/1.1\r\n";

    CHECK_EQ(web_guard_http_line(post, (int)sizeof post - 1), 1);
    CHECK_EQ(web_guard_http_line(get, (int)sizeof get - 1), 1);
    CHECK_EQ(web_guard_http_line("OPTIONS * HTTP/1.1\r\n", 20), 1);
    /* the console's own lines */
    CHECK_EQ(web_guard_http_line("get LOG.TXT\r\n", 13), 0);
    CHECK_EQ(web_guard_http_line("GET LOG.TXT\r\n", 13), 0);
    CHECK_EQ(web_guard_http_line("put APP.BIN 100 abcd\n", 21), 0);
    CHECK_EQ(web_guard_http_line("info\n", 5), 0);
    CHECK_EQ(web_guard_http_line("GET ", 4), 0);
    CHECK_EQ(web_guard_http_line("GET\nx HTTP/1.1", 14), 0);
    CHECK_EQ(web_guard_http_line("", 0), 0);
}

/* 1 if @a and @b are the same NUL-ended string */
static int streq(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

static void test_cookie(void)
{
    char v[40];

    CHECK_EQ(web_guard_cookie("sbxauth=abc123", "sbxauth", v, sizeof v), 1);
    CHECK(streq(v, "abc123"));
    CHECK_EQ(web_guard_cookie("a=1; sbxauth=deadbeef; b=2", "sbxauth", v, sizeof v), 1);
    CHECK(streq(v, "deadbeef"));
    CHECK_EQ(web_guard_cookie("a=1;sbxauth=tok;b=2", "sbxauth", v, sizeof v), 1);
    CHECK(streq(v, "tok"));
    /* the value runs to the next ';' or the line's end */
    CHECK_EQ(web_guard_cookie("sbxauth=tok\r\nOther: x", "sbxauth", v, sizeof v), 1);
    CHECK(streq(v, "tok"));
    /* the name is matched whole: not a prefix or a suffix of another */
    CHECK_EQ(web_guard_cookie("notsbxauth=x; sbxauth=y", "sbxauth", v, sizeof v), 1);
    CHECK(streq(v, "y"));
    CHECK_EQ(web_guard_cookie("sbxauthX=1; sbxauth=z", "sbxauth", v, sizeof v), 1);
    CHECK(streq(v, "z"));
    CHECK_EQ(web_guard_cookie("xsbxauth=1; sbxauth=w", "sbxauth", v, sizeof v), 1);
    CHECK(streq(v, "w"));
    /* not there */
    v[0] = 'Z';
    CHECK_EQ(web_guard_cookie("a=1; b=2", "sbxauth", v, sizeof v), 0);
    CHECK_EQ(v[0], 0);                                   /* left a NUL */
    CHECK_EQ(web_guard_cookie(0, "sbxauth", v, sizeof v), 0);
    CHECK_EQ(web_guard_cookie("", "sbxauth", v, sizeof v), 0);
    CHECK_EQ(web_guard_cookie("sbxauth=", "sbxauth", v, sizeof v), 1);
    CHECK_EQ(v[0], 0);                                   /* an empty value */
    /* too long for the buffer: refused whole, never a partial token */
    char small[4];
    CHECK_EQ(web_guard_cookie("sbxauth=toolong", "sbxauth", small, sizeof small), 0);
    CHECK_EQ(small[0], 0);
    CHECK_EQ(web_guard_cookie("sbxauth=abc", "sbxauth", small, sizeof small), 1);
    CHECK(streq(small, "abc"));
}

int main(void)
{
    test_host();
    test_origin();
    test_secret();
    test_http_line();
    test_cookie();
    return check_done("web_guard");
}
