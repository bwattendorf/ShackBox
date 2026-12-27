/* dvdir_pick.c: the LIST page's pure part. The kinds each NET shows and
 * links, a directory entry turned into SETUP's fields exactly as typing
 * them would set them (compared with hs_set_field / dextra_ref /
 * dextra_host_ok on the same text), refusals that change nothing, the
 * password never touched, the file's header check, the DVRef credit flag
 * and the age text. Made-up hosts only (example.net, documentation
 * addresses). */
#include "host.h"
#include "lib.h"
#include "hs_core.h"
#include "hs_set.h"
#include "dextra.h"
#include "dvdir_pick.h"

static void cpy(char *d, const char *t, unsigned size)
{
    unsigned n = (unsigned)strlen(t);

    if (n >= size)
        n = size - 1;
    memcpy(d, t, n);
    d[n] = 0;
}

static struct sbx_dv_entry entry(int kind, int supported, const char *name, const char *host, int port)
{
    struct sbx_dv_entry e;

    memset(&e, 0, sizeof e);
    e.kind = kind;
    e.supported = supported;
    e.port = port;
    cpy(e.name, name, sizeof e.name);
    cpy(e.host, host, sizeof e.host);
    return e;
}

static void masks(void)
{
    /* DMR: masters, talk groups (a pick sets the TG), XLX greyed */
    CHECK_EQ(dvdir_pick_mask(HSN_DMR), SBX_DV_BIT(SBX_DV_DMR) | SBX_DV_BIT(SBX_DV_XLX) | SBX_DV_BIT(SBX_DV_TG));
    /* YSF: its rooms and FCS's (FCS shown greyed: no FCS link yet) */
    CHECK_EQ(dvdir_pick_mask(HSN_YSF), SBX_DV_BIT(SBX_DV_YSF) | SBX_DV_BIT(SBX_DV_FCS));
    CHECK_EQ(dvdir_pick_mask(HSN_M17), SBX_DV_BIT(SBX_DV_M17));
    /* D-STAR: XRF linkable; REF, DCS, XLX listed greyed (no link code for them) */
    CHECK_EQ(dvdir_pick_mask(HSN_DEXTRA), SBX_DV_BIT(SBX_DV_XRF) | SBX_DV_BIT(SBX_DV_REF) |
                                          SBX_DV_BIT(SBX_DV_DCS) | SBX_DV_BIT(SBX_DV_XLX));
    /* never 0: 0 is "any kind" to sbx_dvdir_filter */
    CHECK(dvdir_pick_mask(HSN_OFF) != 0);
    CHECK_EQ(dvdir_pick_mask(HSN_OFF), dvdir_pick_mask(HSN_DEXTRA));
    CHECK(dvdir_pick_mask(99) != 0);
    /* what can be picked: the NET's own kind, linkable */
    CHECK_EQ(dvdir_pick_ok(HSN_DMR, SBX_DV_DMR, 1), 1);
    CHECK_EQ(dvdir_pick_ok(HSN_DMR, SBX_DV_XLX, 1), 0);       /* shown, greyed */
    CHECK_EQ(dvdir_pick_ok(HSN_DMR, SBX_DV_DMR, 0), 0);       /* supported 0: greyed */
    CHECK_EQ(dvdir_pick_ok(HSN_YSF, SBX_DV_YSF, 1), 1);
    CHECK_EQ(dvdir_pick_ok(HSN_YSF, SBX_DV_M17, 1), 0);
    CHECK_EQ(dvdir_pick_ok(HSN_M17, SBX_DV_M17, 1), 1);
    CHECK_EQ(dvdir_pick_ok(HSN_DEXTRA, SBX_DV_XRF, 1), 1);
    CHECK_EQ(dvdir_pick_ok(HSN_DEXTRA, SBX_DV_REF, 0), 0);
    CHECK_EQ(dvdir_pick_ok(HSN_DEXTRA, SBX_DV_DCS, 1), 0);
    CHECK_EQ(dvdir_pick_ok(HSN_DEXTRA, SBX_DV_YSF, 1), 0);
}

