/* app/dig_cfg2.c: the second settings pass's data-page choices in bytes
 * 776..859 of the settings file (docs/SETTINGS_DIGITAL.md). Each page's
 * choices read back as written; an older file (zeros) and any damaged byte
 * give the page's own default, in range; writing touches nothing outside
 * 776..859, so never Transmit, Max TX Power or Web PTT. Calls in the tests
 * are made up (N0CALL, the RMS-style N0GW). */
#include <stddef.h>
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../app/dig_cfg2.c"

/* settings.c stands in: one struct, as settings_get/_set keep it */
static struct settings now;
static int sets;

void settings_get(struct settings *s)
{
    *s = now;
}

void settings_set(const struct settings *s)
{
    now = *s;
    sets++;
}

static int call_good_or_empty(const char *c)
{
    int n = 0;

    while (n < DIG_CFG2_CALL_MAX + 1 && c[n])
        n++;
    if (n > DIG_CFG2_CALL_MAX)
        return 0;                       /* not NUL-ended */
    return !c[0] || dig_cfg2_call_ok(c, DIG_CFG2_CALL_MAX + 1);
}

/* every field in range: what a page may be given */
static void check_in_range(const struct dig_cfg2 *c)
{
    CHECK(c->ft8.offset >= DIG_CFG2_FT8_LO && c->ft8.offset <= DIG_CFG2_FT8_HI);
    CHECK(c->ft8.mode >= 0 && c->ft8.mode < DIG_CFG2_FT8_MODES);
    CHECK(c->olivia.mode >= 0 && c->olivia.mode < DIG_CFG2_OLV_MODES);
    CHECK(c->olivia.centre >= DIG_CFG2_OLV_LO && c->olivia.centre <= DIG_CFG2_OLV_HI);
    CHECK(c->ardop.bw == 200 || c->ardop.bw == 500 || c->ardop.bw == 1000 || c->ardop.bw == 2000);
    CHECK(call_good_or_empty(c->ardop.target));
    CHECK(c->wl.route >= 0 && c->wl.route < DIG_CFG2_WL_ROUTES);
    CHECK(call_good_or_empty(c->wl.gw));
    CHECK(c->aprs.minutes >= DIG_CFG2_APRS_LO && c->aprs.minutes <= DIG_CFG2_APRS_HI);
    CHECK(c->kmem.nr >= 1 && c->kmem.nr <= DIG_CFG2_NR_MAX);
    CHECK(c->aprs.ssid >= 0 && c->aprs.ssid <= 15);
    CHECK(c->aprs.path_i >= 0 && c->aprs.path_i < DIG_CFG2_APRS_PATHS);
    CHECK(c->aprs.sym_i >= 0 && c->aprs.sym_i < DIG_CFG2_APRS_SYMS);
    CHECK(dig_cfg2_comment_ok(c->aprs.comment, sizeof c->aprs.comment));
    CHECK(c->navtex.center >= DIG_CFG2_NAVTEX_LO && c->navtex.center <= DIG_CFG2_NAVTEX_HI);
    CHECK(c->wlgw.band_i >= 0 && c->wlgw.band_i < DIG_CFG2_WLGW_BANDS);
    CHECK(c->wlgw.fam_i >= 0 && c->wlgw.fam_i < DIG_CFG2_WLGW_FAMS);
}

/* the layout: the bytes the doc lists, right after the voice pass's
 * (760..775; the branch's padding 728..799 dropped at the int17 merge) */
