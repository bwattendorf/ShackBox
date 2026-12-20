/* The second settings pass's data-page choices: see dig_cfg2.h */
#include <stddef.h>
#include "lib.h"
#include "dig_cfg2.h"

_Static_assert(offsetof(struct settings, ft8_off) == DIG_CFG2_FIRST, "dig_cfg2's first byte");
_Static_assert(sizeof(struct settings) == DIG_CFG2_END, "dig_cfg2's bytes are the last");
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