static void nets(void)
{
    static struct settings s;

    memset(&s, 0, sizeof s);
    CHECK_EQ(dvdir_pick_net(&s), HSN_DEXTRA);                 /* 0: DExtra, as hs_set's NET */
    s.hsx_net = HSN_DMR;
    CHECK_EQ(dvdir_pick_net(&s), HSN_DMR);
    s.hsx_net = HSN_YSF;
    CHECK_EQ(dvdir_pick_net(&s), HSN_YSF);
    s.hsx_net = HSN_M17;
    CHECK_EQ(dvdir_pick_net(&s), HSN_M17);
    s.hsx_net = HSN_P25;                                       /* its own, not D-STAR's (#105) */
    CHECK_EQ(dvdir_pick_net(&s), HSN_P25);
    s.hsx_net = HSN_NXDN;
    CHECK_EQ(dvdir_pick_net(&s), HSN_NXDN);
    s.hsx_net = 77;
    CHECK_EQ(dvdir_pick_net(&s), HSN_DEXTRA);
}

/* a pick on @net sets the same bytes as typing @host and @port does */
static void same_as_typed(int net, const struct sbx_dv_entry *e, const char *host, const char *port)
{
    static struct settings picked, typed;
    struct dvdir_fill f;

    memset(&picked, 0x5A, sizeof picked);
    memcpy(&typed, &picked, sizeof typed);
    CHECK(dvdir_pick_fill(net, e, &f) == 0);
    CHECK_EQ(f.dextra, 0);
    CHECK_STR(f.host, host);
    CHECK_STR(f.port, port);
    CHECK(dvdir_pick_apply(&picked, &f) == 0);
    CHECK(hs_set_field(&typed, HSF_SERVER, host) == 0);
    CHECK(hs_set_field(&typed, HSF_PORT, port) == 0);
    CHECK(!memcmp(&picked, &typed, sizeof picked));
}