static void test_layout(void)
{
    CHECK_EQ((int)(offsetof(struct settings, dv_dmr_tg_more) + sizeof(((struct settings *)0)->dv_dmr_tg_more)), DIG_CFG2_FIRST);
    CHECK_EQ((int)offsetof(struct settings, ft8_off), DIG_CFG2_FIRST);
    CHECK_EQ(DIG_CFG2_FIRST, 776);
    CHECK_EQ((int)offsetof(struct settings, ft8_mode), 778);
    CHECK_EQ((int)offsetof(struct settings, olivia_mode), 779);
    CHECK_EQ((int)offsetof(struct settings, olivia_centre), 780);
    CHECK_EQ((int)offsetof(struct settings, ardop_bw), 782);
    CHECK_EQ((int)offsetof(struct settings, ardop_target), 784);
    CHECK_EQ((int)offsetof(struct settings, wl_route), 795);
    CHECK_EQ((int)offsetof(struct settings, wl_gw), 796);
    CHECK_EQ((int)offsetof(struct settings, aprs_min), 807);
    CHECK_EQ((int)offsetof(struct settings, kmem_nr), 808);
    CHECK_EQ((int)offsetof(struct settings, wx_units), DIG_CFG2_END);    /* WEATHER's units after them, then PSKReporter's (test_settings) */
    CHECK_EQ((int)offsetof(struct settings, aprs_ssid), 812);
    CHECK_EQ((int)offsetof(struct settings, aprs_path), 813);
    CHECK_EQ((int)offsetof(struct settings, aprs_sym), 814);
    CHECK_EQ((int)offsetof(struct settings, aprs_comment), 816);
    CHECK_EQ((int)offsetof(struct settings, navtex_center), 856);
    CHECK_EQ((int)offsetof(struct settings, wlgw_band), 858);
    CHECK_EQ((int)offsetof(struct settings, wlgw_fam), 859);
    CHECK_EQ(DIG_CFG2_END, 860);
    /* the transmit bytes are where they were */
    CHECK_EQ((int)offsetof(struct settings, tx_enable), 344);
    CHECK_EQ((int)offsetof(struct settings, tx_max_pct), 345);
    CHECK_EQ((int)offsetof(struct settings, web_ptt), 399);
}

/* an older file (every byte 0 from 776 on) or a reset: each page's own
 * default, the values the pages had before */
static void test_defaults(void)
{
    struct settings s;
    struct dig_cfg2 c;

    memset(&s, 0, sizeof s);
    dig_cfg2_read(&s, &c);
    check_in_range(&c);
    CHECK_EQ(c.ft8.offset, 1500);
    CHECK_EQ(c.ft8.mode, 0);            /* FT8 */
    CHECK_EQ(c.olivia.mode, 0);         /* 8/250 */
    CHECK_EQ(c.olivia.centre, 1500);
    CHECK_EQ(c.ardop.bw, 500);
    CHECK_STR(c.ardop.target, "");
    CHECK_EQ(c.wl.route, 0);            /* CMS telnet */
    CHECK_STR(c.wl.gw, "");
    CHECK_EQ(c.aprs.minutes, 10);
    CHECK_EQ((int)c.kmem.nr, 1);
    CHECK_EQ(c.navtex.center, 1000);
    CHECK_EQ(c.wlgw.band_i, 0);         /* all bands, all modes */
    CHECK_EQ(c.wlgw.fam_i, 0);
}

/* what a page chooses reads back; and 0 in every byte written for a
 * page's own defaults is not needed: the defaults written read back too */
