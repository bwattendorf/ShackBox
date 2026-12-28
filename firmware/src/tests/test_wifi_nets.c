/* wifi/wifi_nets.c: the saved networks: kept, changed, forgotten, picked,
 * through WIFI.TXT and back. Made-up names and passwords. */
#include <string.h>
#include <stdio.h>
#include "host.h"
#include "wifi_nets.h"

static struct wifi_nets a, b;

static void reads(struct wifi_nets *l, char *text)
{
    memset(l, 0, sizeof *l);
    for (char *p = text; *p;) {
        char *e = strstr(p, "\r\n");

        CHECK(e != 0);
        if (!e)
            return;
        *e = 0;
        CHECK_EQ(wnets_line(l, p), 1);
        p = e + 2;
    }
}

int main(void)
{
    char text[WNETS_TEXT_MAX], name[40], longest[WIFI_PASS_MAX + 2];
    struct wifi_net scan[] = {
        { "Neighbour", -30, 1, 1 }, { "Field", -50, 1, 6 }, { "Cafe", -55, 0, 6 }, { "Home", -60, 1, 11 },
    };
    int n;

    CHECK_EQ(wnets_put(&a, "Home", "home-pass"), 0);
    CHECK_EQ(wnets_put(&a, "Field", "field pass = 1"), 1);
    CHECK_EQ(wnets_put(&a, "Cafe", ""), 2);
    CHECK_EQ(wnets_put(&a, "Home", "new-pass-1"), 0);       /* changed in its place */
    CHECK_EQ(a.n, 3);
    CHECK_STR(a.net[0].pass, "new-pass-1");
    CHECK_EQ(wnets_put(&a, a.net[1].ssid, a.net[1].pass), 1);       /* its own strings: as it was */
    CHECK_STR(a.net[1].ssid, "Field");
    CHECK_STR(a.net[1].pass, "field pass = 1");
    CHECK_EQ(wnets_find(&a, "home"), -1);                   /* a name's case counts */
    CHECK_EQ(wnets_find(&a, ""), -1);
    /* what the file can not carry, or could be taken for another line */
    CHECK_EQ(wnets_put(&a, "", "x"), -1);
    CHECK_EQ(wnets_put(&a, "x\nCONSOLE_PASSWORD=", ""), -1);
    CHECK_EQ(wnets_put(&a, "x", "p\r\nTCI=ON"), -1);
    memset(longest, 'p', sizeof longest);
    longest[WIFI_PASS_MAX + 1] = 0;
    CHECK_EQ(wnets_put(&a, "x", longest), -1);
    CHECK_EQ(wnets_put(&a, "123456789012345678901234567890123", ""), -1);
    CHECK_EQ(a.n, 3);

    /* the strongest one saved; not the one that failed; never by name alone */
    CHECK_EQ(wnets_pick(&a, scan, 4, 0), 1);
    CHECK_EQ(wnets_pick(&a, scan, 4, "Field"), 2);
    CHECK_EQ(wnets_pick(&a, scan, 1, 0), -1);
    CHECK_EQ(wnets_pick(&a, scan, 0, 0), -1);
    scan[1].secure = 0;                                     /* "Field" open: not ours */
    CHECK_EQ(wnets_pick(&a, scan, 4, "Cafe"), 0);
    scan[2].secure = 1;                                     /* "Cafe" asks for a password: not ours */
    CHECK_EQ(wnets_pick(&a, scan, 4, 0), 0);

    /* there and back; the one joined is left out */
    n = wnets_write(&a, "Home", text, sizeof text);
    CHECK(n > 0 && !strstr(text, "Home") && !strstr(text, "new-pass-1"));
    reads(&b, text);
    CHECK_EQ(b.n, 2);
    CHECK_STR(b.net[0].pass, "field pass = 1");
    CHECK_STR(b.net[1].ssid, "Cafe");
    CHECK_STR(b.net[1].pass, "");
    wnets_write(&a, 0, text, sizeof text);
    reads(&b, text);
    CHECK(!memcmp(&a, &b, sizeof a));
    CHECK_EQ(wnets_line(&b, "SSID=Home"), 0);
    CHECK_EQ(wnets_line(&b, "WLAN=ON"), 0);

    /* forgotten: no trace, the others as they were */
    CHECK_EQ(wnets_forget(&a, "Nowhere"), 0);
    CHECK_EQ(wnets_forget(&a, "Home"), 1);
    CHECK_EQ(a.n, 2);
    CHECK_STR(a.net[0].ssid, "Field");
    CHECK_STR(a.net[1].ssid, "Cafe");
    CHECK_EQ(a.net[2].ssid[0], 0);
    for (unsigned i = 0; i < sizeof a.net[2].pass; i++)
        CHECK_EQ(a.net[2].pass[i], 0);

    /* full, every value at its longest: it fits the file's room, and no more goes in */
    memset(&a, 0, sizeof a);
    longest[WIFI_PASS_MAX] = 0;
    for (int i = 0; i < WIFI_NETS_MAX; i++) {
        snprintf(name, sizeof name, "%032d", i);
        CHECK_EQ(wnets_put(&a, name, longest), i);
    }
    CHECK_EQ(wnets_put(&a, "one more", ""), -1);
    CHECK_EQ(wnets_put(&a, name, "changed-1"), WIFI_NETS_MAX - 1);
    CHECK_EQ(wnets_put(&a, name, longest), WIFI_NETS_MAX - 1);
    n = wnets_write(&a, 0, text, sizeof text);
    CHECK(n > 0 && n < WNETS_TEXT_MAX);
    reads(&b, text);
    CHECK(!memcmp(&a, &b, sizeof a));
    n = wnets_write(&a, 0, text, sizeof text);
    CHECK_EQ(wnets_write(&a, 0, text, n), -1);
    CHECK_EQ(wnets_write(&a, 0, text, 1), -1);
    return check_done("test_wifi_nets");
}