static void fills(void)
{
    static struct settings s, before;
    struct sbx_dv_entry e;
    struct dvdir_fill f;
    char r[DEXTRA_REF_LEN + 1];

    e = entry(SBX_DV_YSF, 1, "TEST ROOM", "ysf1.example.net", 42000);
    same_as_typed(HSN_YSF, &e, "ysf1.example.net", "42000");
    e = entry(SBX_DV_M17, 1, "M17-XYZ", "m17.example.net", 0);       /* port 0: the protocol's own */
    same_as_typed(HSN_M17, &e, "m17.example.net", "");
    e = entry(SBX_DV_DMR, 1, "Example Net East", "192.0.2.20", 62031);
    same_as_typed(HSN_DMR, &e, "192.0.2.20", "62031");

    /* DExtra: REFL and HOST, as hotspot_set_ref / hotspot_set_host take them */
    e = entry(SBX_DV_XRF, 1, "xrf757", "xrf757.example.net", 0);
    CHECK(dvdir_pick_fill(HSN_DEXTRA, &e, &f) == 0);
    CHECK_EQ(f.dextra, 1);
    CHECK_STR(f.host, "xrf757.example.net");
    CHECK_EQ(dextra_ref(f.refl, r), 0);
    CHECK_STR(r, "XRF757");
    CHECK_EQ(dextra_host_ok(f.host), 1);
    memset(&s, 0, sizeof s);
    CHECK(dvdir_pick_apply(&s, &f) != 0);                        /* not through hs_set */

    /* refused, nothing filled or set */
    e = entry(SBX_DV_XRF, 1, "REFLECTOR", "x.example.net", 0);     /* not XRF and three digits */
    CHECK(dvdir_pick_fill(HSN_DEXTRA, &e, &f) != 0);
    e = entry(SBX_DV_YSF, 1, "LONG", "a-very-long-host-name-past-the-field.example.net", 0);
    CHECK(dvdir_pick_fill(HSN_YSF, &e, &f) != 0);                 /* SERVER holds 39 */
    e = entry(SBX_DV_YSF, 1, "BAD", "bad_host.example.net", 0);
    CHECK(dvdir_pick_fill(HSN_YSF, &e, &f) != 0);
    e = entry(SBX_DV_YSF, 1, "NONE", "", 0);
    CHECK(dvdir_pick_fill(HSN_YSF, &e, &f) != 0);
    e = entry(SBX_DV_YSF, 1, "PORT", "ysf.example.net", 70000);
    CHECK(dvdir_pick_fill(HSN_YSF, &e, &f) != 0);
    e = entry(SBX_DV_XLX, 1, "XLX001", "xlx.example.net", 0);
    CHECK(dvdir_pick_fill(HSN_DMR, &e, &f) != 0);                 /* greyed */
    e = entry(SBX_DV_REF, 0, "REF001", "ref.example.net", 0);
    CHECK(dvdir_pick_fill(HSN_DEXTRA, &e, &f) != 0);
    e = entry(SBX_DV_YSF, 1, "ROOM", "ysf.example.net", 0);
    CHECK(dvdir_pick_fill(HSN_M17, &e, &f) != 0);                 /* another NET's kind */

    /* a bad fill changes nothing; a good one never the password */
    memset(&s, 0, sizeof s);
    cpy(s.hsx_pass, "typedpw", sizeof s.hsx_pass);
    cpy(s.hsx_opts, "TS2=91", sizeof s.hsx_opts);
    memcpy(&before, &s, sizeof s);
    memset(&f, 0, sizeof f);
    cpy(f.host, "bad host", sizeof f.host);
    CHECK(dvdir_pick_apply(&s, &f) != 0);
    CHECK(!memcmp(&s, &before, sizeof s));
    cpy(f.host, "ok.example.net", sizeof f.host);
    cpy(f.port, "99999", sizeof f.port);
    CHECK(dvdir_pick_apply(&s, &f) != 0);
    CHECK(!memcmp(&s, &before, sizeof s));                       /* the host not set either */
    e = entry(SBX_DV_DMR, 1, "Net", "dmr.example.net", 62031);
    CHECK(dvdir_pick_fill(HSN_DMR, &e, &f) == 0);
    CHECK(dvdir_pick_apply(&s, &f) == 0);
    CHECK_STR(s.hsx_pass, "typedpw");
    CHECK_STR(s.hsx_opts, "TS2=91");
    CHECK_STR(s.hsx_host, "dmr.example.net");
    CHECK_EQ(s.hsx_port, 62031);
}

static void put32(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
    b[2] = (uint8_t)(v >> 16);
    b[3] = (uint8_t)(v >> 24);
}

static void header(void)
{
    static uint8_t b[16 + 2 * 132 + 4];

    memset(b, 0, sizeof b);
    memcpy(b, "SBDV", 4);
    b[4] = 1;
    put32(b + 12, 2);
    CHECK(dvdir_pick_check(b, sizeof b) == 0);
    CHECK(dvdir_pick_check(b, sizeof b - 1) != 0);               /* cut short */
    CHECK(dvdir_pick_check(b, 10) != 0);
    CHECK(dvdir_pick_check(0, 0) != 0);
    put32(b + 12, 0x40000000);                                   /* a count past any file */
    CHECK(dvdir_pick_check(b, sizeof b) != 0);
    put32(b + 12, 2);
    b[4] = 2;
    CHECK(dvdir_pick_check(b, sizeof b) != 0);
    b[4] = 1;
    b[0] = 'X';
    CHECK(dvdir_pick_check(b, sizeof b) != 0);
    b[0] = 'S';
    CHECK_EQ(dvdir_pick_dvref(b, sizeof b), 0);
    b[5] = DVDIR_FLAG_DVREF;
    CHECK_EQ(dvdir_pick_dvref(b, sizeof b), 1);
    CHECK_EQ(dvdir_pick_dvref(b, 4), 0);
    b[0] = 'X';
    CHECK_EQ(dvdir_pick_dvref(b, sizeof b), 0);                  /* not a DVDIR.BIN */
}