static void test_round_trip(void)
{
    struct settings s;
    struct dig_cfg2 c, d;

    memset(&s, 0, sizeof s);
    dig_cfg2_read(&s, &c);
    c.ft8.offset = 2210;
    c.ft8.mode = 2;                     /* JT65 */
    c.olivia.mode = 5;
    c.olivia.centre = 2700;
    c.ardop.bw = 2000;
    memcpy(c.ardop.target, "N0CALL-10", 10);
    c.wl.route = 1;                     /* ARDOP */
    memcpy(c.wl.gw, "N0GW", 5);
    c.aprs.minutes = 60;
    c.kmem.nr = 9999;
    c.navtex.center = 1415;
    c.wlgw.band_i = DIG_CFG2_WLGW_BANDS - 1;
    c.wlgw.fam_i = DIG_CFG2_WLGW_FAMS - 1;
    dig_cfg2_write(&s, &c);
    dig_cfg2_read(&s, &d);
    CHECK_EQ(d.navtex.center, 1415);
    CHECK_EQ(d.wlgw.band_i, DIG_CFG2_WLGW_BANDS - 1);
    CHECK_EQ(d.wlgw.fam_i, DIG_CFG2_WLGW_FAMS - 1);
    check_in_range(&d);
    CHECK_EQ(d.ft8.offset, 2210);
    CHECK_EQ(d.ft8.mode, 2);
    CHECK_EQ(d.olivia.mode, 5);
    CHECK_EQ(d.olivia.centre, 2700);
    CHECK_EQ(d.ardop.bw, 2000);
    CHECK_STR(d.ardop.target, "N0CALL-10");
    CHECK_EQ(d.wl.route, 1);
    CHECK_STR(d.wl.gw, "N0GW");
    CHECK_EQ(d.aprs.minutes, 60);
    CHECK_EQ((int)d.kmem.nr, 9999);

    /* each band's lower end, and every bandwidth */
    c.ft8.offset = 300;
    c.olivia.centre = 300;
    c.aprs.minutes = 5;
    c.kmem.nr = 1;
    for (int i = 0; i < 4; i++) {
        static const int bws[] = { 200, 500, 1000, 2000 };

        c.ardop.bw = bws[i];
        dig_cfg2_write(&s, &c);
        dig_cfg2_read(&s, &d);
        CHECK_EQ(d.ardop.bw, bws[i]);
    }
    CHECK_EQ(d.ft8.offset, 300);
    CHECK_EQ(d.olivia.centre, 300);
    CHECK_EQ(d.aprs.minutes, 5);
    CHECK_EQ((int)d.kmem.nr, 1);
    for (int m = 0; m < DIG_CFG2_FT8_MODES; m++) {
        c.ft8.mode = m;
        dig_cfg2_write(&s, &c);
        dig_cfg2_read(&s, &d);
        CHECK_EQ(d.ft8.mode, m);
    }
}

/* out of range when written: kept as the default, not clamped to an end */
static void test_refused(void)
{
    struct settings s;
    struct dig_cfg2 c, d;

    memset(&s, 0, sizeof s);
    dig_cfg2_read(&s, &c);
    c.ft8.offset = 2601;
    c.ft8.mode = 3;
    c.olivia.mode = 6;
    c.olivia.centre = 299;
    c.ardop.bw = 750;
    memcpy(c.ardop.target, "n0call", 7);    /* lower case: the page makes it upper first */
    c.wl.route = -1;
    memcpy(c.wl.gw, "N0 GW", 6);
    c.aprs.minutes = 4;
    c.kmem.nr = 10000;
    c.navtex.center = 384;
    c.wlgw.band_i = DIG_CFG2_WLGW_BANDS;
    c.wlgw.fam_i = -1;
    dig_cfg2_write(&s, &c);
    for (int b = DIG_CFG2_FIRST; b < DIG_CFG2_END; b++)
        CHECK_EQ(((uint8_t *)&s)[b], 0);
    dig_cfg2_read(&s, &d);
    check_in_range(&d);
    CHECK_EQ(d.ft8.offset, 1500);
    CHECK_EQ(d.aprs.minutes, 10);
    CHECK_EQ((int)d.kmem.nr, 1);
    CHECK_STR(d.ardop.target, "");
}

/* @n in @s */
static int has(const char *s, const char *n)
{
    for (; *s; s++) {
        int k = 0;

        while (n[k] && s[k] == n[k])
            k++;
        if (!n[k])
            return 1;
    }
    return 0;
}

/* APRS's beacon words: the defaults are what it always sent; each choice
 * reads back; a bad SSID, path, symbol or comment is refused (the
 * default), never clamped or cut */
