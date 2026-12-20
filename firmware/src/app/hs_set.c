/* The hotspot's settings: see hs_set.h */
#include "lib.h"
#include "hs_core.h"
#include "hs_set.h"

const char *hs_set_net_name(int net)
{
    switch (net) {
    case HSN_DMR: return "DMR";
    case HSN_YSF: return "YSF";
    case HSN_M17: return "M17";
    default:      return "DExtra";
    }
}

const char *hs_set_name(int f)
{
    static const char *const names[HSF_N] = {
        "NET", "SERVER", "PORT", "PASSWORD", "OPTIONS", "SLOT", "CC", "ESSID", "FREQ", "MODULE", "POSITION", "TG",
    };

    return f >= 0 && f < HSF_N ? names[f] : "";
}

/* digits only, at most @max: 0 and the value; "" is 0 */
static int number(const char *t, uint32_t max, uint32_t *v)
{
    *v = 0;
    for (; *t; t++) {
        if (*t < '0' || *t > '9' || *v > (max - (uint32_t)(*t - '0')) / 10)
            return -1;
        *v = *v * 10 + (uint32_t)(*t - '0');
    }
    return 0;
}

static int host_ok(const char *t)
{
    int n = 0;

    for (; t[n]; n++)
        if (!((t[n] >= 'A' && t[n] <= 'Z') || (t[n] >= 'a' && t[n] <= 'z') || (t[n] >= '0' && t[n] <= '9') ||
              t[n] == '.' || t[n] == '-'))
            return 0;
    return n < 40;
}

/* "446.5", "446.50000", "446": Hz; 0 for ""; -1 a bad one */
static int mhz(const char *t, uint32_t *hz)
{
    uint32_t v = 0, frac = 0, scale = 1000000;
    int digits = 0;

    *hz = 0;
    if (!*t)
        return 0;
    for (; *t >= '0' && *t <= '9'; t++, digits++)
        if ((v = v * 10 + (uint32_t)(*t - '0')) > 4000)
            return -1;
    if (*t == '.')
        for (t++; *t >= '0' && *t <= '9'; t++)
            if (scale > 1) {
                scale /= 10;
                frac += (uint32_t)(*t - '0') * scale;
            }
    if (*t || !digits)
        return -1;
    *hz = v * 1000000 + frac;
    return 0;
}

const char *hs_set_field(struct settings *s, int f, const char *t)
{
    uint32_t v;
    int n = (int)strlen(t);

    switch (f) {
    case HSF_SERVER:
        if (!host_ok(t))
            return "letters, digits, '.', '-'";
        memset(s->hsx_host, 0, sizeof s->hsx_host);
        memcpy(s->hsx_host, t, (unsigned)n);
        return 0;
    case HSF_PORT:
        if (number(t, 65535, &v))
            return "a port: 1 to 65535, or empty";
        s->hsx_port = (uint16_t)v;
        return 0;
    case HSF_PASS:
        if (n >= (int)sizeof s->hsx_pass)
            return "at most 23 characters";
        for (int i = 0; i < n; i++)
            if (t[i] < 0x21 || t[i] > 0x7E)
                return "no spaces";
        memset(s->hsx_pass, 0, sizeof s->hsx_pass);
        memcpy(s->hsx_pass, t, (unsigned)n);
        return 0;
    case HSF_OPTS:
        if (n >= (int)sizeof s->hsx_opts)
            return "at most 63 characters";
        for (int i = 0; i < n; i++)
            if (t[i] < 0x20 || t[i] > 0x7E)
                return "printable characters only";
        memset(s->hsx_opts, 0, sizeof s->hsx_opts);
        memcpy(s->hsx_opts, t, (unsigned)n);
        return 0;
    case HSF_ESSID:
        if (number(t, 99, &v))
            return "0 to 99";
        s->hsx_essid = (uint8_t)v;
        return 0;
    case HSF_FREQ:
        if (mhz(t, &v))
            return "MHz, as 446.5";
        s->hsx_rx_hz = v;
        return 0;
    case HSF_TG:        /* a DMR talk group, 1..16776415 (hs_core.h hs_dmr_id_ok); "" none */
        if (number(t, 16776415, &v))
            return "a talk group: 1 to 16776415, or empty";
        s->hsx_tg = v;
        return 0;
    }
    return "not typed";
}

