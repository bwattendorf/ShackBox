/* hs_nets.c: the hotspot's second and third networks, HOTSPOT.TXT's NET
 * lines. Servers and talk groups here are made up. */
#include <stdio.h>
#include "host.h"
#include "settings.h"
#include "../app/hs_nets.c"

static struct hs_xnet x[HS_LINK_N];
static struct hs_links ls;
static uint8_t bad[HS_LINK_N];
static struct settings s;

#define READ(t) hs_nets_read(t, (int)strlen(t), x)

static void reads(void)
{
    CHECK_EQ(READ("# notes\r\nNET2 = dmr, tgif.example.net, 62032, tg=31075, Prefix=310, slot=1, OPTIONS=TS1=1,2;PASS\r\n"
                  "net3=YSF,ysf.example.net,42000,DEFAULT\nNET1=PREFIX=91\n"), 3);
    CHECK_EQ(x[1].bad, HSX_OK_LINE);
    CHECK_EQ(x[1].net, HSN_DMR);
    CHECK_STR(x[1].server, "tgif.example.net");
    CHECK_EQ(x[1].port, 62032);
    CHECK_EQ(x[1].tg, 31075);
    CHECK_EQ(x[1].prefix, 310);
    CHECK_EQ(x[1].slot, 1);
    CHECK_STR(x[1].opts, "TS1=1,2;PASS");       /* to the line's end, commas and all */
    CHECK_EQ(x[2].net, HSN_YSF);
    CHECK_EQ(x[2].port, 42000);
    CHECK_EQ(x[2].is_default, 1);
    CHECK_EQ(x[0].bad, HSX_OK_LINE);
    CHECK_EQ(x[0].prefix, 91);
    /* an old file: its lines are nothing of ours */
    CHECK_EQ(READ("DMR_PASSWORD=secret\nDMR_PASSWORD@net2.example.net=NET2=DMR,a\nNETWORK=x\nNET4=DMR,a\nNET=1\n"), 0);
    CHECK_EQ(READ(""), 0);
    /* the last line without its newline; the last of two for one wins */
    CHECK_EQ(READ("NET2=YSF,a.example\nNET2=M17,M17-ABC,MOD=c"), 2);
    CHECK_EQ(x[1].net, HSN_M17);
    CHECK_EQ(x[1].mod, 'C');
    CHECK_EQ(READ("NET2=D-STAR,xrf012,MOD=B,HOST=ref.example.net"), 1);
    CHECK_EQ(x[1].net, HSN_DEXTRA);
    CHECK_STR(x[1].host, "ref.example.net");
    CHECK_EQ(READ("NET2=DMR,a.example,TG=9990p"), 1);
    CHECK_EQ(x[1].tg, 9990 | HSX_TG_PRIVATE);
}

static int why(const char *line)
{
    CHECK_EQ(READ(line), 1);
    return x[1].bad;
}

static void refuses(void)
{
    CHECK_EQ(why("NET2="), HSX_BAD_NET);
    CHECK_EQ(why("NET2=DMR"), HSX_BAD_SERVER);
    CHECK_EQ(why("NET2=DMR,"), HSX_BAD_SERVER);
    CHECK_EQ(why("NET2=TETRA,a.example"), HSX_BAD_NET);
    CHECK_EQ(why("NET2=DMR,a b"), HSX_BAD_SERVER);
    CHECK_EQ(why("NET2=DMR,aaaaaaaaaabbbbbbbbbbccccccccccdddddddddd"), HSX_BAD_SERVER);     /* 40 */
    CHECK_EQ(why("NET2=DMR,aaaaaaaaaabbbbbbbbbbccccccccccddddddddd"), HSX_OK_LINE);         /* 39 */
    CHECK_EQ(why("NET2=DMR,aaaaaaaaaabbbbbbbbbbccccccccccddddddddddeeeeeeeeeeffffffffff"), HSX_BAD_SERVER);
    CHECK_EQ(why("NET2=DMR,a,0"), HSX_BAD_PORT);
    CHECK_EQ(why("NET2=DMR,a,65536"), HSX_BAD_PORT);
    CHECK_EQ(why("NET2=DMR,a,4294967297"), HSX_BAD_PORT);
    CHECK_EQ(why("NET2=DMR,a,TG=0"), HSX_BAD_TG);
    CHECK_EQ(why("NET2=DMR,a,TG=16776416"), HSX_BAD_TG);
    CHECK_EQ(why("NET2=DMR,a,TG=P"), HSX_BAD_TG);
    CHECK_EQ(why("NET2=DMR,a,PREFIX=x"), HSX_BAD_PREFIX);
    CHECK_EQ(why("NET2=M17,a,MOD=1"), HSX_BAD_MOD);
    CHECK_EQ(why("NET2=M17,a,MOD="), HSX_BAD_MOD);
    CHECK_EQ(why("NET2=DMR,a,SLOT=3"), HSX_BAD_WORD);
    CHECK_EQ(why("NET2=DMR,a,PASSWORD=secret"), HSX_BAD_WORD);  /* no password here */
    CHECK_EQ(why("NET2=DMR,a,,TG=1"), HSX_BAD_WORD);
    CHECK_EQ(READ("NET1=DMR,a.example"), 1);                    /* network 1 is SETUP's */
    CHECK_EQ(x[0].bad, HSX_BAD_WORD);
    {   /* options too long, or not text */
        char t[300] = "NET2=DMR,a,OPTIONS=";
        int n = (int)strlen(t), k = (int)sizeof x[1].opts;

        memset(t + n, 'x', (unsigned)k);
        t[n + k - 1] = 0;
        CHECK_EQ(why(t), HSX_OK_LINE);
        t[n + k - 1] = 'x';
        t[n + k] = 0;
        CHECK_EQ(why(t), HSX_BAD_OPTIONS);
        CHECK_EQ(why("NET2=DMR,a,OPTIONS=a\tb"), HSX_BAD_OPTIONS);
    }
    for (int i = 0; i < HSX_BAD_N; i++)
        CHECK(!!hs_xnet_why(i)[0] == (i != HSX_OK_LINE));
    CHECK_STR(hs_xnet_why(99), "?");
}