static void test_aprs(void)
{
    struct settings s;
    struct dig_cfg2 c, d;
    char long37[38];

    memset(&s, 0, sizeof s);
    dig_cfg2_read(&s, &c);
    CHECK_EQ(c.aprs.ssid, 7);
    CHECK_STR(dig_cfg2_aprs_path(c.aprs.path_i), "WIDE1-1,WIDE2-1");
    CHECK_STR(dig_cfg2_aprs_symbol(c.aprs.sym_i), "/[");
    CHECK_STR(c.aprs.comment, "ShackBox");
    for (int i = 0; i < DIG_CFG2_APRS_PATHS; i++) {
        const char *p = dig_cfg2_aprs_path(i);

        CHECK(strlen(p) > 0 && strlen(p) < 16);         /* aprs_tx.c's b.path */
        CHECK(!has(p, "WIDE3") && !has(p, "WIDE7"));      /* only short paths */
    }
    for (int i = 0; i < DIG_CFG2_APRS_SYMS; i++) {
        const char *y = dig_cfg2_aprs_symbol(i);

        CHECK(strlen(y) == 2 && (y[0] == '/' || y[0] == '\\') && y[1] > 0x20 && y[1] < 0x7F);
        CHECK(dig_cfg2_aprs_symbol_name(i)[0] != 0);
    }
    CHECK_STR(dig_cfg2_aprs_path(-1), "WIDE1-1,WIDE2-1");       /* out of range: the first */
    CHECK_STR(dig_cfg2_aprs_symbol(DIG_CFG2_APRS_SYMS), "/[");

    for (int ssid = 0; ssid <= 15; ssid++)
        for (int p = 0; p < DIG_CFG2_APRS_PATHS; p++)
            for (int y = 0; y < DIG_CFG2_APRS_SYMS; y++) {
                c.aprs.ssid = ssid;
                c.aprs.path_i = p;
                c.aprs.sym_i = y;
                dig_cfg2_write(&s, &c);
                dig_cfg2_read(&s, &d);
                CHECK_EQ(d.aprs.ssid, ssid);
                CHECK_EQ(d.aprs.path_i, p);
                CHECK_EQ(d.aprs.sym_i, y);
            }
    memcpy(c.aprs.comment, "73 from the road", 17);
    dig_cfg2_write(&s, &c);
    dig_cfg2_read(&s, &d);
    CHECK_STR(d.aprs.comment, "73 from the road");
    memset(long37, 'A', 36);
    long37[36] = 0;
    CHECK(dig_cfg2_comment_ok(long37, 37));     /* 36: the most */
    memcpy(c.aprs.comment, long37, 37);
    dig_cfg2_write(&s, &c);
    dig_cfg2_read(&s, &d);
    CHECK_STR(d.aprs.comment, long37);

    /* refused: the default kept, nothing cut */
    long37[36] = 'A';
    long37[37] = 0;
    CHECK(!dig_cfg2_comment_ok(long37, 38));
    CHECK(!dig_cfg2_comment_ok("a|b", 4));
    CHECK(!dig_cfg2_comment_ok("a~b", 4));
    CHECK(!dig_cfg2_comment_ok("tab\there", 10));
    CHECK(!dig_cfg2_comment_ok("", 1));
    memcpy(c.aprs.comment, "bad|one", 8);
    c.aprs.ssid = 16;
    c.aprs.path_i = DIG_CFG2_APRS_PATHS;
    c.aprs.sym_i = -1;
    dig_cfg2_write(&s, &c);
    CHECK_EQ(s.aprs_ssid | s.aprs_path | s.aprs_sym, 0);
    CHECK_EQ(s.aprs_comment[0], 0);
    dig_cfg2_read(&s, &d);
    CHECK_EQ(d.aprs.ssid, 7);
    CHECK_STR(d.aprs.comment, "ShackBox");
}

/* the console's "aprs set": each name and its values; anything else
 * refused with nothing changed */
