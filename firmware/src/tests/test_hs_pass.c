/* Which server a DMR password is for (app/hs_pass.c), through the ways the
 * operator changes it: SETUP's fields (hs_set.c), a NET VOICE room
 * (net_voice.c). Made-up servers and passwords. */
#include "host.h"
#include "lib.h"
#include "hs_core.h"
#include "hs_set.h"
#include "net_voice.h"
#include "hs_pass.h"

static struct settings s;
static struct hs_pass_got g;

static void old_file(int net, const char *host, const char *pass)
{
    memset(&s, 0, sizeof s);
    s.hsx_net = (uint8_t)net;
    memcpy(s.hsx_host, host, strlen(host));
    memcpy(s.hsx_pass, pass, strlen(pass));
}

static const char *pick(const char *own, const char *card)
{
    hs_pass_pick(&s, 0, own, card, &g);
    CHECK_EQ(g.pass[0] == 0, g.why[0] != 0);            /* none is always said why */
    CHECK_EQ(g.pass[0] == 0, g.from == PWF_NONE);
    return g.pass;
}

static void server(const char *h) { CHECK(!hs_set_field(&s, HSF_SERVER, h)); }
static void port(const char *p) { CHECK(!hs_set_field(&s, HSF_PORT, p)); }
/* a login with the password pick() gave is sent: 1 it goes */
static int sent(void)
{
    int changed, ok = hs_pass_sending(&s, g.srv, g.from, &changed);

    CHECK_EQ(changed, ok && g.bind);
    return ok;
}
static void net_to(int net)
{
    for (int i = 0; i < 6 && s.hsx_net != net; i++)
        hs_set_next(&s, HSF_NET);
    CHECK_EQ(s.hsx_net, net);
}

/* a file of before works as it is, whatever is in it */
static void as_before(void)
{
    old_file(HSN_DMR, "one.example.net", "typed");
    CHECK_STR(pick(0, 0), "typed");
    CHECK_EQ(g.from, PWF_TYPED);
    CHECK_STR(pick(0, "card"), "card");         /* the card's in place of SETUP's */
    CHECK_EQ(g.from, PWF_CARD);
    CHECK_STR(pick("ownpw", "card"), "ownpw");
    CHECK_EQ(g.from, PWF_OWN);
    CHECK_STR(pick("", "card"), "");            /* a bad line: no login, not another password */
    CHECK_STR(pick(0, ""), "");
    CHECK_STR(g.why, hs_pass_no_pass);
    old_file(HSN_DMR, "one.example.net", "");
    CHECK_STR(pick(0, 0), "");
    CHECK_STR(g.why, "no DMR network password");
    /* under 4 characters the log could not hide it: not used, wherever it
       is from, and the page says so */
    for (int i = 0; i < 3; i++) {
        old_file(HSN_DMR, "one.example.net", "abc");
        CHECK_STR(pick(i == 0 ? "a" : 0, i == 1 ? "ab" : 0), "");
        CHECK_EQ(g.from, PWF_NONE);
        CHECK_EQ(g.bind, 0);
        CHECK_STR(g.why, "the password has under 4 characters");
    }
    old_file(HSN_DMR, "one.example.net", "abcd");
    CHECK_STR(pick(0, 0), "abcd");
    /* all 24 bytes used, no NUL */
    old_file(HSN_DMR, "one.example.net", "abcdefghijklmnopqrstuvwx");
    CHECK_STR(pick(0, 0), "abcdefghijklmnopqrstuvwx");
    /* on D-STAR, with the DMR server still in SERVER */
    old_file(0, "one.example.net", "typed");
    net_to(HSN_DMR);
    CHECK_STR(pick(0, 0), "typed");
    /* once round NET and back, and only then another server */
    net_to(HSN_YSF);
    net_to(HSN_DMR);
    CHECK_STR(pick(0, "card"), "card");
    CHECK_STR(pick(0, 0), "typed");
    server("two.example.net");
    CHECK_STR(pick(0, "card"), "");
}

