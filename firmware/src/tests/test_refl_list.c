/* refl_list.c: the reflector host list (REFLECT.CSV): lines read or
 * refused, comments and a header skipped, bad lines counted, lookups by
 * name (any case) and network, the first fit winning, and refl_pick's
 * order (a typed host wins; the list before the old xreflector.net name).
 * Made-up names and hosts only (example.net, documentation addresses). */
#include "host.h"
#include "lib.h"
#include "hs_core.h"
#include "refl_list.h"

static int line(const char *t, struct refl_entry *e)
{
    return refl_line(t, (int)strlen(t), e);
}

static void lines(void)
{
    struct refl_entry e;

    CHECK_EQ(line("XRF901,xrf901.example.net", &e), 1);
    CHECK(!strcmp(e.name, "XRF901"));
    CHECK(!strcmp(e.host, "xrf901.example.net"));
    CHECK_EQ(e.port, 0);
    CHECK_EQ(e.net, HSN_OFF);
    CHECK_EQ(line("M17-TST,m17.example.net,17001,M17", &e), 1);
    CHECK(!strcmp(e.name, "M17-TST"));
    CHECK_EQ(e.port, 17001);
    CHECK_EQ(e.net, HSN_M17);
    CHECK_EQ(line("  ROOM_1 , ysf.example.net , , ysf \r", &e), 1);
    CHECK(!strcmp(e.name, "ROOM_1"));
    CHECK(!strcmp(e.host, "ysf.example.net"));
    CHECK_EQ(e.port, 0);
    CHECK_EQ(e.net, HSN_YSF);
    CHECK_EQ(line("ROOM2,ysf2.example.net,YSF", &e), 1);    /* a network's word in the third field */
    CHECK_EQ(e.net, HSN_YSF);
    CHECK_EQ(e.port, 0);
    CHECK_EQ(line("XRF902,192.0.2.7,30001,dextra", &e), 1);
    CHECK_EQ(e.net, HSN_DEXTRA);
    CHECK_EQ(e.port, 30001);
    CHECK_EQ(line("BM9999,master.example.net,62031,DMR", &e), 1);
    CHECK_EQ(e.net, HSN_DMR);
    CHECK_EQ(line("A,b.example.net,,", &e), 1);           /* empty port and network */
    CHECK_EQ(e.net, HSN_OFF);
    /* skipped, not bad */
    CHECK_EQ(line("", &e), 0);
    CHECK_EQ(line("   \r", &e), 0);
    CHECK_EQ(line("# XRF901,xrf901.example.net", &e), 0);
    CHECK_EQ(line("  #comment", &e), 0);
    CHECK_EQ(line("NAME,HOST,PORT,NETWORK", &e), 0);
    CHECK_EQ(line("name,host", &e), 0);
    /* bad */
    CHECK_EQ(line("XRF901", &e), -1);                     /* no host */
    CHECK_EQ(line("XRF901,", &e), -1);
    CHECK_EQ(line(",host.example.net", &e), -1);          /* no name */
    CHECK_EQ(line("XRF 901,host.example.net", &e), -1);   /* a space in the name */
    CHECK_EQ(line("ABCDEFGHIJKLMNOPQ,host.example.net", &e), -1);   /* 17 letters */
    CHECK_EQ(line("ABCDEFGHIJKLMNOP,host.example.net", &e), 1);     /* 16 */
    CHECK_EQ(line("XRF901,host_x.example.net", &e), -1);  /* '_' in a host */
    CHECK_EQ(line("XRF901,host..example.net", &e), -1);
    CHECK_EQ(line("XRF901,a234567890123456789012345678901234567890.net", &e), -1);  /* past 39 */
    CHECK_EQ(line("XRF901,host.example.net,0", &e), -1);
    CHECK_EQ(line("XRF901,host.example.net,65536", &e), -1);
    CHECK_EQ(line("XRF901,host.example.net,65535", &e), 1);
    CHECK_EQ(line("XRF901,host.example.net,12a", &e), -1);
    CHECK_EQ(line("XRF901,host.example.net,30001,WIRES", &e), -1); /* no such network */
    /* P25 and NXDN: networks since the hotspot links to them (#105) */
    CHECK_EQ(line("P25-10100,host.example.net,41000,P25", &e), 1);
    CHECK_EQ(e.net, HSN_P25);
    CHECK_EQ(e.port, 41000);
    CHECK_EQ(line("NX20200,host.example.net,nxdn", &e), 1);
    CHECK_EQ(e.net, HSN_NXDN);
    CHECK_STR(refl_net_word(HSN_P25), "P25");
    CHECK_STR(refl_net_word(HSN_NXDN), "NXDN");
    CHECK_EQ(line("XRF901,host.example.net,30001,DEXTRA,x", &e), -1);  /* a fifth field */
    CHECK_EQ(line("XRF901,host.example.net,FOO", &e), -1);
    CHECK_EQ(line("XRF901,host.example.net,YSF,30001", &e), -1);   /* network then port */
}

