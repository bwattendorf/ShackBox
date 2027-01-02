/* MENU > MAPS > WEATHER's words: see wx.h */
#include "lib.h"
#include "wx.h"

#define WX_UNIT_ALL (SBX_WX_UNIT_C | SBX_WX_UNIT_KMH | SBX_WX_UNIT_HPA | SBX_WX_UNIT_KM)

static const uint8_t bit[WX_QUANTITIES] = { SBX_WX_UNIT_C, SBX_WX_UNIT_KMH, SBX_WX_UNIT_HPA, SBX_WX_UNIT_KM };

uint8_t wx_units_of(uint8_t saved)
{
    return saved & WX_UNIT_ALL;
}

uint8_t wx_units_switch(uint8_t units, int q)
{
    units = wx_units_of(units);
    return q >= 0 && q < WX_QUANTITIES ? (uint8_t)(units ^ bit[q]) : units;
}

int wx_round10(int32_t x10)
{
    return (int)(x10 >= 0 ? (x10 + 5) / 10 : -((-x10 + 5) / 10));
}

int wx_place(const struct sbx_wx_status *st)
{
    return st->city[0] ? WX_PLACE_TOWN : st->source == 1 ? WX_PLACE_HERE : WX_PLACE_NONE;
}

void wx_age_text(int32_t age, char *out, int size)
{
    if (age < 0)
        format(out, size, "?");
    else if (age < 3600)
        format(out, size, "%d min", (int)(age / 60));
    else if (age < 2 * 86400)
        format(out, size, "%d h %d min", (int)(age / 3600), (int)(age % 3600 / 60));
    else
        format(out, size, "%d days", (int)(age / 86400));
}

/* @n appended with @fmt's one int or string, as format() */
#define ADD(...) (n += n < size ? format(out + n, size - n, __VA_ARGS__) : 0)

void wx_period_text(void *wx, const struct sbx_wx_period *p, char *out, int size)
{
    int n = 0;

    out[0] = 0;
    ADD("%s ", p->name[0] ? p->name : "?");
    if (p->has_temp > 0)
        ADD(" %d%s", wx_round10(p->temp_x10), sbx_wx_unit_label_in(wx, 0));
    if (p->pop >= 0)
        ADD("  %d%%", (int)p->pop);
    if (p->wind_lo_x10 >= 0 && p->wind_hi_x10 > p->wind_lo_x10)
        ADD("  %s %d-%d %s", p->wind_dir_name, wx_round10(p->wind_lo_x10), wx_round10(p->wind_hi_x10),
            sbx_wx_unit_label_in(wx, 1));
    else if (p->wind_lo_x10 >= 0)
        ADD("  %s %d %s", p->wind_dir_name, wx_round10(p->wind_lo_x10), sbx_wx_unit_label_in(wx, 1));
    if (p->text[0])
        ADD("  %s", p->text);
}

/* The UTC weekday of a UTC-seconds time (1970-01-01 was a Thursday). */
static const char *wx_weekday(uint32_t t)
{
    static const char *const d[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    return d[(t / 86400 + 4) % 7];
}

void wx_day_text(void *wx, const struct sbx_wx_day *d, char *out, int size)
{
    int n = 0;

    out[0] = 0;
    ADD("%s ", wx_weekday(d->date));
    if (d->has_hi > 0 && d->has_lo > 0)
        ADD(" %d/%d%s", wx_round10(d->hi_x10), wx_round10(d->lo_x10), sbx_wx_unit_label_in(wx, 0));
    else if (d->has_hi > 0)
        ADD(" %d%s", wx_round10(d->hi_x10), sbx_wx_unit_label_in(wx, 0));
    if (d->pop >= 0)
        ADD("  %d%%", (int)d->pop);
    if (d->wind_hi_x10 >= 0)
        ADD("  %s %d %s", d->wind_dir_name, wx_round10(d->wind_hi_x10), sbx_wx_unit_label_in(wx, 1));
    if (d->text[0])
        ADD("  %s", d->text);
}

void wx_hour_text(void *wx, const struct sbx_wx_hour *h, char *out, int size)
{
    int n = 0;

    out[0] = 0;
    ADD("%02dz", (int)(h->time / 3600 % 24));   /* the hour, UTC */
    if (h->has_temp > 0)
        ADD(" %d%s", wx_round10(h->temp_x10), sbx_wx_unit_label_in(wx, 0));
    if (h->pop >= 0)
        ADD("  %d%%", (int)h->pop);
    if (h->wind_x10 >= 0)
        ADD("  %s %d %s", h->wind_dir_name, wx_round10(h->wind_x10), sbx_wx_unit_label_in(wx, 1));
    if (h->text[0])
        ADD("  %s", h->text);
}

void wx_current_text(void *wx, const struct sbx_wx_current *c, char *out, int size)
{
    int n = 0;

    out[0] = 0;
    ADD("Now");
    if (c->has_temp > 0)
        ADD(" %d%s", wx_round10(c->temp_x10), sbx_wx_unit_label_in(wx, 0));
    if (c->has_feels > 0)
        ADD(" (feels %d%s)", wx_round10(c->feels_x10), sbx_wx_unit_label_in(wx, 0));
    if (c->wind_x10 >= 0)
        ADD(", %s %d %s", c->wind_dir_name, wx_round10(c->wind_x10), sbx_wx_unit_label_in(wx, 1));
    if (c->gust_x10 > 0)
        ADD(" gusts %d", wx_round10(c->gust_x10));
    if (c->press > 0 && c->press_dec == 2)
        ADD(", %d.%02d %s", (int)(c->press / 100), (int)(c->press % 100), sbx_wx_unit_label_in(wx, 2));
    else if (c->press > 0)
        ADD(", %d.%d %s", (int)(c->press / 10), (int)(c->press % 10), sbx_wx_unit_label_in(wx, 2));
    if (c->rh >= 0)
        ADD(", %d%%", (int)c->rh);
    if (c->text[0])
        ADD("  %s", c->text);
}

void wx_space_text(const struct sbx_wx_space *s, char *out, int size)
{
    int n = 0;

    out[0] = 0;
    if (s->sfi_x10 >= 0)
        ADD("SFI %d  ", wx_round10(s->sfi_x10));
    if (s->kp_x100 >= 0)
        ADD("Kp %d.%02d  ", (int)(s->kp_x100 / 100), (int)(s->kp_x100 % 100));
    if (s->a >= 0)
        ADD("A %d  ", (int)s->a);
    if (s->r >= 0 && s->s >= 0 && s->g >= 0)
        ADD("R%d S%d G%d", (int)s->r, (int)s->s, (int)s->g);
    while (n > 0 && n <= size && out[n - 1] == ' ')
        out[--n] = 0;
}

const char *wx_res_name(int res)
{
    static const char *const names[] = {
        [SBX_WX_RES_POINTS] = "the forecast grid", [SBX_WX_RES_ALERTS] = "alerts",
        [SBX_WX_RES_FORECAST] = "the forecast", [SBX_WX_RES_STATIONS] = "the station list",
        [SBX_WX_RES_OBS] = "the conditions now", [SBX_WX_RES_SCALES] = "the NOAA scales",
        [SBX_WX_RES_KP] = "Kp", [SBX_WX_RES_F107] = "the solar flux", [SBX_WX_RES_GEOMAG] = "the A index",
        [SBX_WX_RES_WORLD] = "the forecast",
    };

    return res > 0 && res < (int)(sizeof names / sizeof names[0]) && names[res] ? names[res] : "?";
}