/* the server changed: neither goes to the new one; back, both are good */
static void moved(void)
{
    for (int bound = 0; bound < 2; bound++) {
        old_file(HSN_DMR, "one.example.net", "typed");
        if (bound) {
            int ch;

            CHECK(hs_pass_sending(&s, hs_pass_server("ONE.example.net", 0), PWF_TYPED, &ch));
            CHECK_EQ(ch, 1);
            CHECK(hs_pass_sending(&s, hs_pass_server("one.example.net", 62031), PWF_CARD, &ch));
            CHECK_EQ(ch, 1);
            CHECK(hs_pass_sending(&s, hs_pass_server("one.example.net", 0), PWF_CARD, &ch));
            CHECK_EQ(ch, 0);
            CHECK(!hs_pass_sending(&s, hs_pass_server("two.example.net", 0), PWF_CARD, &ch));
            CHECK(!hs_pass_sending(&s, hs_pass_server("one.example.net", 5000), PWF_TYPED, &ch));
            CHECK_EQ(ch, 0);
        }
        server("two.example.net");
        CHECK_STR(pick(0, 0), "");
        CHECK_STR(g.why, "no password for this server");
        CHECK_STR(pick(0, "card"), "");
        CHECK_STR(pick("ownpw", "card"), "ownpw");      /* its own line: always */
        server("three.example.net");
        CHECK_STR(pick(0, "card"), "");
        server("One.Example.net");
        CHECK_STR(pick(0, 0), "typed");
        CHECK_STR(pick(0, "card"), "card");
        /* typed for the new one: that goes there, the card's still not */
        server("two.example.net");
        CHECK(!hs_set_field(&s, HSF_PASS, "second"));
        CHECK_STR(pick(0, "card"), "second");
        CHECK_EQ(g.from, PWF_TYPED);
        CHECK_EQ(g.bind, 1);
        if (bound) {
            CHECK(sent());
            CHECK_STR(pick(0, "card"), "second");
            CHECK_EQ(g.bind, 0);
        }
        server("one.example.net");
        CHECK_STR(pick(0, "card"), "card");
        CHECK_STR(pick(0, 0), "");
    }
}

static void room(int net, const char *host, const char *r)
{
    struct nv_dest d;

    memset(&d, 0, sizeof d);
    d.net = (uint8_t)net;
    format(d.host, sizeof d.host, "%s", host);
    format(d.room, sizeof d.room, "%s", r);
    CHECK_EQ(nv_dest_set(&s, &d), 0);
}

static void rooms(void)
{
    old_file(HSN_DMR, "one.example.net", "typed");
    room(NV_DMR, "two.example.net", "91");
    CHECK_STR(pick(0, "card"), "");
    room(NV_YSF, "ysf.example.net", "");
    room(NV_DSTAR, "", "XRF012 C");
    room(NV_DMR, "one.example.net", "9990P");
    CHECK_STR(pick(0, "card"), "card");
    CHECK_STR(pick(0, 0), "typed");
}

/* PORT is part of the server: another one at the same name never gets it */
static void ports(void)
{
    for (int card = 0; card < 2; card++) {
        const char *c = card ? "card" : 0, *want = card ? "card" : "typed";

        old_file(HSN_DMR, "one.example.net", card ? "" : "typed");
        port("62031");                          /* its own, said aloud: the same */
        CHECK_STR(pick(0, c), want);
        port("");
        CHECK_STR(pick(0, c), want);
        port("55555");                          /* a file of before: used with 62031 */
        CHECK_STR(pick(0, c), "");
        CHECK_STR(g.why, "no password for this server");
        port("62031");
        CHECK_STR(pick(0, c), want);
        /* a new radio: SERVER, PASSWORD, and only then PORT: nothing sent yet */
        old_file(0, "", "");
        net_to(HSN_DMR);
        server("one.example.net");
        if (!card)
            CHECK(!hs_set_field(&s, HSF_PASS, "typed"));
        port("55555");
        CHECK_STR(pick(0, c), want);
        CHECK(sent());
        port("55556");
        CHECK_STR(pick(0, c), "");
        server("two.example.net");
        port("55555");
        CHECK_STR(pick(0, c), "");
        server("one.example.net");
        CHECK_STR(pick(0, c), want);
        CHECK(sent());
        /* a bare name's port is the list's: not known to be 62031 */
        old_file(HSN_DMR, "BM3102", card ? "" : "typed");
        port("62031");
        CHECK_STR(pick(0, c), "");
    }
    old_file(HSN_DMR, "one.example.net", "typed");
    room(NV_DMR, "one.example.net:55555", "91");
    CHECK_STR(pick(0, "card"), "");
    room(NV_DMR, "one.example.net", "91");
    CHECK_STR(pick(0, "card"), "card");
    CHECK_EQ(hs_pass_server("one.example.net", 0) & 1, 0);
}

