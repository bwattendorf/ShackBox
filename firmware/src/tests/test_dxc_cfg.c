/* dxc_cfg.c: the DX CLUSTER app's DXC.TXT settings — parsing, defaults,
 * the host guard, and round-tripping through the writer. Pure text, no
 * I/O. */
#include "host.h"
#include "../apps/dxc/dxc_cfg.c"

static void test_defaults(void)
{
    struct dxc_cfg c;

    dxc_cfg_default(&c);
    CHECK_STR(c.host, "");
    CHECK_EQ(c.port, DXC_PORT_DEF);
    CHECK_EQ(c.band_i, 0);
    CHECK_EQ(c.mode_i, 0);
    CHECK_EQ(c.cont_i, 0);
    CHECK_EQ(c.need, 0);
    CHECK_EQ(c.spotme, 0);              /* SPOT ME: only when turned on */
    /* an empty or absent file leaves the defaults and reports "no host" */
    CHECK_EQ(dxc_cfg_parse("", 0, &c), 0);
    CHECK_STR(c.host, "");
    CHECK_EQ(dxc_cfg_parse(0, 0, &c), 0);
}

static void test_parse(void)
{
    static const char s[] =
        "# ShackBox DX cluster\n"
        "HOST=dxc.example.net\n"
        "PORT=7373\n"
        "BAND=5\n"
        "MODE=3\n"
        "CONT=2\n"
        "NEED=1\n";
    struct dxc_cfg c;

    CHECK_EQ(dxc_cfg_parse(s, (int)sizeof s - 1, &c), 1);
    CHECK_STR(c.host, "dxc.example.net");
    CHECK_EQ(c.port, 7373);
    CHECK_EQ(c.band_i, 5);
    CHECK_EQ(c.mode_i, 3);
    CHECK_EQ(c.cont_i, 2);
    CHECK_EQ(c.need, 1);
}

static void test_parse_robust(void)
{
    struct dxc_cfg c;
    /* upper/lower keys, CRLF, spaces, a blank line, an unknown key, a
     * missing '\n' on the last line, a bad port and bad numbers */
    static const char s[] =
        "host =  DXC.EXAMPLE.NET \r\n"
        "\r\n"
        "junk=42\r\n"
        "port=abc\r\n"
        "band=99\r\n"          /* capped at 63 */
        "need=7\r\n"           /* only 0/1 */
        "MODE=4";              /* no trailing newline */

    CHECK_EQ(dxc_cfg_parse(s, (int)sizeof s - 1, &c), 1);
    CHECK_STR(c.host, "dxc.example.net");   /* trimmed and lower-cased */
    CHECK_EQ(c.port, DXC_PORT_DEF);          /* "abc" -> default */
    CHECK_EQ(c.band_i, 63);
    CHECK_EQ(c.need, 1);
    CHECK_EQ(c.mode_i, 4);

    /* a bad host keeps empty and reports "no host" */
    CHECK_EQ(dxc_cfg_parse("HOST=bad host name\n", 18, &c), 0);
    CHECK_STR(c.host, "");
    CHECK_EQ(dxc_cfg_parse("HOST=\n", 6, &c), 0);
}

static void test_host_ok(void)
{
    char longname[DXC_HOST_MAX + 5];

    CHECK_EQ(dxc_cfg_host_ok("dxc.example.net"), 1);
    CHECK_EQ(dxc_cfg_host_ok("W1NR-7.example-cluster.org"), 1);
    CHECK_EQ(dxc_cfg_host_ok("localhost"), 1);
    CHECK_EQ(dxc_cfg_host_ok(""), 0);
    CHECK_EQ(dxc_cfg_host_ok("bad host"), 0);      /* a space */
    CHECK_EQ(dxc_cfg_host_ok("a_b"), 0);           /* underscore not allowed */
    CHECK_EQ(dxc_cfg_host_ok("1.2.3.4"), 1);       /* an IP is fine */
    CHECK_EQ(dxc_cfg_host_ok("..--.."), 0);        /* no letter or digit */
    CHECK_EQ(dxc_cfg_host_ok(0), 0);
    for (int i = 0; i < (int)sizeof longname - 1; i++)
        longname[i] = 'a';
    longname[sizeof longname - 1] = 0;
    CHECK_EQ(dxc_cfg_host_ok(longname), 0);        /* too long */
}

static void test_round_trip(void)
{
    struct dxc_cfg a, b;
    char buf[256];
    int n;

    dxc_cfg_default(&a);
    for (int i = 0; i < (int)sizeof "dxc.example.net"; i++)
        a.host[i] = "dxc.example.net"[i];
    a.port = 8000;
    a.band_i = 9;
    a.mode_i = 1;
    a.cont_i = 4;
    a.need = 1;
    n = dxc_cfg_format(&a, buf, sizeof buf);
    CHECK(n > 0);
    CHECK_EQ(dxc_cfg_parse(buf, n, &b), 1);
    CHECK_STR(b.host, a.host);
    CHECK_EQ(b.port, a.port);
    CHECK_EQ(b.band_i, a.band_i);
    CHECK_EQ(b.mode_i, a.mode_i);
    CHECK_EQ(b.cont_i, a.cont_i);
    CHECK_EQ(b.need, a.need);
    /* a buffer too small writes nothing */
    CHECK_EQ(dxc_cfg_format(&a, buf, 4), 0);
}

int main(void)
{
    test_defaults();
    test_parse();
    test_parse_robust();
    test_host_ok();
    test_round_trip();
    return check_done("test_dxc_cfg");
}
