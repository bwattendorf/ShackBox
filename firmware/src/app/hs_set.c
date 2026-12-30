/* The hotspot's settings: see hs_set.h */
#include "lib.h"
#include "hs_core.h"
#include "hs_set.h"
#include "hs_pass.h"
#include "tx_guard.h"

const char *hs_set_net_name(int net)
{
    switch (net) {
    case HSN_DMR: return "DMR";
    case HSN_YSF: return "YSF";
    case HSN_M17: return "M17";
    case HSN_P25: return "P25";
    case HSN_NXDN: return "NXDN";
    default:      return "DExtra";
    }
}

const char *hs_set_name(int f)
{
    static const char *const names[HSF_N] = {
        "NET", "SERVER", "PORT", "PASSWORD", "OPTIONS", "SLOT", "CC", "ESSID", "FREQ", "MODULE", "POSITION", "TG",
        "D-STAR", "DMR", "YSF", "P25", "NXDN", "M17", "RELAY", "RF TX", "TX MODE", "TOT", "HANG", "XCODE",
        "RF MODE", "NETWORKS", "TX POWER", "FM IN",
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
        hs_pass_moving(s, t, s->hsx_port, s->hsx_net);  /* the passwords stay with their server */
        memset(s->hsx_host, 0, sizeof s->hsx_host);
        memcpy(s->hsx_host, t, (unsigned)n);
        return 0;
    case HSF_PORT:
        if (number(t, 65535, &v))
            return "a port: 1 to 65535, or empty";
        {
            char host[sizeof s->hsx_host + 1];

            memcpy(host, s->hsx_host, sizeof s->hsx_host);
            host[sizeof s->hsx_host] = 0;
            hs_pass_moving(s, host, (int)v, s->hsx_net);        /* another port is another server */
        }
        s->hsx_port = (uint16_t)v;
        return 0;
    case HSF_PASS:
        if (n >= (int)sizeof s->hsx_pass)
            return "at most 23 characters";
        if (n && n < HS_PASS_MIN)
            return "at least 4 characters";     /* (the log could not hide it) */
        for (int i = 0; i < n; i++)
            if (t[i] < 0x21 || t[i] > 0x7E)
                return "no spaces";
        memset(s->hsx_pass, 0, sizeof s->hsx_pass);
        memcpy(s->hsx_pass, t, (unsigned)n);
        hs_pass_typed(s);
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
        {                       /* "9990P": a private call to it, as some parrots want */
            char d[12];
            int priv = n > 1 && (t[n - 1] == 'P' || t[n - 1] == 'p');

            if (n >= (int)sizeof d)
                return "a talk group: 1 to 16776415, or empty";
            memcpy(d, t, (unsigned)n + 1);
            if (priv)
                d[n - 1] = 0;
            if (number(d, 16776415, &v) || (priv && !v))
                return "a talk group: 1 to 16776415, or empty";
            s->hsx_tg = v | (priv ? HSX_TG_PRIVATE : 0);
        }
        return 0;
    }
    return "not typed";
}

int hs_set_cycles(int f)
{
    return f == HSF_NET || f == HSF_SLOT || f == HSF_CC || f == HSF_MOD || f == HSF_POS ||
           (f >= HSF_RF_FIRST && f < HSF_N);
}

int hs_set_tx_mode(const struct settings *s)
{
    if (s->hsx_tx_mode == HSM_P25)      /* no P25 network: only transcoded */
        return settings_hsx_xcode_on(s) ? HSM_P25 : HSM_DMR;
    if (s->hsx_tx_mode == HSM_FM)       /* FM OUT: decoded to sound, so XCODE as well */
        return settings_hsx_xcode_on(s) ? HSM_FM : HSM_DMR;
    return s->hsx_tx_mode < HSM_N ? s->hsx_tx_mode : HSM_DMR;
}

/* the hang times a tap goes through, s */
static const uint8_t hangs[] = { 1, 2, 3, 4, 5, 8, 10, 15, 20 };

static int hang_s(const struct settings *s)
{
    return s->hsx_hang_s >= 1 && s->hsx_hang_s <= 20 ? s->hsx_hang_s : 3;
}

