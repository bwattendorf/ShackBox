/* web_enc.c: which Accept-Encoding values take the gzip-compressed pages
 * (RFC 9110, 12.5.3): the browsers' own, q=0 refusing, "*", names with
 * something before or after, and the line's end as the value's end. */
#include "host.h"
#include "web_enc.h"

static void test_browsers(void)
{
    CHECK_EQ(web_takes_gzip("gzip, deflate, br, zstd\r\n"), 1);     /* Chrome, Firefox */
    CHECK_EQ(web_takes_gzip("gzip, deflate, br\r\n"), 1);           /* Safari */
    CHECK_EQ(web_takes_gzip("gzip, deflate"), 1);                   /* Python's urllib3, curl --compressed */
    CHECK_EQ(web_takes_gzip("deflate, gzip"), 1);
    CHECK_EQ(web_takes_gzip("GZip"), 1);
    CHECK_EQ(web_takes_gzip("x-gzip"), 1);
    CHECK_EQ(web_takes_gzip(" gzip ; q=0.5 "), 1);
    CHECK_EQ(web_takes_gzip("gzip;q=1.0"), 1);
    CHECK_EQ(web_takes_gzip("gzip;q=0.001"), 1);
}

static void test_refused(void)
{
    CHECK_EQ(web_takes_gzip(0), 0);                     /* no header: curl, wget without options */
    CHECK_EQ(web_takes_gzip(""), 0);
    CHECK_EQ(web_takes_gzip("\r\n"), 0);
    CHECK_EQ(web_takes_gzip("identity"), 0);
    CHECK_EQ(web_takes_gzip("deflate, br"), 0);
    CHECK_EQ(web_takes_gzip("gzip;q=0"), 0);
    CHECK_EQ(web_takes_gzip("gzip; q = 0.000"), 0);
    CHECK_EQ(web_takes_gzip("gzip;Q=0."), 0);
    CHECK_EQ(web_takes_gzip("br, gzip;q=0"), 0);
    CHECK_EQ(web_takes_gzip("gzipx, xgzip, gzi"), 0);   /* names that only look like it */
    CHECK_EQ(web_takes_gzip("br\r\nX-Other: gzip\r\n"), 0); /* the next header is not this one */
}

static void test_any(void)
{
    CHECK_EQ(web_takes_gzip("*"), 1);
    CHECK_EQ(web_takes_gzip("br, *;q=0.1"), 1);
    CHECK_EQ(web_takes_gzip("*;q=0"), 0);
    CHECK_EQ(web_takes_gzip("gzip;q=0, *"), 0);         /* named: that wins over "*" */
    CHECK_EQ(web_takes_gzip("*;q=0, gzip"), 1);
}

int main(void)
{
    test_browsers();
    test_refused();
    test_any();
    return check_done("web_enc");
}