void hs_set_next(struct settings *s, int f)
{
    switch (f) {
    case HSF_NET:       /* 0 DExtra, then DMR, YSF, M17, back to DExtra */
        s->hsx_net = s->hsx_net >= HSN_DMR && s->hsx_net < HSN_M17 ? (uint8_t)(s->hsx_net + 1) :
                     s->hsx_net == HSN_M17 ? 0 : HSN_DMR;
        break;
    case HSF_SLOT:
        s->hsx_slot = s->hsx_slot == 1 ? 2 : 1;
        break;
    case HSF_CC:
        s->hsx_cc = s->hsx_cc >= 1 && s->hsx_cc < 15 ? (uint8_t)(s->hsx_cc + 1) : s->hsx_cc == 15 ? 1 : 2;
        break;
    case HSF_MOD:
        s->hsx_mod = s->hsx_mod >= 'A' && s->hsx_mod < 'Z' ? (uint8_t)(s->hsx_mod + 1) :
                     s->hsx_mod == 'Z' ? 'A' : 'B';
        break;
    case HSF_POS:       /* NONE (anything but 1), GPS (1) */
        s->hsx_pos = s->hsx_pos == 1 ? 0 : 1;
        break;
    }
}

int hs_set_position(const struct settings *s, int fix, int32_t lat_e6, int32_t lon_e6,
                    int32_t *out_lat_e6, int32_t *out_lon_e6)
{
    int ok = s->hsx_pos == 1 && fix && lat_e6 >= -90000000 && lat_e6 <= 90000000 &&
             lon_e6 >= -180000000 && lon_e6 <= 180000000;

    *out_lat_e6 = ok ? lat_e6 : 0;
    *out_lon_e6 = ok ? lon_e6 : 0;
    return ok;
}

void hs_set_text(const struct settings *s, int f, char *out, int size)
{
    char t[sizeof s->hsx_opts + 1];

    switch (f) {
    case HSF_NET:
        format(out, size, "%s", hs_set_net_name(s->hsx_net));
        return;
    case HSF_SERVER:
        memcpy(t, s->hsx_host, sizeof s->hsx_host);
        t[sizeof s->hsx_host - 1] = 0;
        format(out, size, "%s", t[0] ? t : "(none)");
        return;
    case HSF_PORT:
        if (s->hsx_port)
            format(out, size, "%u", (unsigned)s->hsx_port);
        else
            format(out, size, "%s", "(its own)");
        return;
    case HSF_PASS:      /* never the password: whether there is one */
        format(out, size, "%s", s->hsx_pass[0] ? "********" : "(none)");
        return;
    case HSF_OPTS:
        memcpy(t, s->hsx_opts, sizeof s->hsx_opts);
        t[sizeof s->hsx_opts] = 0;
        format(out, size, "%s", t[0] ? t : "(none)");
        return;
    case HSF_SLOT:
        format(out, size, "TS%d", s->hsx_slot == 1 ? 1 : 2);
        return;
    case HSF_CC:
        format(out, size, "%d", s->hsx_cc >= 1 && s->hsx_cc <= 15 ? s->hsx_cc : 1);
        return;
    case HSF_ESSID:
        format(out, size, "%d", s->hsx_essid <= 99 ? s->hsx_essid : 0);
        return;
    case HSF_FREQ:
        if (s->hsx_rx_hz)
            format(out, size, "%lu.%06lu", (unsigned long)(s->hsx_rx_hz / 1000000),
                   (unsigned long)(s->hsx_rx_hz % 1000000));
        else
            format(out, size, "%s", "(none)");
        return;
    case HSF_MOD:
        format(out, size, "%c", s->hsx_mod >= 'A' && s->hsx_mod <= 'Z' ? s->hsx_mod : 'A');
        return;
    case HSF_POS:
        format(out, size, "%s", s->hsx_pos == 1 ? "GPS" : "NONE");
        return;
    case HSF_TG:
        if (s->hsx_tg && s->hsx_tg <= 16776415)
            format(out, size, "%lu", (unsigned long)s->hsx_tg);
        else
            format(out, size, "%s", "(none)");
        return;
    }
    format(out, size, "%s", "");
}