/* a new radio: the first DMR server it is sent to has it, taken or not */
static void first(void)
{
    old_file(0, "", "");
    server("ysf.example.net");                  /* tried YSF first */
    net_to(HSN_YSF);
    server("ysf.example.net");
    net_to(HSN_DMR);
    CHECK_STR(pick(0, "card"), "");             /* that is no DMR server */
    CHECK_STR(g.why, "no password for this server");
    server("on.example.net");                   /* a slip of the finger, never sent to */
    CHECK_STR(pick(0, "card"), "card");
    CHECK_EQ(g.bind, 1);
    server("one.example.net");
    CHECK_STR(pick(0, "card"), "card");
    CHECK(sent());
    CHECK_STR(pick(0, "card"), "card");
    CHECK_EQ(g.bind, 0);
    server("two.example.net");
    CHECK_STR(pick(0, "card"), "");
    /* a file of before on YSF: its reflector never gets the DMR password */
    old_file(HSN_YSF, "ysf.example.net", "typed");
    net_to(HSN_DMR);
    CHECK_STR(pick(0, "card"), "");
    server("one.example.net");                  /* whose the typed one was, nobody knows */
    CHECK_STR(pick(0, 0), "");
    CHECK_STR(pick(0, "card"), "card");
    CHECK_EQ(g.bind, 1);
    CHECK(sent());                              /* it refuses it: had it all the same */
    server("two.example.net");
    CHECK_STR(pick(0, "card"), "");
    CHECK(!sent());                             /* (and none is) */
    CHECK(!hs_set_field(&s, HSF_PASS, "typed"));
    CHECK_STR(pick(0, 0), "typed");
    /* PASSWORD typed before any SERVER */
    old_file(HSN_DMR, "", "");
    CHECK(!hs_set_field(&s, HSF_PASS, "typed"));
    server("one.example.net");
    CHECK_STR(pick(0, 0), "typed");
    CHECK(sent());
    server("two.example.net");
    CHECK_STR(pick(0, 0), "");
    /* SERVER moved in the 100 ms between the digest made and sent: it went
       to the old one, whose it is */
    old_file(0, "", "");
    net_to(HSN_DMR);
    server("one.example.net");
    CHECK_STR(pick(0, "card"), "card");
    server("two.example.net");
    CHECK(sent());
    CHECK_STR(pick(0, "card"), "");
    server("one.example.net");
    CHECK_STR(pick(0, "card"), "card");
}

/* networks 2 and 3: their own line or none */
static void others(void)
{
    old_file(HSN_DMR, "one.example.net", "typed");
    for (int link = 1; link < 3; link++) {
        hs_pass_pick(&s, link, 0, "card", &g);
        CHECK_STR(g.pass, "");
        CHECK_STR(g.why, "no password for this network");
        CHECK_EQ(g.from, PWF_NONE);
        hs_pass_pick(&s, link, "ownpw", "card", &g);
        CHECK_STR(g.pass, "ownpw");
    }
}

int main(void)
{
    as_before();
    moved();
    rooms();
    ports();
    first();
    others();
    return check_done("test_hs_pass");
}
