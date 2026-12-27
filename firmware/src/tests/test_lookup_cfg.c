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

int main(void)
{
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
