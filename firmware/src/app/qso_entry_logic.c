/* The pure logic of the one-touch entry card: see qso_entry_logic.h. No
 * LVGL, no radio, no card. */
#include <string.h>
#include "qso_entry_logic.h"
#include "../drivers/radio.h"

static int phone_mode(int m)
{
    return m == RADIO_LSB || m == RADIO_USB || m == RADIO_AM ||
           m == RADIO_FM || m == RADIO_WFM;
}

void qso_draft_defaults(struct qso_draft *d)
{
    const char *r = phone_mode(d->mode) ? "59" : "599";

    if (!d->rst_sent[0])
        memcpy(d->rst_sent, r, strlen(r) + 1);
    if (!d->rst_rcvd[0])
        memcpy(d->rst_rcvd, r, strlen(r) + 1);
}

void qso_mode_adif(int radio_mode, const char **mode, const char **submode)
{
    const char *m = "", *s = "";

    switch (radio_mode) {
    case RADIO_LSB:    m = "SSB"; s = "LSB"; break;
    case RADIO_USB:    m = "SSB"; s = "USB"; break;
    case RADIO_CW:
    case RADIO_CWR:    m = "CW";  break;
    case RADIO_RTTY:
    case RADIO_RTTYR:  m = "RTTY"; break;
    case RADIO_AM:     m = "AM";  break;
    case RADIO_FM:
    case RADIO_WFM:    m = "FM";  break;
    case RADIO_DV:     m = "DSTAR"; s = "DSTAR"; break;
    case RADIO_DMR:    m = "DMR";   s = "DMR";   break;
    case RADIO_YSF:    m = "C4FM";  s = "C4FM";  break;
    case RADIO_M17:    m = "M17";   s = "M17";   break;
    case RADIO_P25:    m = "DIGITALVOICE"; s = "P25";  break;
    case RADIO_NXDN48:
    case RADIO_NXDN96: m = "DIGITALVOICE"; s = "NXDN"; break;
    case RADIO_FDV:    m = "DIGITALVOICE"; s = "FREEDV"; break;
    default:           break;
    }
    if (mode)
        *mode = m;
    if (submode)
        *submode = s;
}

const char *qso_path_prop(int path)
{
    switch (path) {
    case QSO_PATH_RPT:  return "RPT";
    case QSO_PATH_INET: return "INTERNET";
    case QSO_PATH_SAT:  return "SAT";
    default:            return 0;   /* Direct: no PROP_MODE field */
    }
}

/* the string, or NULL when it is empty (so the writer leaves the field out) */
static const char *orn(const char *s)
{
    return s && s[0] ? s : 0;
}

void qso_draft_mode(const struct qso_draft *d, const char **mode, const char **submode)
{
    if (d->adif_mode[0]) {
        *mode = d->adif_mode;
        *submode = d->adif_submode;
        return;
    }
    qso_mode_adif(d->mode, mode, submode);
}

void qso_draft_to_entry(const struct qso_draft *d, uint32_t date, uint32_t time, char tsrc,
                        const char *station, struct sbx_logj_entry *e)
{
    const char *mode, *submode;

    memset(e, 0, sizeof *e);
    qso_draft_mode(d, &mode, &submode);
    e->call = orn(d->call);
    e->date = date;
    e->time = time;
    e->freq_hz = d->hz;
    e->mode = mode;
    e->submode = submode[0] ? submode : 0;
    e->rst_sent = orn(d->rst_sent);
    e->rst_rcvd = orn(d->rst_rcvd);
    e->name = orn(d->name);
    e->grid = orn(d->grid);
    e->state = orn(d->state);
    e->their_park = orn(d->their_park);
    e->my_park = orn(d->my_park);
    e->their_sota = orn(d->their_sota);
    e->prop_mode = qso_path_prop(d->path);
    e->sat_name = d->path == QSO_PATH_SAT ? orn(d->sat_name) : 0;
    e->tx_pwr = orn(d->pwr);
    e->station_callsign = orn(station);
    e->comment = orn(d->comment);
    e->tsrc = tsrc;
}

/* amateur-band edges in Hz, low..high, in order; the index is the band id */
static const uint32_t band_edge[][2] = {
    {   135700u,    137800u },   /* 2200 m */
    {   472000u,    479000u },   /* 630 m */
    {  1800000u,   2000000u },   /* 160 m */
    {  3500000u,   4000000u },   /* 80 m */
    {  5330000u,   5410000u },   /* 60 m */
    {  7000000u,   7300000u },   /* 40 m */
    { 10100000u,  10150000u },   /* 30 m */
    { 14000000u,  14350000u },   /* 20 m */
    { 18068000u,  18168000u },   /* 17 m */
    { 21000000u,  21450000u },   /* 15 m */
    { 24890000u,  24990000u },   /* 12 m */
    { 28000000u,  29700000u },   /* 10 m */
    { 50000000u,  54000000u },   /* 6 m */
    { 144000000u, 148000000u },  /* 2 m */
    { 222000000u, 225000000u },  /* 1.25 m */
    { 420000000u, 450000000u },  /* 70 cm */
};

int qso_band_id(uint32_t hz)
{
    int i;

    for (i = 0; i < (int)(sizeof band_edge / sizeof band_edge[0]); i++)
        if (hz >= band_edge[i][0] && hz <= band_edge[i][1])
            return i;
    return 255;
}

static int str_eq(const char *a, const char *b)
{
    if (!a || !b)
        return 0;
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

int qso_class_of(const char *mode, const char *submode)
{
    (void)submode;
    if (!mode)
        return 3;
    if (str_eq(mode, "CW"))
        return 0;
    if (str_eq(mode, "SSB") || str_eq(mode, "AM") || str_eq(mode, "FM") ||
        str_eq(mode, "DSTAR") || str_eq(mode, "DMR") || str_eq(mode, "C4FM") ||
        str_eq(mode, "M17") || str_eq(mode, "DIGITALVOICE"))
        return 1;
    if (str_eq(mode, "SSTV") || str_eq(mode, "FAX") || str_eq(mode, "MFSK"))
        return 2;
    return 3;                            /* RTTY, FT8 and the rest: data */
}

int qso_path_from_flags(int rpt, int inet, int sat)
{
    if (sat)
        return QSO_PATH_SAT;
    if (inet)
        return QSO_PATH_INET;
    if (rpt)
        return QSO_PATH_RPT;
    return QSO_PATH_DIRECT;
}

static int call_eq(const char *a, const char *b)
{
    if (!a || !b)
        return 0;
    for (; *a && *b; a++, b++) {
        int ca = *a, cb = *b;

        if (ca >= 'a' && ca <= 'z')
            ca -= 'a' - 'A';
        if (cb >= 'a' && cb <= 'z')
            cb -= 'a' - 'A';
        if (ca != cb)
            return 0;
    }
    return *a == *b;
}

int qso_is_dupe(const char *call, int band, int cls, uint32_t day,
                const struct qso_recent_key *recent, int n)
{
    int i;

    if (!call || !call[0])
        return 0;
    for (i = 0; i < n; i++)
        if (recent[i].band == band && recent[i].cls == cls &&
            recent[i].day == day && call_eq(call, recent[i].call))
            return 1;
    return 0;
}