/* how many run */
static int run(int count, const char *text)
{
    hs_nets_read(text, (int)strlen(text), x);
    return hs_nets_links(&s, x, count, &ls, bad);
}

static void together(void)
{
    memset(&s, 0, sizeof s);
    CHECK_EQ(hs_nets_count(&s), 1);             /* the default and every older file */
    s.hsx_links = 2;
    CHECK_EQ(hs_nets_count(&s), 1);             /* only the exact values */
    s.hsx_links = 0xFF;
    CHECK_EQ(hs_nets_count(&s), 1);
    s.hsx_links = HSX_LINKS_2;
    CHECK_EQ(hs_nets_count(&s), 2);
    s.hsx_links = HSX_LINKS_3;
    CHECK_EQ(hs_nets_count(&s), 3);

    s.hsx_net = HSN_DMR;
    s.hsx_tg = 91;
    memcpy(s.hsx_host, "bm.example.net", 15);
    /* one asked for: the lines do not matter */
    CHECK_EQ(run(1, "NET1=PREFIX=9,DEFAULT\nNET2=YSF,a"), 1);
    CHECK_EQ(ls.l[0].net, HSN_DMR);
    CHECK_EQ(ls.l[0].tg, 91);
    CHECK_EQ(ls.l[0].tg_prefix, 0);
    CHECK_EQ(ls.l[1].net, HSN_OFF);
    CHECK_EQ(hs_nets_links(&s, 0, 3, &ls, bad), 1);     /* no file */
    CHECK_EQ(bad[1], HSX_NO_LINE);
    CHECK_EQ(bad[2], HSX_NO_LINE);

    CHECK_EQ(run(3, "NET2=DMR,tgif.example.net,PREFIX=310\nNET3=YSF,y.example"), 3);
    CHECK_EQ(bad[1] | bad[2], 0);
    CHECK_EQ(hs_links_default(&ls), 0);         /* none named: the first */
    CHECK_EQ(ls.l[1].tg_prefix, 310);
    CHECK_EQ(run(3, "NET2=DMR,tgif.example.net\nNET3=YSF,y.example,DEFAULT"), 3);
    CHECK_EQ(hs_links_default(&ls), 2);
    CHECK_EQ(hs_links_ok(&ls), 1);
    CHECK_EQ(run(2, "NET2=DMR,tgif.example.net\nNET3=YSF,y.example,DEFAULT"), 2);    /* the third not asked for */
    CHECK_EQ(ls.l[2].net, HSN_OFF);
    CHECK_EQ(hs_links_default(&ls), 0);

    /* what cannot go together: refused with why, the rest runs */
    CHECK_EQ(run(3, "NET1=DEFAULT\nNET2=YSF,a,DEFAULT\nNET3=M17,b"), 2);
    CHECK_EQ(bad[1], HSX_TWO_DEFAULTS);
    CHECK_EQ(ls.l[2].net, HSN_M17);
    CHECK_EQ(run(3, "NET2=DEXTRA,XRF012\nNET3=DEXTRA,XRF757"), 2);
    CHECK_EQ(bad[2], HSX_TWO_DSTAR);
    CHECK_EQ(run(3, "NET2=P25,a\nNET3=P25,b"), 2);
    CHECK_EQ(bad[2], HSX_TWO_P25);
    CHECK_EQ(run(3, "NET2=NXDN,a\nNET3=NXDN,b"), 2);
    CHECK_EQ(bad[2], HSX_TWO_NXDN);
    CHECK_EQ(run(2, "NET2=DMR,BM.example.net"), 1);
    CHECK_EQ(bad[1], HSX_SAME_SERVER);
    /* one server written two ways: no port, or its network's own */
    {
        static const struct { const char *host; uint16_t port; const char *line; int same; } t[] = {
            { "bm.example.net", 0, "NET2=DMR,BM.example.net,62031,TG=92", 1 },
            { "bm.example.net", 62031, "NET2=DMR,bm.example.net,TG=92", 1 },
            { "bm.example.net", 62031, "NET2=DMR,bm.example.net,62031,TG=92", 1 },
            { "bm.example.net", 62032, "NET2=DMR,bm.example.net,TG=92", 0 },
            { "bm.example.net", 0, "NET2=DMR,bm.example.net,62032,TG=92", 0 },
            { "bm.example.net", 0, "NET2=DMR,tgif.example.net,TG=92", 0 },
            { "BM_US", 0, "NET2=DMR,bm_us,62031,TG=92", 1 },    /* a name of the list: its port is there */
            { "BM_US", 55555, "NET2=DMR,BM_US,TG=92", 1 },
            { "BM_US", 55555, "NET2=DMR,BM_US,55556,TG=92", 0 },
            { "ysf.example.net", 0, "NET2=YSF,ysf.example.net,42000", 1 },
            { "ysf.example.net", 42000, "NET2=YSF,ysf.example.net", 1 },
            { "ysf.example.net", 0, "NET2=YSF,ysf.example.net,62031", 0 },
            { "m17.example.net", 0, "NET2=M17,m17.example.net,17000,MOD=B", 1 },
        };
        struct settings was = s;

        for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
            memset(s.hsx_host, 0, sizeof s.hsx_host);
            memcpy(s.hsx_host, t[i].host, strlen(t[i].host));
            s.hsx_port = t[i].port;
            s.hsx_net = t[i].line[5] == 'Y' ? HSN_YSF : t[i].line[5] == 'M' ? HSN_M17 : HSN_DMR;
            if (run(2, t[i].line) != 2 - t[i].same || (bad[1] == HSX_SAME_SERVER) != t[i].same)
                printf("%s port %d and %s: bad %d\n", t[i].host, t[i].port, t[i].line, bad[1]);
            CHECK_EQ(bad[1], t[i].same ? HSX_SAME_SERVER : HSX_OK_LINE);
        }
        s = was;
    }
    CHECK_EQ(run(2, "NET2=DMR,b,TG=91"), 1);
    CHECK_EQ(bad[1], HSX_SAME_TG);
    CHECK_EQ(run(3, "NET2=TETRA,a\nNET3=YSF,b"), 2);
    CHECK_EQ(bad[1], HSX_BAD_NET);
    /* one not used does not block another */
    CHECK_EQ(run(3, "NET2=DMR,b,TG=91,DEFAULT\nNET3=YSF,b,DEFAULT"), 2);
    CHECK_EQ(hs_links_default(&ls), 2);
    s.hsx_net = 0;
    CHECK_EQ(run(2, "NET2=DEXTRA,XRF012"), 1);          /* SETUP's NET is D-STAR already */
    CHECK_EQ(bad[1], HSX_TWO_DSTAR);
}