uint32_t hs_set_hang_ms(const struct settings *s)
{
    return (uint32_t)hang_s(s) * 1000u;
}

int hs_set_tot_s(const struct settings *s)
{
    return (s->hsx_tot_min == 1 ? 1 : 2) * 60;
}

/* hs_net.c hs_net_of's rule, here so the core's view needs no task code */
int hs_set_net(const struct settings *s)
{
    return s->hsx_net == HSN_DMR || s->hsx_net == HSN_YSF || s->hsx_net == HSN_M17 || s->hsx_net == HSN_P25 ||
                   s->hsx_net == HSN_NXDN
               ? s->hsx_net
               : HSN_DEXTRA;
}

int hs_key_does(int net, int key, int *field)
{
    *field = HSF_N;
    if (net == HSN_DEXTRA)
        return key == HSK_REFL ? HSD_REF : key == HSK_MOD ? HSD_REF_MOD : HSD_REF_HOST;
    switch (key) {
    case HSK_REFL:
        if (net != HSN_DMR)
            return HSD_LIST;
        *field = HSF_TG;                /* a master (HOST) has talk groups, no reflectors */
        return HSD_TYPE;
    case HSK_MOD:
        if (net != HSN_M17)
            return HSD_NOTHING;
        *field = HSF_MOD;
        return HSD_NEXT;
    default:                            /* HOST: a name, an address or a name in REFLECT.CSV */
        *field = HSF_SERVER;
        return HSD_TYPE;
    }
}

void hs_set_cfg(const struct settings *s, int on, int unlocked, struct hs_cfg *c)
{
    memset(c, 0, sizeof *c);
    c->on = on == 1;
    c->rf_modes = (uint8_t)(s->hsx_rf_modes & HSM_RF_ALL);
    c->net = (uint8_t)hs_set_net(s);
    c->relay = s->hsx_relay == 1;
    c->rf_tx = s->hsx_rf_tx == 1;
    c->rf_tx_mode = (uint8_t)hs_set_tx_mode(s);
    c->tx_unlocked = unlocked == 1;
    c->xcode = settings_hsx_xcode_on(s);
    c->rf_auto = (uint8_t)settings_hsx_rf_auto(s);
}