static const char list[] =
    "# made-up reflectors\n"
    "NAME,HOST,PORT,NETWORK\n"
    "XRF901,xrf901.example.net,,DEXTRA\n"
    "this line is bad\n"
    "\n"
    "m17-tst,m17.example.net,17001,M17\n"
    "ROOM,ysf-room.example.net,YSF\n"
    "ROOM,any-room.example.net\n"
    "XRF901,second.example.net\n"
    "XRF903,xrf903.example.net,40000\r\n"
    "BAD,,1\n"
    "XRF904,last.example.net";          /* no '\n' at the end */

static void lookups(void)
{
    struct refl_entry e;
    int n = -1, bad = -1;

    refl_count(list, &n, &bad);
    CHECK_EQ(n, 7);
    CHECK_EQ(bad, 2);
    refl_count(0, &n, &bad);
    CHECK_EQ(n, 0);
    CHECK_EQ(bad, 0);
    refl_count("", &n, &bad);
    CHECK_EQ(n, 0);

    CHECK_EQ(refl_find(list, "xrf901", HSN_DEXTRA, &e), 0);   /* any case */
    CHECK(!strcmp(e.host, "xrf901.example.net"));             /* the first that fits */
    CHECK_EQ(refl_find(list, "XRF901", HSN_YSF, &e), 0);      /* the DEXTRA one does not fit YSF: the any one */
    CHECK(!strcmp(e.host, "second.example.net"));
    CHECK_EQ(refl_find(list, "M17-TST", HSN_M17, &e), 0);
    CHECK(!strcmp(e.host, "m17.example.net"));
    CHECK_EQ(e.port, 17001);
    CHECK_EQ(refl_find(list, "M17-TST", HSN_DEXTRA, &e), -1); /* an M17 entry only */
    CHECK_EQ(refl_find(list, "room", HSN_YSF, &e), 0);
    CHECK(!strcmp(e.host, "ysf-room.example.net"));
    CHECK_EQ(refl_find(list, "ROOM", HSN_M17, &e), 0);
    CHECK(!strcmp(e.host, "any-room.example.net"));
    CHECK_EQ(refl_find(list, "XRF903", HSN_DEXTRA, &e), 0);   /* a CR LF line */
    CHECK(!strcmp(e.host, "xrf903.example.net"));
    CHECK_EQ(e.port, 40000);
    CHECK_EQ(refl_find(list, "XRF904", HSN_DEXTRA, &e), 0);   /* the last line, no '\n' */
    CHECK(!strcmp(e.host, "last.example.net"));
    CHECK_EQ(refl_find(list, "XRF90", HSN_DEXTRA, &e), -1);   /* whole names only */
    CHECK_EQ(refl_find(list, "XRF9011", HSN_DEXTRA, &e), -1);
    CHECK_EQ(refl_find(list, "", HSN_DEXTRA, &e), -1);
    CHECK_EQ(refl_find(list, "NAME", HSN_DEXTRA, &e), -1);    /* the header is no entry */
    CHECK_EQ(refl_find(list, "BAD", HSN_DEXTRA, &e), -1);
    CHECK_EQ(refl_find(0, "XRF901", HSN_DEXTRA, &e), -1);
}

