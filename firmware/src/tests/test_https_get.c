/* app/https_get.c: the shared text of an HTTPS GET. The request line and
 * headers come out right (Host without :443, the port otherwise, the
 * User-Agent and an optional Accept, a path that may start "/" or "?",
 * Connection: close), a control character is refused, and the answer's
 * status, body start and Content-Length (case-insensitive, clamped) are
 * read. No connection is opened here. */
#include "host.h"
#include "lib.h"
#include "../app/http_req.c"
#include "../app/https_get.c"

/* a needle in a NUL-terminated haystack */
static int has(const char *hay, const char *needle)
{
    int i, j;

    for (i = 0; hay[i]; i++) {
        for (j = 0; needle[j] && hay[i + j] == needle[j]; j++)
            ;
        if (!needle[j])
            return 1;
    }
    return 0;
}

static void test_build(void)
{
    char out[512];
    int n;

    n = https_get_build(out, sizeof out, "db1.wspr.live", 443, "/?query=SELECT", "ShackBox", 0);
    CHECK(n > 0);
    CHECK(has(out, "GET /?query=SELECT HTTP/1.1\r\n"));
    CHECK(has(out, "Host: db1.wspr.live\r\n"));     /* :443 left out */
    CHECK(has(out, "User-Agent: ShackBox\r\n"));
    CHECK(has(out, "Connection: close\r\n\r\n"));
    CHECK(!has(out, "Accept:"));

    /* a non-default port shows in Host:, an Accept header is added, and a
     * path with no leading slash gets one */
    n = https_get_build(out, sizeof out, "example.org", 8080, "query?x=1", "ShackBox", "application/json");
    CHECK(n > 0);
    CHECK(has(out, "GET /query?x=1 HTTP/1.1\r\n"));
    CHECK(has(out, "Host: example.org:8080\r\n"));
    CHECK(has(out, "Accept: application/json\r\n"));

    /* a control character anywhere is refused */
    CHECK_EQ(https_get_build(out, sizeof out, "bad\r\nhost", 443, "/x", "ShackBox", 0), -1);
    CHECK_EQ(https_get_build(out, sizeof out, "h", 443, "/x\t", "ShackBox", 0), -1);
    CHECK_EQ(https_get_build(out, sizeof out, "h", 443, "/x", "ShackBox", "a\nb"), -1);
    /* too small a buffer */
    CHECK_EQ(https_get_build(out, 10, "db1.wspr.live", 443, "/?query=SELECT", "ShackBox", 0), -1);
    /* bad arguments */
    CHECK_EQ(https_get_build(0, sizeof out, "h", 443, "/x", "ShackBox", 0), -1);
    CHECK_EQ(https_get_build(out, sizeof out, "h", 443, 0, "ShackBox", 0), -1);
}

static void test_status(void)
{
    const char *ok = "HTTP/1.1 200 OK\r\n\r\n";
    const char *nf = "HTTP/1.0 404 Not Found\r\n\r\n";

    CHECK_EQ(https_get_status(ok, (int)strlen(ok)), 200);
    CHECK_EQ(https_get_status(nf, (int)strlen(nf)), 404);
    CHECK_EQ(https_get_status("HTTP/1.1 2", 10), -1);   /* not enough yet */
    CHECK_EQ(https_get_status("garbage here", 12), -1);
}

static void test_body_and_length(void)
{
    const char *r1 =
        "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 1234\r\n\r\nthe body starts here";
    const char *r2 = "HTTP/1.1 200 OK\r\ncontent-length: 42\r\n\r\nbody";    /* lower-case name */
    const char *r3 = "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\nbody";     /* no length: to the close */
    const char *partial = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n";       /* no blank line yet */
    int off;

    off = https_get_body_offset(r1, (int)strlen(r1));
    CHECK(off > 0);
    CHECK_EQ(strcmp(r1 + off, "the body starts here"), 0);
    CHECK_EQ(https_get_content_length(r1, off, 100000), 1234);

    off = https_get_body_offset(r2, (int)strlen(r2));
    CHECK_EQ(https_get_content_length(r2, off, 100000), 42);

    off = https_get_body_offset(r3, (int)strlen(r3));
    CHECK(off > 0);
    CHECK_EQ(https_get_content_length(r3, off, 100000), -1);     /* none: read to close */

    /* the blank line has not arrived */
    CHECK_EQ(https_get_body_offset(partial, (int)strlen(partial)), -1);

    /* a length past the cap clamps, not overflows */
    {
        const char *big = "HTTP/1.1 200 OK\r\nContent-Length: 999999999999\r\n\r\n";
        int o = https_get_body_offset(big, (int)strlen(big));

        CHECK_EQ(https_get_content_length(big, o, 65536), 65536);
    }
}

int main(void)
{
    test_build();
    test_status();
    test_body_and_length();
    return check_done("test_https_get");
}
