/* The second settings pass's data-page choices: see dig_cfg2.h */
#include <stddef.h>
#include "lib.h"
#include "dig_cfg2.h"

_Static_assert(offsetof(struct settings, ft8_off) == DIG_CFG2_FIRST, "dig_cfg2's first byte");
/* its bytes end where the next pass's begin (860: WEATHER's units, then
 * PSKReporter's 861) */
_Static_assert(offsetof(struct settings, wx_units) == DIG_CFG2_END, "dig_cfg2's bytes end where WEATHER's units start");
_Static_assert(sizeof(((struct settings *)0)->ardop_target) == DIG_CFG2_CALL_MAX + 1, "a target fits");
_Static_assert(sizeof(((struct settings *)0)->wl_gw) == DIG_CFG2_CALL_MAX + 1, "a gateway fits");

int dig_cfg2_call_ok(const char *call, int size)
{
    int n;

    for (n = 0; n < size && call[n]; n++) {
        char ch = call[n];

        if (n >= DIG_CFG2_CALL_MAX || !((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-'))
            return 0;
    }
    return n > 0 && n < size;           /* not empty, NUL-ended */
}

/* a saved call: kept only if good, else "" (none typed) */
static void call_get(const char *saved, char *out)
{
    memset(out, 0, DIG_CFG2_CALL_MAX + 1);
    if (dig_cfg2_call_ok(saved, DIG_CFG2_CALL_MAX + 1))
        memcpy(out, saved, strlen(saved));
}

_Static_assert(sizeof(((struct settings *)0)->aprs_comment) == DIG_CFG2_COMMENT_MAX + 1, "a comment fits");

#define APRS_COMMENT_DEF "ShackBox"     /* aprs_tx.h APRS_TX_COMMENT */

/* APRS 1.0.1's primary symbol table, a few a station on the move uses */
static const char *const paths[DIG_CFG2_APRS_PATHS] = {
    "WIDE1-1,WIDE2-1", "WIDE1-1", "WIDE2-1", "WIDE2-2",
};
static const char *const symbols[DIG_CFG2_APRS_SYMS][2] = {
    { "/[", "person" }, { "/>", "car" }, { "/R", "RV" }, { "/k", "truck" },
    { "/j", "jeep" }, { "/;", "campground" }, { "/-", "house" },
};

const char *dig_cfg2_aprs_path(int i)
{
    return paths[i >= 0 && i < DIG_CFG2_APRS_PATHS ? i : 0];
}

const char *dig_cfg2_aprs_symbol(int i)
{
    return symbols[i >= 0 && i < DIG_CFG2_APRS_SYMS ? i : 0][0];
}

const char *dig_cfg2_aprs_symbol_name(int i)
{
    return symbols[i >= 0 && i < DIG_CFG2_APRS_SYMS ? i : 0][1];
}

int dig_cfg2_comment_ok(const char *text, int size)
{
    int n;

    for (n = 0; n < size && text[n]; n++)
        if (n >= DIG_CFG2_COMMENT_MAX || text[n] < 0x20 || text[n] > 0x7E || text[n] == '|' || text[n] == '~')
            return 0;
    return n > 0 && n < size;
}

/* the same text, case ignored */
static int same(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a >= 'a' && *a <= 'z' ? (char)(*a - 32) : *a;
        char y = *b >= 'a' && *b <= 'z' ? (char)(*b - 32) : *b;

        if (x != y)
            return 0;
    }
    return *a == *b;
}

/* 0..@hi typed as up to 3 digits: the number; else -1 */
static int small_number(const char *t, int hi)
{
    int v = 0, n = 0;

    for (; t[n]; n++) {
        if (t[n] < '0' || t[n] > '9' || n >= 3)
            return -1;
        v = v * 10 + (t[n] - '0');
    }
    return n && v <= hi ? v : -1;
}

int dig_cfg2_aprs_set(struct dig_cfg2 *c, const char *name, const char *value)
{
    int v;

    if (!name || !value)
        return DIG_CFG2_SET_NONAME;
    if (same(name, "ssid")) {
        if ((v = small_number(value, 15)) < 0)
            return DIG_CFG2_SET_REFUSED;
        c->aprs.ssid = v;
    } else if (same(name, "path")) {
        v = small_number(value, DIG_CFG2_APRS_PATHS);
        for (int i = 0; v < 1 && i < DIG_CFG2_APRS_PATHS; i++)
            if (same(value, paths[i]))
                v = i + 1;
        if (v < 1)
            return DIG_CFG2_SET_REFUSED;
        c->aprs.path_i = v - 1;
    } else if (same(name, "symbol")) {
        v = small_number(value, DIG_CFG2_APRS_SYMS);
        for (int i = 0; v < 1 && i < DIG_CFG2_APRS_SYMS; i++)
            if (same(value, symbols[i][1]) || !strcmp(value, symbols[i][0]))
                v = i + 1;
        if (v < 1)
            return DIG_CFG2_SET_REFUSED;
        c->aprs.sym_i = v - 1;
    } else if (same(name, "comment")) {
        const char *t = !strcmp(value, "-") ? APRS_COMMENT_DEF : value;

        if (!dig_cfg2_comment_ok(t, DIG_CFG2_COMMENT_MAX + 1))
            return DIG_CFG2_SET_REFUSED;
        memset(c->aprs.comment, 0, sizeof c->aprs.comment);
        memcpy(c->aprs.comment, t, strlen(t));
    } else {
        return DIG_CFG2_SET_NONAME;
    }
    return 0;
}

static int in(int v, int lo, int hi)
{
    return v >= lo && v <= hi;
}

static int bw_ok(int bw)
{
    return bw == 200 || bw == 500 || bw == 1000 || bw == 2000;
}

void dig_cfg2_read(const struct settings *s, struct dig_cfg2 *c)
{
    memset(c, 0, sizeof *c);
    c->ft8.offset = in(s->ft8_off, DIG_CFG2_FT8_LO, DIG_CFG2_FT8_HI) ? s->ft8_off : DIG_CFG2_FT8_OFF;
    c->ft8.mode = in(s->ft8_mode, 1, DIG_CFG2_FT8_MODES) ? s->ft8_mode - 1 : 0;
    c->olivia.mode = in(s->olivia_mode, 1, DIG_CFG2_OLV_MODES) ? s->olivia_mode - 1 : 0;
    c->olivia.centre = in(s->olivia_centre, DIG_CFG2_OLV_LO, DIG_CFG2_OLV_HI) ? s->olivia_centre
                                                                              : DIG_CFG2_OLV_CENTRE;
    c->ardop.bw = bw_ok(s->ardop_bw) ? s->ardop_bw : DIG_CFG2_ARDOP_BW;
    call_get(s->ardop_target, c->ardop.target);
    c->wl.route = in(s->wl_route, 1, DIG_CFG2_WL_ROUTES) ? s->wl_route - 1 : 0;
    call_get(s->wl_gw, c->wl.gw);
    c->aprs.minutes = in(s->aprs_min, DIG_CFG2_APRS_LO, DIG_CFG2_APRS_HI) ? s->aprs_min : DIG_CFG2_APRS_MIN;
    c->kmem.nr = s->kmem_nr >= 1 && s->kmem_nr <= DIG_CFG2_NR_MAX ? s->kmem_nr : 1;
    c->aprs.ssid = in(s->aprs_ssid, 1, 16) ? s->aprs_ssid - 1 : DIG_CFG2_APRS_SSID;
    c->aprs.path_i = in(s->aprs_path, 1, DIG_CFG2_APRS_PATHS) ? s->aprs_path - 1 : 0;
    c->aprs.sym_i = in(s->aprs_sym, 1, DIG_CFG2_APRS_SYMS) ? s->aprs_sym - 1 : 0;
    if (dig_cfg2_comment_ok(s->aprs_comment, sizeof s->aprs_comment))
        memcpy(c->aprs.comment, s->aprs_comment, strlen(s->aprs_comment) + 1);
    else
        memcpy(c->aprs.comment, APRS_COMMENT_DEF, sizeof APRS_COMMENT_DEF);
    c->navtex.center = in(s->navtex_center, DIG_CFG2_NAVTEX_LO, DIG_CFG2_NAVTEX_HI) ? s->navtex_center
                                                                                   : DIG_CFG2_NAVTEX_DEF;
    c->wlgw.band_i = in(s->wlgw_band, 1, DIG_CFG2_WLGW_BANDS) ? s->wlgw_band - 1 : 0;
    c->wlgw.fam_i = in(s->wlgw_fam, 1, DIG_CFG2_WLGW_FAMS) ? s->wlgw_fam - 1 : 0;
}

/* @call into @saved if good, else all 0 */
static void call_put(char *saved, const char *call)
{
    memset(saved, 0, DIG_CFG2_CALL_MAX + 1);
    if (dig_cfg2_call_ok(call, DIG_CFG2_CALL_MAX + 1))
        memcpy(saved, call, strlen(call));
}

void dig_cfg2_write(struct settings *s, const struct dig_cfg2 *c)
{
    s->ft8_off = in(c->ft8.offset, DIG_CFG2_FT8_LO, DIG_CFG2_FT8_HI) ? (uint16_t)c->ft8.offset : 0;
    s->ft8_mode = in(c->ft8.mode, 0, DIG_CFG2_FT8_MODES - 1) ? (uint8_t)(c->ft8.mode + 1) : 0;
    s->olivia_mode = in(c->olivia.mode, 0, DIG_CFG2_OLV_MODES - 1) ? (uint8_t)(c->olivia.mode + 1) : 0;
    s->olivia_centre = in(c->olivia.centre, DIG_CFG2_OLV_LO, DIG_CFG2_OLV_HI) ? (uint16_t)c->olivia.centre : 0;
    s->ardop_bw = bw_ok(c->ardop.bw) ? (uint16_t)c->ardop.bw : 0;
    call_put(s->ardop_target, c->ardop.target);
    s->wl_route = in(c->wl.route, 0, DIG_CFG2_WL_ROUTES - 1) ? (uint8_t)(c->wl.route + 1) : 0;
    call_put(s->wl_gw, c->wl.gw);
    s->aprs_min = in(c->aprs.minutes, DIG_CFG2_APRS_LO, DIG_CFG2_APRS_HI) ? (uint8_t)c->aprs.minutes : 0;
    s->kmem_nr = c->kmem.nr >= 1 && c->kmem.nr <= DIG_CFG2_NR_MAX ? c->kmem.nr : 0;
    s->aprs_ssid = in(c->aprs.ssid, 0, 15) && c->aprs.ssid != DIG_CFG2_APRS_SSID ? (uint8_t)(c->aprs.ssid + 1) : 0;
    s->aprs_path = in(c->aprs.path_i, 1, DIG_CFG2_APRS_PATHS - 1) ? (uint8_t)(c->aprs.path_i + 1) : 0;
    s->aprs_sym = in(c->aprs.sym_i, 1, DIG_CFG2_APRS_SYMS - 1) ? (uint8_t)(c->aprs.sym_i + 1) : 0;
    s->pad815 = 0;
    memset(s->aprs_comment, 0, sizeof s->aprs_comment);
    if (dig_cfg2_comment_ok(c->aprs.comment, sizeof c->aprs.comment) && strcmp(c->aprs.comment, APRS_COMMENT_DEF))
        memcpy(s->aprs_comment, c->aprs.comment, strlen(c->aprs.comment));
    s->pad855 = 0;                      /* 853, 854: the FT8 page's own (ft8_list.h) */
    s->navtex_center = in(c->navtex.center, DIG_CFG2_NAVTEX_LO, DIG_CFG2_NAVTEX_HI) ? (uint16_t)c->navtex.center : 0;
    s->wlgw_band = in(c->wlgw.band_i, 1, DIG_CFG2_WLGW_BANDS - 1) ? (uint8_t)(c->wlgw.band_i + 1) : 0;
    s->wlgw_fam = in(c->wlgw.fam_i, 1, DIG_CFG2_WLGW_FAMS - 1) ? (uint8_t)(c->wlgw.fam_i + 1) : 0;
}

void dig_cfg2_load(struct dig_cfg2 *c)
{
    struct settings s;

    settings_get(&s);
    dig_cfg2_read(&s, c);
}

void dig_cfg2_store(const struct dig_cfg2 *c)
{
    struct settings s;

    settings_get(&s);
    dig_cfg2_write(&s, c);
    settings_set(&s);                   /* not changed: nothing to save */
}