/* the settings as the network code reads them for the link: nothing of
 * SETUP's server, least of all its password */
static void as_settings(void)
{
    memset(&s, 0, sizeof s);
    s.hsx_net = HSN_DMR;
    s.dmr_id = 1234567;
    s.hsx_cc = 7;
    memcpy(s.hsx_host, "bm.example.net", 15);
    memcpy(s.hsx_pass, "network one's", 14);
    memcpy(s.hsx_opts, "Slot1=1", 8);
    READ("NET2=DMR,tgif.example.net,62033,TG=31075,SLOT=1\nNET3=DEXTRA,xrf012,MOD=C,HOST=h.example");
    hs_nets_settings(&s, &x[1]);
    CHECK_STR(s.hsx_host, "tgif.example.net");
    CHECK_EQ(s.hsx_port, 62033);
    CHECK_EQ(s.hsx_tg, 31075);
    CHECK_EQ(s.hsx_slot, 1);
    CHECK_EQ(s.hsx_opts[0], 0);
    for (unsigned i = 0; i < sizeof s.hsx_pass; i++)
        CHECK_EQ(s.hsx_pass[i], 0);
    CHECK_EQ(s.dmr_id, 1234567);                /* who we are, the RF side: the radio's */
    CHECK_EQ(s.hsx_cc, 7);
    hs_nets_settings(&s, &x[2]);
    CHECK_EQ(s.hsx_net, 0);
    CHECK_STR(s.hs_ref, "XRF012");
    CHECK_STR(s.hs_host, "h.example");
    CHECK_EQ(s.hs_mod, 'C');
}

int main(void)
{
    reads();
    refuses();
    together();
    as_settings();
    return check_done("test_hs_nets");
}