static void test_aprs_set(void)
{
    struct settings s;
    struct dig_cfg2 c, before;

    memset(&s, 0, sizeof s);
    dig_cfg2_read(&s, &c);
    CHECK_EQ(dig_cfg2_aprs_set(&c, "ssid", "0"), 0);
    CHECK_EQ(c.aprs.ssid, 0);
    CHECK_EQ(dig_cfg2_aprs_set(&c, "SSID", "15"), 0);
    CHECK_EQ(c.aprs.ssid, 15);
    CHECK_EQ(dig_cfg2_aprs_set(&c, "path", "4"), 0);
    CHECK_STR(dig_cfg2_aprs_path(c.aprs.path_i), "WIDE2-2");
    CHECK_EQ(dig_cfg2_aprs_set(&c, "path", "wide1-1"), 0);
    CHECK_STR(dig_cfg2_aprs_path(c.aprs.path_i), "WIDE1-1");
    CHECK_EQ(dig_cfg2_aprs_set(&c, "symbol", "rv"), 0);
    CHECK_STR(dig_cfg2_aprs_symbol(c.aprs.sym_i), "/R");
    CHECK_EQ(dig_cfg2_aprs_set(&c, "symbol", "/>"), 0);
    CHECK_STR(dig_cfg2_aprs_symbol_name(c.aprs.sym_i), "car");
    CHECK_EQ(dig_cfg2_aprs_set(&c, "symbol", "1"), 0);
    CHECK_STR(dig_cfg2_aprs_symbol(c.aprs.sym_i), "/[");
    CHECK_EQ(dig_cfg2_aprs_set(&c, "comment", "QRV 146.52"), 0);
    CHECK_STR(c.aprs.comment, "QRV 146.52");
    CHECK_EQ(dig_cfg2_aprs_set(&c, "comment", "-"), 0);
    CHECK_STR(c.aprs.comment, "ShackBox");

    before = c;
    CHECK_EQ(dig_cfg2_aprs_set(&c, "ssid", "16"), DIG_CFG2_SET_REFUSED);
    CHECK_EQ(dig_cfg2_aprs_set(&c, "ssid", "-1"), DIG_CFG2_SET_REFUSED);
    CHECK_EQ(dig_cfg2_aprs_set(&c, "ssid", ""), DIG_CFG2_SET_REFUSED);
    CHECK_EQ(dig_cfg2_aprs_set(&c, "ssid", "0007"), DIG_CFG2_SET_REFUSED);
    CHECK_EQ(dig_cfg2_aprs_set(&c, "path", "0"), DIG_CFG2_SET_REFUSED);
    CHECK_EQ(dig_cfg2_aprs_set(&c, "path", "5"), DIG_CFG2_SET_REFUSED);
    CHECK_EQ(dig_cfg2_aprs_set(&c, "path", "WIDE7-7"), DIG_CFG2_SET_REFUSED);
    CHECK_EQ(dig_cfg2_aprs_set(&c, "symbol", "8"), DIG_CFG2_SET_REFUSED);
    CHECK_EQ(dig_cfg2_aprs_set(&c, "symbol", "/r"), DIG_CFG2_SET_REFUSED);    /* codes as typed */
    CHECK_EQ(dig_cfg2_aprs_set(&c, "comment", "a|b"), DIG_CFG2_SET_REFUSED);
    CHECK_EQ(dig_cfg2_aprs_set(&c, "comment", "0123456789012345678901234567890123456"),
             DIG_CFG2_SET_REFUSED);     /* 37: one too many, not cut */
    CHECK_EQ(dig_cfg2_aprs_set(&c, "comment", ""), DIG_CFG2_SET_REFUSED);
    CHECK_EQ(dig_cfg2_aprs_set(&c, "beacon", "on"), DIG_CFG2_SET_NONAME);   /* no such thing */
    CHECK_EQ(dig_cfg2_aprs_set(&c, "transmit", "1"), DIG_CFG2_SET_NONAME);
    CHECK_EQ(dig_cfg2_aprs_set(&c, 0, "1"), DIG_CFG2_SET_NONAME);
    CHECK_EQ(memcmp(&c, &before, sizeof c), 0);
}

