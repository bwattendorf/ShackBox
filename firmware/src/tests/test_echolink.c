/* app/echolink.c: the card's file and the gate. Made-up calls. */
#include <string.h>
#include "host.h"
#include "echolink.h"

int main(void)
{
    static struct el_cfg c, d;
    char t[1024], call[EL_CALL];
    int n;

    /* as delivered: OFF, nothing set, the test server to call */
    el_cfg_default(&c);
    CHECK(!c.on && !c.pw[0] && !c.call[0] && c.port == 5200 && c.n_fav == 1);
    CHECK_STR(c.fav[0], EL_ECHOTEST);
    CHECK_EQ(el_gate(&c, "Q9ABC", 1), EL_OFF);
    /* what it needs, in order */
    c.on = 1;
    CHECK_EQ(el_gate(&c, "", 1), EL_NO_CALL);
    CHECK_EQ(el_gate(&c, 0, 1), EL_NO_CALL);
    CHECK_EQ(el_gate(&c, "Q9ABC-L", 1), EL_LINK_CALL);
    CHECK_EQ(el_gate(&c, "q9abc-r", 1), EL_LINK_CALL);
    CHECK_EQ(el_gate(&c, "*Q9ABC*", 1), EL_LINK_CALL);
    CHECK_EQ(el_gate(&c, "Q9ABC", 1), EL_NO_PASSWORD);
    strcpy(c.pw, "made up 1=2");
    CHECK_EQ(el_gate(&c, "Q9ABC", 0), EL_NO_WIFI);
    CHECK_EQ(el_gate(&c, "Q9ABC", 1), EL_READY);
    strcpy(c.call, "Q9XYZ-L");                  /* the file's goes before My Station's */
    CHECK_EQ(el_gate(&c, "Q9ABC", 1), EL_LINK_CALL);
    strcpy(c.call, "Q9XYZ");
    for (int b = -1; b <= EL_NO_WIFI + 1; b++)
        CHECK(el_block_text((enum el_block)b)[0] != 0);

    /* call signs */
    CHECK(el_call(" q1demo-r ", call));
    CHECK_STR(call, "Q1DEMO-R");
    CHECK(el_call("*DEMO*", call) && !el_call("", call) && !el_call("12345", call) && !el_call("Q9", call));
    CHECK(!el_call("Q9ABC;x", call) && !call[0] && !el_call("QQQQQQQQQQQQQQQQ", call));

    /* the file, out and in again */
    strcpy(c.name, "Jo");
    strcpy(c.place, "RV, New England");
    strcpy(c.host, "dir.example.net");
    c.port = 5201;
    el_fav_add(&c, "q1demo-r");
    n = el_cfg_write(&c, t, sizeof t, 0);
    CHECK(n > 0 && n == (int)strlen(t));
    CHECK_EQ(el_cfg_parse(&d, t, n), 0);
    CHECK(d.on && d.port == 5201 && d.n_fav == 2);
    CHECK_STR(d.call, c.call);
    CHECK_STR(d.name, c.name);
    CHECK_STR(d.place, c.place);
    CHECK_STR(d.host, c.host);
    CHECK_STR(d.pw, c.pw);
    CHECK_STR(d.fav[0], "Q1DEMO-R");
    CHECK_STR(d.fav[1], EL_ECHOTEST);
    /* the password under stars */
    CHECK(el_cfg_write(&c, t, sizeof t, 1) == n);
    CHECK(strstr(t, "PASSWORD=***********\n") && !strstr(t, "made up"));
    for (int s = 0; s < n + 1; s++)             /* never past its end, never half a file */
        CHECK_EQ(el_cfg_write(&c, t, s, 0), -1);
    CHECK_EQ(el_cfg_write(&c, t, n + 1, 0), n);

    /* damaged lines are counted and harmless; nothing turns it on by accident */
    strcpy(t, "\r\n# x\r\nON=2\nON\nCALL=no good\nPORT=0\nPORT=99999\nFAV=\nWHAT=1\n on = 1 \r\nName = Jo \r\n");
    CHECK_EQ(el_cfg_parse(&d, t, (int)strlen(t)), 7);
    CHECK(d.on && !d.call[0] && d.port == 5200 && !d.n_fav);
    CHECK_STR(d.name, "Jo");
    memset(t, 'x', 100);
    memcpy(t, "PASSWORD=", 9);
    CHECK_EQ(el_cfg_parse(&d, t, 100), 1);      /* too long: none, not half of it */
    CHECK(!d.pw[0]);
    CHECK_EQ(el_cfg_parse(&d, 0, 0), 0);
    CHECK(!d.on && !d.n_fav);

    /* favorites: the last called first, no doubles, the oldest falls off */
    el_cfg_default(&d);
    for (int i = 0; i < 9; i++) {
        char f[] = "Q0AAA";
        f[4] = (char)('A' + i);
        el_fav_add(&d, f);
    }
    CHECK_EQ(d.n_fav, EL_FAVS);
    CHECK_STR(d.fav[0], "Q0AAI");
    CHECK_STR(d.fav[EL_FAVS - 1], "Q0AAD");
    el_fav_add(&d, "Q0AAF");
    CHECK_EQ(d.n_fav, EL_FAVS);
    CHECK_STR(d.fav[0], "Q0AAF");
    CHECK_STR(d.fav[1], "Q0AAI");
    CHECK_STR(d.fav[EL_FAVS - 1], "Q0AAD");
    el_fav_add(&d, "?");
    CHECK_STR(d.fav[0], "Q0AAF");

    /* anything at all */
    for (uint32_t i = 0, x = 1; i < 20000; i++) {
        for (int k = 0; k < 64; k++) {
            x = x * 1103515245u + 12345u;
            t[k] = (char)(x >> 16);
            if (!(x >> 28))
                memcpy(t + k, "\nFAV=", k < 58 ? 5 : 1), k += 4;
        }
        el_cfg_parse(&d, t, 64);
        CHECK(d.n_fav >= 0 && d.n_fav <= EL_FAVS);
    }
    return check_done("test_echolink");
}