static void numbers(void)
{
    CHECK_EQ(dvdir_pick_is_number("12345"), 1);
    CHECK_EQ(dvdir_pick_is_number("7"), 1);
    CHECK_EQ(dvdir_pick_is_number(""), 0);
    CHECK_EQ(dvdir_pick_is_number("XRF757"), 0);
    CHECK_EQ(dvdir_pick_is_number("12 3"), 0);
    CHECK_EQ(dvdir_pick_is_number("1234567890"), 1);
    CHECK_EQ(dvdir_pick_is_number("12345678901"), 0);        /* past any 32-bit number's digits */
    CHECK_EQ(dvdir_pick_number_hit(12345, "234"), 1);
    CHECK_EQ(dvdir_pick_number_hit(12345, "12345"), 1);
    CHECK_EQ(dvdir_pick_number_hit(12345, "5"), 1);
    CHECK_EQ(dvdir_pick_number_hit(12345, "54"), 0);
    CHECK_EQ(dvdir_pick_number_hit(12345, "123456"), 0);
    CHECK_EQ(dvdir_pick_number_hit(0, "0"), 0);              /* 0: no number */
    CHECK_EQ(dvdir_pick_number_hit(4000000000u, "4000000000"), 1);
}

/* the YSF/FCS room picker (docs/WIRESX_RESEARCH.md "The open path"):
 * YSF rooms linkable; FCS rooms listed but greyed "FCS link not built
 * yet", whatever their supported byte; a typed 5-digit room number */
static void ysf_fcs(void)
{
    static struct settings s;
    struct sbx_dv_entry e;
    struct dvdir_fill f;
    uint32_t n = 7;

    CHECK_EQ(dvdir_pick_grey(HSN_YSF, SBX_DV_YSF, 1), DVG_OK);
    CHECK_EQ(dvdir_pick_grey(HSN_YSF, SBX_DV_FCS, 0), DVG_FCS);
    CHECK_EQ(dvdir_pick_grey(HSN_YSF, SBX_DV_FCS, 1), DVG_FCS);   /* never linkable here */
    CHECK_EQ(dvdir_pick_grey(HSN_YSF, SBX_DV_YSF, 0), DVG_NO);
    CHECK_EQ(dvdir_pick_grey(HSN_YSF, SBX_DV_M17, 1), DVG_NO);
    CHECK_EQ(dvdir_pick_grey(HSN_DMR, SBX_DV_XLX, 1), DVG_XLX_DMR);
    CHECK_EQ(dvdir_pick_ok(HSN_YSF, SBX_DV_FCS, 1), 0);
    CHECK_EQ(dvdir_pick_ok(HSN_M17, SBX_DV_FCS, 1), 0);
    CHECK(!(dvdir_pick_mask(HSN_M17) & SBX_DV_BIT(SBX_DV_FCS)));
    CHECK(!(dvdir_pick_mask(HSN_DEXTRA) & SBX_DV_BIT(SBX_DV_FCS)));

    e = entry(SBX_DV_FCS, 0, "FCS00199", "", 0);
    CHECK_STR(dvdir_pick_fill(HSN_YSF, &e, &f), "FCS link not built yet");
    CHECK_EQ(f.host[0], 0);
    e = entry(SBX_DV_XLX, 1, "XLX001", "xlx.example.net", 0);
    CHECK_STR(dvdir_pick_fill(HSN_DMR, &e, &f), "XLX: not on the DMR link yet");

    /* a YSF room picked: SERVER and PORT, never the password */
    memset(&s, 0, sizeof s);
    cpy(s.hsx_pass, "typedpw", sizeof s.hsx_pass);
    e = entry(SBX_DV_YSF, 1, "ROOM", "ysf9.example.net", 42001);
    e.number = 12345;
    CHECK(dvdir_pick_fill(HSN_YSF, &e, &f) == 0);
    CHECK(dvdir_pick_apply(&s, &f) == 0);
    CHECK_STR(s.hsx_host, "ysf9.example.net");
    CHECK_EQ(s.hsx_port, 42001);
    CHECK_STR(s.hsx_pass, "typedpw");

    /* the typed room number: exactly five digits */
    CHECK_EQ(dvdir_pick_room("12345", &n), 1);
    CHECK_EQ(n, 12345);
    CHECK_EQ(dvdir_pick_room("00042", &n), 1);
    CHECK_EQ(n, 42);
    n = 7;
    CHECK_EQ(dvdir_pick_room("1234", &n), 0);
    CHECK_EQ(dvdir_pick_room("123456", &n), 0);
    CHECK_EQ(dvdir_pick_room("12a45", &n), 0);
    CHECK_EQ(dvdir_pick_room("", &n), 0);
    CHECK_EQ(dvdir_pick_room("00000", &n), 0);                  /* 0: no number */
    CHECK_EQ(n, 7);
}