static void picks(void)
{
    char h[DEXTRA_HOST_MAX + 1];
    uint16_t port = 99;

    /* DExtra: a typed HOST wins over the list */
    CHECK_EQ(refl_pick(list, HSN_DEXTRA, "typed.example.net", "XRF901", h, sizeof h, &port), REFL_TYPED);
    CHECK(!strcmp(h, "typed.example.net"));
    CHECK_EQ(port, 0);
    CHECK_EQ(refl_pick(list, HSN_DEXTRA, "typedname", "XRF901", h, sizeof h, &port), REFL_TYPED);
    CHECK(!strcmp(h, "typedname"));
    /* #93: a bare name typed in HOST (no dot) is a reflector name: looked
     * up in the list, any case, its host and port taken */
    CHECK_EQ(refl_pick(list, HSN_DEXTRA, "xrf903", "XRF901", h, sizeof h, &port), REFL_LIST);
    CHECK(!strcmp(h, "xrf903.example.net"));
    CHECK_EQ(port, 40000);
    /* an empty HOST: the REFL looked up */
    CHECK_EQ(refl_pick(list, HSN_DEXTRA, "", "XRF903", h, sizeof h, &port), REFL_LIST);
    CHECK(!strcmp(h, "xrf903.example.net"));
    CHECK_EQ(port, 40000);
    CHECK_EQ(refl_pick(list, HSN_DEXTRA, "", "XRF999", h, sizeof h, &port), REFL_NONE);
    CHECK_EQ(h[0], 0);
    CHECK_EQ(refl_pick(0, HSN_DEXTRA, "", "XRF901", h, sizeof h, &port), REFL_NONE);
    /* M17 / YSF / DMR: a bare SERVER name is looked up */
    CHECK_EQ(refl_pick(list, HSN_M17, "M17-TST", "", h, sizeof h, &port), REFL_LIST);
    CHECK(!strcmp(h, "m17.example.net"));
    CHECK_EQ(port, 17001);
    CHECK_EQ(refl_pick(list, HSN_YSF, "Room", "XRF901", h, sizeof h, &port), REFL_LIST);
    CHECK(!strcmp(h, "ysf-room.example.net"));
    CHECK_EQ(port, 0);
    /* not in the list: kept as typed */
    CHECK_EQ(refl_pick(list, HSN_M17, "M17-XYZ", "", h, sizeof h, &port), REFL_TYPED);
    CHECK(!strcmp(h, "M17-XYZ"));
    CHECK_EQ(port, 0);
    /* a host with a '.' wins even if a name matches */
    CHECK_EQ(refl_pick("m17.example.net,other.example.net\n", HSN_M17, "m17.example.net", "", h, sizeof h, &port),
             REFL_TYPED);
    CHECK(!strcmp(h, "m17.example.net"));
    CHECK_EQ(refl_pick(list, HSN_YSF, "192.0.2.9", "", h, sizeof h, &port), REFL_TYPED);
    CHECK(!strcmp(h, "192.0.2.9"));
    /* nothing typed on M17: nothing (no name field) */
    CHECK_EQ(refl_pick(list, HSN_M17, "", "M17-TST", h, sizeof h, &port), REFL_NONE);
    CHECK_EQ(h[0], 0);
    /* a short @host buffer: cut, never past it */
    {
        char small[8];

        memset(small, 'x', sizeof small);
        refl_pick(list, HSN_DEXTRA, "", "XRF901", small, sizeof small, &port);
        CHECK_EQ(small[sizeof small - 1], 0);
    }
    CHECK(!strcmp(refl_net_word(HSN_M17), "M17"));
    CHECK(!strcmp(refl_net_word(HSN_DEXTRA), "DEXTRA"));
    CHECK(!strcmp(refl_net_word(HSN_OFF), ""));
}

static void texts(void)
{
    char t[96];

    refl_from_text(REFL_LIST, 1, 3, 1, t, sizeof t);
    CHECK_STR(t, "from the list (REFLECT.CSV 3 reflectors, 1 bad line skipped)");
    refl_from_text(REFL_TYPED, 1, 1, 0, t, sizeof t);
    CHECK_STR(t, "typed (REFLECT.CSV 1 reflector, 0 bad lines skipped)");
    refl_from_text(REFL_OLD, 0, 0, 0, t, sizeof t);
    CHECK_STR(t, "the old xreflector.net name (no REFLECT.CSV)");
    refl_from_text(REFL_NONE, 0, 0, 0, t, sizeof t);
    CHECK_STR(t, "no host (no REFLECT.CSV)");
    refl_from_text(77, 0, 0, 0, t, sizeof t);
    CHECK_STR(t, "? (no REFLECT.CSV)");
    /* Fix 2026-12-23 (review): big counts were cut ("...skippe") by a
     * 48-byte line inside, whatever the caller's room */
    refl_from_text(REFL_LIST, 1, 150, 10, t, sizeof t);
    CHECK_STR(t, "from the list (REFLECT.CSV 150 reflectors, 10 bad lines skipped)");
    refl_from_text(REFL_LIST, 1, 2147483647, 2147483647, t, sizeof t);
    CHECK_STR(t, "from the list (REFLECT.CSV 2147483647 reflectors, 2147483647 bad lines skipped)");
    refl_from_text(77, 0, 0, 0, t, sizeof t);
    CHECK_STR(t, "? (no REFLECT.CSV)");
    /* #107: a REFLECT.CSV past REFL_LIST_MAX was reported as no file at all */
    refl_from_text(REFL_TYPED, REFL_READ_BIG, 0, 0, t, sizeof t);
    CHECK_STR(t, "typed (REFLECT.CSV past 8192 bytes: not read)");
    refl_from_text(REFL_NONE, REFL_READ_BIG, 0, 0, t, 80);         /* hotspot.c's room */
    CHECK_STR(t, "no host (REFLECT.CSV past 8192 bytes: not read)");
    refl_from_text(REFL_LIST, 1, 3, 1, t, 10);       /* cut, NUL-ended */
    CHECK_EQ((int)strlen(t), 9);
}

int main(void)
{
    lines();
    lookups();
    picks();
    texts();
    return check_done("test_refl_list");
}
