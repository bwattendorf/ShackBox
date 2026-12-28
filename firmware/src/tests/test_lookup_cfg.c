/* app/lookup_cfg.c: LOOKUP.TXT's logins. Made-up ones. */
#include "host.h"
#include "../app/lookup_cfg.c"

static struct lookup_login l;

static int get(const char *t, int svc)
{
    return lookup_cfg_login(t, (int)strlen(t), svc, &l);
}

static int zero(void)
{
    for (unsigned i = 0; i < sizeof l; i++)
        if (((const char *)&l)[i])
            return 0;
    return 1;
}

/* a login typed on the radio into the file */
static void put(void)
{
    char t[LOOKUP_CFG_FILE_MAX + 1] = "# mine\r\nqrz_user = OLD\nNOTE=x\nQRZ_USER=OLD2\nHAMQTH_PASSWORD=h h \nlast";
    struct lookup_login l;
    char small[40] = "NOTE=x\n", was[40];
    int n = (int)strlen(t);

    CHECK_EQ(lookup_cfg_have(t, n), 1 | 8);
    n = lookup_cfg_put(t, n, LOOKUP_CFG_FILE_MAX, 0, 0, " W1AW ");
    CHECK(n > 0);
    t[n] = 0;
    CHECK_STR(t, "# mine\r\nNOTE=x\nHAMQTH_PASSWORD=h h \nlast\r\nQRZ_USER=W1AW\r\n");
    CHECK_EQ(lookup_cfg_login(t, n, 0, &l), 0);
    n = lookup_cfg_put(t, n, LOOKUP_CFG_FILE_MAX, 0, 1, " p=#w ");
    CHECK(n > 0);
    CHECK_EQ(lookup_cfg_login(t, n, 0, &l), 1);
    CHECK_STR(l.user, "W1AW");
    CHECK_STR(l.pass, " p=#w ");        /* a password's blanks are its own */
    CHECK_EQ(lookup_cfg_have(t, n), 1 | 2 | 8);
    n = lookup_cfg_put(t, n, LOOKUP_CFG_FILE_MAX, 1, 0, "w1aw");
    CHECK_EQ(lookup_cfg_login(t, n, 1, &l), 1);
    CHECK_STR(l.pass, "h h ");
    CHECK_EQ(lookup_cfg_have(t, n), 15);
    /* again and again: it does not grow */
    for (int i = 0, was_n = 0; i < 20; i++) {
        n = lookup_cfg_put(t, n, LOOKUP_CFG_FILE_MAX, i & 1, i >> 1 & 1, "same length");
        if (i >= 4)
            CHECK_EQ(n, was_n);
        if (i >= 3)
            was_n = n;
    }
    CHECK_EQ(lookup_cfg_have(t, n), 15);
    /* a new file, and one with a PC editor's mark */
    memset(t, 0, sizeof t);
    n = lookup_cfg_put(t, 0, LOOKUP_CFG_FILE_MAX, 1, 1, "x");
    t[n] = 0;
    CHECK_STR(t, "HAMQTH_PASSWORD=x\r\n");
    memcpy(t, "\xEF\xBB\xBFQRZ_USER=A\n", 14);
    n = lookup_cfg_put(t, 14, LOOKUP_CFG_FILE_MAX, 0, 0, "B");
    t[n] = 0;
    CHECK_STR(t, "\xEF\xBB\xBFQRZ_USER=B\r\n");
    /* refused: the text as it was */
    memcpy(was, small, sizeof was);
    CHECK_EQ(lookup_cfg_put(small, 7, 30, 1, 1, "too long for it"), -1);
    CHECK_EQ(lookup_cfg_put(small, 7, 40, 0, 0, ""), -1);
    CHECK_EQ(lookup_cfg_put(small, 7, 40, 0, 0, "  "), -1);
    CHECK_EQ(lookup_cfg_put(small, 7, 40, 0, 0, "a\nb"), -1);
    CHECK_EQ(lookup_cfg_put(small, 7, 40, 2, 0, "a"), -1);
    CHECK(!memcmp(was, small, sizeof was));
}

int main(void)
{
    put();
    static const char both[] = "# mine\r\nQRZ_USER=Q0TEST\r\nQRZ_PASSWORD=a=b c \r\n\r\nhamqth_user =  q1test \nHamQTH_Password=x";
    char t[300];

    CHECK_EQ(get(both, 0), 1);
    CHECK_STR(l.user, "Q0TEST");
    CHECK_STR(l.pass, "a=b c ");        /* a password is as it is written */
    CHECK_EQ(get(both, 1), 1);          /* any case, blanks round the key, no last line end */
    CHECK_STR(l.user, "q1test");
    CHECK_STR(l.pass, "x");
    CHECK_EQ(get(both, 2), 0);
    CHECK_EQ(get(both, -1), 0);
    CHECK(get("\xEF\xBB\xBFQRZ_USER=A\nQRZ_PASSWORD=B", 0) && l.user[0] == 'A');
    /* no login: nothing half of it kept */
    CHECK(!get("", 0) && zero());
    CHECK(!get("QRZ_USER=Q0TEST\n", 0) && zero());
    CHECK(!get("QRZ_PASSWORD=abc\n", 0) && zero());
    CHECK(!get("QRZ_USER=Q0TEST\nQRZ_PASSWORD=\n", 0) && zero());
    CHECK(!get("QRZ_USERS=Q0TEST\nQRZ_PASSWORD=abc\n", 0) && zero());
    CHECK(!get("#QRZ_USER=Q0TEST\nQRZ_PASSWORD=abc\n", 0) && zero());
    CHECK(!get("QRZ_USER=Q0TEST\nQRZ_PASSWORD=a\tb\n", 0) && zero());
    CHECK(get("QRZ_USER=Q0TEST\nQRZ_PASSWORD=old\nQRZ_PASSWORD=new\n", 0) && !strcmp(l.pass, "new"));
    /* the longest, and one more */
    for (int n = LOOKUP_PASS_MAX; n <= LOOKUP_PASS_MAX + 1; n++) {
        strcpy(t, "QRZ_USER=Q0TEST\nQRZ_PASSWORD=");
        memset(t + strlen(t), 0, 1);
        for (int i = 0, at = (int)strlen(t); i <= n; i++)
            t[at + i] = i < n ? 'p' : 0;
        CHECK_EQ(get(t, 0), n == LOOKUP_PASS_MAX);
    }
    for (int n = 0; n <= (int)sizeof both - 1; n++)     /* cut anywhere */
        (void)lookup_cfg_login(both, n, n & 1, &l);
    return check_done("test_lookup_cfg");
}