void hs_set_next(struct settings *s, int f)
{
    if (f >= HSF_RF_DSTAR && f <= HSF_RF_M17) {
        s->hsx_rf_modes = (uint8_t)((s->hsx_rf_modes & HSM_RF_ALL) ^ HSM_BIT(f - HSF_RF_DSTAR));
        return;
    }
    switch (f) {
    case HSF_FM:
        s->hsx_rf_modes = (uint8_t)((s->hsx_rf_modes & HSM_RF_ALL) ^ HSM_BIT(HSM_FM));
        return;
    case HSF_RELAY:
        s->hsx_relay = s->hsx_relay == 1 ? 0 : 1;
        return;
    case HSF_RFTX:
        s->hsx_rf_tx = s->hsx_rf_tx == 1 ? 0 : 1;
        return;
    case HSF_TXMODE: {  /* DMR, YSF, NXDN, M17, D-STAR, (P25 and FM with XCODE on,) DMR */
        static const uint8_t next[HSM_N] = {
            [HSM_DSTAR] = HSM_DMR, [HSM_DMR] = HSM_YSF, [HSM_YSF] = HSM_NXDN,
            [HSM_P25] = HSM_DMR, [HSM_NXDN] = HSM_M17, [HSM_M17] = HSM_DSTAR,
        };
        int m = hs_set_tx_mode(s);

        s->hsx_tx_mode = m == HSM_FM ? HSM_DMR : m == HSM_P25 ? HSM_FM :
                         m == HSM_DSTAR && settings_hsx_xcode_on(s) ? HSM_P25 : next[m];
        return;
    }
    case HSF_XCODE:
        s->hsx_xcode = settings_hsx_xcode_on(s) ? 0 : HSX_XCODE_ON;
        return;
    case HSF_RF_AUTO:
        s->hsx_rf_auto = settings_hsx_rf_auto(s) ? 0 : HSX_RF_AUTO;
        return;
    case HSF_LINKS:     /* 1, 2, 3, 1 */
        s->hsx_links = s->hsx_links == HSX_LINKS_2 ? HSX_LINKS_3 : s->hsx_links == HSX_LINKS_3 ? 0 : HSX_LINKS_2;
        return;
    case HSF_POWER: {   /* SET > Function > Max TX Power's steps */
        static const uint8_t steps[] = { 1, 2, 5, 10, 25, 50, 100 };
        int i = 0, now = tx_guard_hotspot_power_of(s->hsx_tx_pct);

        while (i < (int)sizeof steps && steps[i] <= now)
            i++;
        s->hsx_tx_pct = i < (int)sizeof steps ? steps[i] : steps[0];
        return;
    }
    case HSF_TOT:
        s->hsx_tot_min = s->hsx_tot_min == 1 ? 2 : 1;
        return;
    case HSF_HANG: {
        int h = hang_s(s), i = 0;

        while (i < (int)sizeof hangs && hangs[i] <= h)
            i++;
        s->hsx_hang_s = i < (int)sizeof hangs ? hangs[i] : hangs[0];
        return;
    }
    }
    switch (f) {
    case HSF_NET:       /* 0 DExtra, then DMR, YSF, M17, P25, NXDN, back to DExtra */
        hs_pass_net_moving(s);
        switch (s->hsx_net) {
        case HSN_DMR:  s->hsx_net = HSN_YSF; break;
        case HSN_YSF:  s->hsx_net = HSN_M17; break;
        case HSN_M17:  s->hsx_net = HSN_P25; break;
        case HSN_P25:  s->hsx_net = HSN_NXDN; break;
        case HSN_NXDN: s->hsx_net = 0; break;           /* back to DExtra */
        default:       s->hsx_net = HSN_DMR; break;      /* DExtra (0) -> DMR */
        }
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
        if (settings_hsx_tg_id(s) && settings_hsx_tg_id(s) <= 16776415)
            format(out, size, "%lu%s", (unsigned long)settings_hsx_tg_id(s), settings_hsx_tg_private(s) ? "P" : "");
        else
            format(out, size, "%s", "(none)");
        return;
    case HSF_RELAY:
        format(out, size, "%s", s->hsx_relay == 1 ? "ON" : "OFF");
        return;
    case HSF_RFTX:      /* the bench lock is the page's to say (hotspot_tx.h) */
        format(out, size, "%s", s->hsx_rf_tx == 1 ? "ON" : "OFF");
        return;
    case HSF_TXMODE:
        format(out, size, "%s", hs_mode_name(hs_set_tx_mode(s)));
        return;
    case HSF_TOT:
        format(out, size, "%d min", hs_set_tot_s(s) / 60);
        return;
    case HSF_HANG:
        format(out, size, "%d s", hang_s(s));
        return;
    case HSF_XCODE:
        format(out, size, "%s", settings_hsx_xcode_on(s) ? "ON" : "OFF");
        return;
    case HSF_RF_AUTO:
        format(out, size, "%s", settings_hsx_rf_auto(s) ? "AUTO" : "FIXED");
        return;
    case HSF_LINKS:
        format(out, size, "%d", s->hsx_links == HSX_LINKS_3 ? 3 : s->hsx_links == HSX_LINKS_2 ? 2 : 1);
        return;
    case HSF_FM:
        format(out, size, "%s", s->hsx_rf_modes & HSM_BIT(HSM_FM) ? "ON" : "OFF");
        return;
    case HSF_POWER:
        format(out, size, "%d%%", tx_guard_hotspot_power_of(s->hsx_tx_pct));
        return;
    }
    if (f >= HSF_RF_DSTAR && f <= HSF_RF_M17) {
        format(out, size, "%s", s->hsx_rf_modes & HSM_BIT(f - HSF_RF_DSTAR) ? "ON" : "OFF");
        return;
    }
    format(out, size, "%s", "");
}