/* the call check itself */
static void test_calls(void)
{
    char eleven[12] = "N0CALL-1234";

    CHECK(dig_cfg2_call_ok("N0CALL", 11));
    CHECK(dig_cfg2_call_ok("N0CALL-10", 11));
    CHECK(!dig_cfg2_call_ok("", 11));
    CHECK(!dig_cfg2_call_ok("n0call", 11));
    CHECK(!dig_cfg2_call_ok("N0/CALL", 11));
    CHECK(!dig_cfg2_call_ok(eleven, 12));       /* 11 characters: one too many */
    CHECK(!dig_cfg2_call_ok("N0CALL", 6));      /* no NUL within the size */
}

/* any byte value in 776..859: each field in range (a damaged or newer file) */
static void test_damaged(void)
{
    struct settings s;
    struct dig_cfg2 c;
    unsigned seed = 12345;

    for (int v = 0; v < 256; v++) {
        memset(&s, 0, sizeof s);
        for (int b = DIG_CFG2_FIRST; b < DIG_CFG2_END; b++)
            ((uint8_t *)&s)[b] = (uint8_t)v;
        dig_cfg2_read(&s, &c);
        check_in_range(&c);
    }
    for (int k = 0; k < 20000; k++) {
        memset(&s, 0, sizeof s);
        for (int b = DIG_CFG2_FIRST; b < DIG_CFG2_END; b++) {
            seed = seed * 1103515245u + 12345u;
            ((uint8_t *)&s)[b] = (uint8_t)(seed >> 16);
        }
        dig_cfg2_read(&s, &c);
        check_in_range(&c);
    }
}

/* writing changes bytes 776..859 only: Transmit stays OFF (and every other
 * byte, Max TX Power and Web PTT among them, as it was) */
static void test_only_ours(void)
{
    struct settings s, before;
    struct dig_cfg2 c;

    memset(&s, 0xA5, sizeof s);
    s.tx_enable = 0;
    s.tx_max_pct = 1;
    s.web_ptt = 0;
    before = s;
    dig_cfg2_read(&s, &c);
    c.ft8.offset = 1700;
    memcpy(c.wl.gw, "N0GW-5", 7);
    dig_cfg2_write(&s, &c);
    for (int b = 0; b < (int)sizeof s; b++)
        if (b < DIG_CFG2_FIRST || b >= DIG_CFG2_END)
            CHECK_EQ(((uint8_t *)&s)[b], ((uint8_t *)&before)[b]);
    CHECK_EQ(s.tx_enable, 0);
    CHECK_EQ(s.tx_max_pct, 1);
    CHECK_EQ(s.web_ptt, 0);
}

/* load / store go through settings_get / _set */
static void test_load_store(void)
{
    struct dig_cfg2 c;

    memset(&now, 0, sizeof now);
    now.tx_max_pct = 1;
    sets = 0;
    dig_cfg2_load(&c);
    CHECK_EQ(c.ardop.bw, 500);
    c.ardop.bw = 1000;
    c.kmem.nr = 42;
    dig_cfg2_store(&c);
    CHECK_EQ(sets, 1);
    CHECK_EQ(now.ardop_bw, 1000);
    CHECK_EQ((int)now.kmem_nr, 42);
    CHECK_EQ(now.tx_enable, 0);
    CHECK_EQ(now.tx_max_pct, 1);
    dig_cfg2_load(&c);
    CHECK_EQ((int)c.kmem.nr, 42);
}

int main(void)
{
    test_layout();
    test_defaults();
    test_round_trip();
    test_refused();
    test_calls();
    test_aprs();
    test_aprs_set();
    test_damaged();
    test_only_ours();
    test_load_store();
    return check_done("test_dig_cfg2");
}