/* every DV network on the one LIST: D-STAR's other kinds greyed, DMR
 * talk groups set the TG on the DMR link (nothing else), M17 fills the
 * module too, NXDN the talk group; P25 and NXDN reflectors are on their
 * own network's LIST only (they link since beta.4) */
static void all_nets(void)
{
    static struct settings s, typed;
    struct sbx_dv_entry e;
    struct dvdir_fill f;

    CHECK_EQ(dvdir_pick_grey(HSN_DEXTRA, SBX_DV_XRF, 1), DVG_OK);
    /* XLX links with the DExtra code (it runs the DExtra protocol): pickable */
    CHECK_EQ(dvdir_pick_grey(HSN_DEXTRA, SBX_DV_XLX, 1), DVG_OK);
    /* REF (DPlus) needs D-STAR registration; DCS has no open link protocol */
    CHECK_EQ(dvdir_pick_grey(HSN_DEXTRA, SBX_DV_REF, 0), DVG_REF_REG);
    CHECK_EQ(dvdir_pick_grey(HSN_DEXTRA, SBX_DV_DCS, 0), DVG_DCS_NOPROTO);
    CHECK_EQ(dvdir_pick_ok(HSN_DEXTRA, SBX_DV_XLX, 1), 1);
    CHECK_EQ(dvdir_pick_ok(HSN_DEXTRA, SBX_DV_REF, 1), 0);
    CHECK_EQ(dvdir_pick_ok(HSN_DEXTRA, SBX_DV_DCS, 1), 0);
    /* an XLX entry fills REFL (XLX name) and HOST, linked via DExtra */
    e = entry(SBX_DV_XLX, 1, "XLX307", "xlx307.example.net", 0);
    CHECK(dvdir_pick_fill(HSN_DEXTRA, &e, &f) == 0);
    CHECK_EQ(f.dextra, 1);
    CHECK_STR(f.refl, "XLX307");
    CHECK_STR(f.host, "xlx307.example.net");
    /* a greyed REF/DCS row, if a fill is tried, says why */
    e = entry(SBX_DV_REF, 1, "REF001", "ref.example.net", 0);
    CHECK_STR(dvdir_pick_fill(HSN_DEXTRA, &e, &f), "REF: needs D-STAR registration");
    e = entry(SBX_DV_DCS, 0, "DCS001", "dcs.example.net", 0);
    CHECK_STR(dvdir_pick_fill(HSN_DEXTRA, &e, &f), "DCS: no open link protocol");
    CHECK_EQ(dvdir_pick_grey(HSN_DMR, SBX_DV_TG, 1), DVG_OK);
    for (int net = HSN_OFF; net < HSN_N; net++) {
        CHECK(!(dvdir_pick_mask(net) & SBX_DV_BIT(SBX_DV_P25)));
        CHECK(!(dvdir_pick_mask(net) & SBX_DV_BIT(SBX_DV_NXDN)));
        CHECK(!(dvdir_pick_mask(net) & SBX_DV_BIT(SBX_DV_REPEATER)));
    }
    CHECK_EQ(dvdir_pick_mask(HSN_P25), SBX_DV_BIT(SBX_DV_P25));
    CHECK_EQ(dvdir_pick_mask(HSN_NXDN), SBX_DV_BIT(SBX_DV_NXDN));
    e = entry(SBX_DV_P25, 1, "10100", "p25.example.net", 41000);
    e.number = 10100;
    same_as_typed(HSN_P25, &e, "p25.example.net", "41000");      /* no talk group on that link */
    CHECK(dvdir_pick_fill(HSN_NXDN, &e, &f) != 0);
    CHECK(dvdir_pick_fill(HSN_DEXTRA, &e, &f) != 0);
    e = entry(SBX_DV_NXDN, 1, "20200", "nxdn.example.net", 41400);
    for (int k = 0; k < 3; k++) {       /* its number is the talk group; one that cannot be: the TG kept */
        static const uint32_t no[3] = { 20200, 0, 70000 };

        memset(&s, 0, sizeof s);
        s.hsx_net = HSN_NXDN;
        s.hsx_tg = 91;
        e.number = no[k];
        CHECK(dvdir_pick_fill(HSN_NXDN, &e, &f) == 0);
        CHECK(dvdir_pick_apply(&s, &f) == 0);
        CHECK_STR(s.hsx_host, "nxdn.example.net");
        CHECK_EQ(s.hsx_port, 41400);
        CHECK_EQ(s.hsx_tg, k ? 91 : 20200);
        CHECK_EQ(s.hsx_net, HSN_NXDN);
    }
    CHECK(!(dvdir_pick_mask(HSN_YSF) & SBX_DV_BIT(SBX_DV_TG)));

    /* a talk group: the TG as typing it sets it; SERVER, PORT, the slot
       and the password as they were */
    memset(&s, 0, sizeof s);
    cpy(s.hsx_host, "master.example.net", sizeof s.hsx_host);
    s.hsx_port = 62031;
    s.hsx_slot = 1;
    cpy(s.hsx_pass, "typedpw", sizeof s.hsx_pass);
    memcpy(&typed, &s, sizeof typed);
    e = entry(SBX_DV_TG, 1, "Example TG", "", 0);
    e.number = 91;
    CHECK(dvdir_pick_fill(HSN_DMR, &e, &f) == 0);
    CHECK_EQ(f.tg, 91);
    CHECK(dvdir_pick_apply(&s, &f) == 0);
    CHECK(hs_set_field(&typed, HSF_TG, "91") == 0);
    CHECK(!memcmp(&s, &typed, sizeof s));
    CHECK_EQ(s.hsx_tg, 91);
    CHECK_EQ(s.hsx_slot, 1);
    CHECK_STR(s.hsx_pass, "typedpw");
    e.number = 0;
    CHECK(dvdir_pick_fill(HSN_DMR, &e, &f) != 0);                 /* no number: nothing */
    e.number = 16776416;
    CHECK(dvdir_pick_fill(HSN_DMR, &e, &f) != 0);                 /* past a DMR ID */
    e.number = 91;
    CHECK(dvdir_pick_fill(HSN_YSF, &e, &f) != 0);                 /* not on YSF */

    /* M17: SERVER, PORT and the module the directory gives */
    memset(&s, 0, sizeof s);
    s.hsx_mod = 'A';
    e = entry(SBX_DV_M17, 1, "M17-XYZ", "m17.example.net", 17000);
    e.module = 'C';
    CHECK(dvdir_pick_fill(HSN_M17, &e, &f) == 0);
    CHECK_EQ(f.mod, 'C');
    CHECK(dvdir_pick_apply(&s, &f) == 0);
    CHECK_STR(s.hsx_host, "m17.example.net");
    CHECK_EQ(s.hsx_port, 17000);
    CHECK_EQ(s.hsx_mod, 'C');
    e.module = 0;                                                  /* none: the module kept */
    CHECK(dvdir_pick_fill(HSN_M17, &e, &f) == 0);
    CHECK_EQ(f.mod, 0);
    CHECK(dvdir_pick_apply(&s, &f) == 0);
    CHECK_EQ(s.hsx_mod, 'C');
    e.module = '7';                                                /* not a module: kept */
    CHECK(dvdir_pick_fill(HSN_M17, &e, &f) == 0);
    CHECK_EQ(f.mod, 0);
    /* a YSF pick has no module or TG to set */
    e = entry(SBX_DV_YSF, 1, "ROOM", "ysf.example.net", 0);
    e.module = 'B';
    CHECK(dvdir_pick_fill(HSN_YSF, &e, &f) == 0);
    CHECK_EQ(f.mod, 0);
    CHECK_EQ(f.tg, 0);
}

