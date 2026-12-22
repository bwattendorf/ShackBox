/* web_sess.c: the web page's login sessions. A token made from random
 * bytes authorises a browser by cookie; a few live at once, each for a
 * while, a new one taking a free slot or the oldest. The console
 * password never travels in a URL (web-audit M1). */
#include "host.h"
#include "web_sess.h"
#include "../wifi/web_sess.c"

/* "sbxauth=<tok>" into @out */
static void mkcookie(char *out, const char *tok)
{
    const char *p = "sbxauth=";
    int n = 0;

    while (*p)
        out[n++] = *p++;
    while (*tok)
        out[n++] = *tok++;
    out[n] = 0;
}

static void test_make_and_check(void)
{
    uint8_t rnd[16];
    char tok[WEB_SESS_TOK_HEX + 1], c[64];

    web_sess_reset();
    CHECK_EQ(web_sess_ok("sbxauth=whatever", 1000), 0);         /* none yet */
    CHECK_EQ(web_sess_ok(0, 1000), 0);

    for (int i = 0; i < 16; i++)
        rnd[i] = 0xAB;
    CHECK_EQ(web_sess_new(rnd, 1000, tok, sizeof tok), 1);
    CHECK_EQ(tok[WEB_SESS_TOK_HEX], 0);                         /* NUL-ended */
    CHECK(tok[WEB_SESS_TOK_HEX - 1] != 0);
    /* 0xAB -> "ab", sixteen times */
    CHECK(tok[0] == 'a' && tok[1] == 'b' && tok[30] == 'a' && tok[31] == 'b');

    mkcookie(c, tok);
    CHECK_EQ(web_sess_ok(c, 1000), 1);
    CHECK_EQ(web_sess_ok("x=1; sbxauth=abababababababababababababababab; y=2", 1000), 1);
    CHECK_EQ(web_sess_ok("sbxauth=00000000000000000000000000000000", 1000), 0);
    CHECK_EQ(web_sess_ok("sbxauth=ababababababababababababababab", 1000), 0);   /* short */
    CHECK_EQ(web_sess_ok("other=ababababababababababababababababab", 1000), 0); /* no name */
}

static void test_expiry(void)
{
    uint8_t rnd[16];
    char tok[WEB_SESS_TOK_HEX + 1], c[64];

    web_sess_reset();
    for (int i = 0; i < 16; i++)
        rnd[i] = 0x10 + i;
    CHECK_EQ(web_sess_new(rnd, 1000, tok, sizeof tok), 1);
    mkcookie(c, tok);
    CHECK_EQ(web_sess_ok(c, 1000), 1);
    CHECK_EQ(web_sess_ok(c, 1000 + WEB_SESS_TTL_MS - 1), 1);
    CHECK_EQ(web_sess_ok(c, 1000 + WEB_SESS_TTL_MS), 0);
    CHECK_EQ(web_sess_ok(c, 1000 + WEB_SESS_TTL_MS + 100), 0);
    /* a reset forgets it even inside its time */
    CHECK_EQ(web_sess_ok(c, 1500), 1);
    web_sess_reset();
    CHECK_EQ(web_sess_ok(c, 1500), 0);
}

static void test_too_small(void)
{
    uint8_t rnd[16] = { 0 };
    char small[WEB_SESS_TOK_HEX];       /* one short of the token + NUL */
    char ok[WEB_SESS_TOK_HEX + 1];

    small[0] = 'Z';
    CHECK_EQ(web_sess_new(rnd, 1, small, (int)sizeof small), 0);
    CHECK_EQ(small[0], 0);
    CHECK_EQ(web_sess_new(rnd, 1, ok, (int)sizeof ok), 1);
}

static void test_capacity(void)
{
    uint8_t rnd[16] = { 0 };
    char tok[5][WEB_SESS_TOK_HEX + 1], c[5][64];

    web_sess_reset();
    /* four made oldest-first; all four live */
    for (int i = 0; i < 4; i++) {
        rnd[0] = (uint8_t)(i + 1);
        CHECK_EQ(web_sess_new(rnd, (uint32_t)(10 + 10 * i), tok[i], sizeof tok[i]), 1);
        mkcookie(c[i], tok[i]);
    }
    for (int i = 0; i < 4; i++)
        CHECK_EQ(web_sess_ok(c[i], 50), 1);
    /* a fifth evicts the oldest (the one made at 10) */
    rnd[0] = 5;
    CHECK_EQ(web_sess_new(rnd, 60, tok[4], sizeof tok[4]), 1);
    mkcookie(c[4], tok[4]);
    CHECK_EQ(web_sess_ok(c[0], 60), 0);                 /* evicted */
    for (int i = 1; i < 5; i++)
        CHECK_EQ(web_sess_ok(c[i], 60), 1);
}

int main(void)
{
    test_make_and_check();
    test_expiry();
    test_too_small();
    test_capacity();
    return check_done("web_sess");
}