static void ages(void)
{
    char t[16];

    dvdir_pick_age(1800000000u, 1800000000u + 40 * 60, t, sizeof t);
    CHECK_STR(t, "40 min");
    dvdir_pick_age(1800000000u, 1800000000u + 3 * 3600 + 59, t, sizeof t);
    CHECK_STR(t, "3 h");
    dvdir_pick_age(1800000000u, 1800000000u + 2 * 86400 + 5, t, sizeof t);
    CHECK_STR(t, "2 d");
    dvdir_pick_age(0, 1800000000u, t, sizeof t);
    CHECK_STR(t, "?");
    dvdir_pick_age(1800000000u, 0, t, sizeof t);
    CHECK_STR(t, "?");
    dvdir_pick_age(1800000100u, 1800000000u, t, sizeof t);
    CHECK_STR(t, "?");
}

/* #107: the LIST's search was cut at 24 bytes, so a kana search ended in
 * half a character (no hit ever). Cut at a whole UTF-8 character */
static void query(void)
{
    char q[25];
    /* 9 kana (3 bytes each, 27 bytes): 8 fit in 24 bytes */
    const char *kana = "\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86\xe3\x81\x88\xe3\x81\x8a"
                       "\xe3\x81\x8b\xe3\x81\x8d\xe3\x81\x8f\xe3\x81\x91";

    dvdir_pick_query(q, sizeof q, "XRF757");
    CHECK_STR(q, "XRF757");
    dvdir_pick_query(q, sizeof q, kana);
    CHECK_EQ(strlen(q), 24);
    CHECK(!memcmp(q, kana, 24));
    /* one ASCII letter first: 8 kana would need 25 bytes; 7 kana kept (22) */
    {
        char a[40] = "A";

        memcpy(a + strlen(a), kana, strlen(kana) + 1);
        dvdir_pick_query(q, sizeof q, a);
        CHECK_EQ(strlen(q), 22);
        CHECK(!memcmp(q, a, 22));
        for (unsigned i = 0; i < strlen(q); i++)          /* no lead byte left alone at the end */
            if (((uint8_t)q[i] & 0xE0) == 0xE0)
                CHECK(i + 2 < strlen(q));
    }
    /* two ASCII: 24 bytes = "AB" + 7 kana + ... the 8th's 1st byte would be at 23: cut to 23 */
    {
        char a[40] = "AB";

        memcpy(a + strlen(a), kana, strlen(kana) + 1);
        dvdir_pick_query(q, sizeof q, a);
        CHECK_EQ(strlen(q), 23);
    }
    dvdir_pick_query(q, sizeof q, "");
    CHECK_STR(q, "");
    dvdir_pick_query(q, 1, "abc");
    CHECK_STR(q, "");
}

int main(void)
{
    query();
    masks();
    nets();
    fills();
    header();
    ages();
    numbers();
    ysf_fcs();
    all_nets();
    return check_done("test_dvdir_pick");
}
