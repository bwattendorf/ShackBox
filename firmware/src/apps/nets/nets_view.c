/* The NETS app's pure helpers: see nets_view.h. */
#include "nets_view.h"
#include "kit_radio.h"
#include "nets_band.h"

#define DAY 86400

int nets_meets_wd(const struct sbx_net *n, int wd)
{
    if (wd < 0 || wd > 6)
        return 0;
    switch (n->repeat) {
    case SBX_NET_REPEAT_DAILY:
        return 1;
    case SBX_NET_REPEAT_WEEKLY:
        return (n->days >> wd) & 1;
    case SBX_NET_REPEAT_MONTHLY:
        return n->weekday == wd;
    default:
        return 0;
    }
}

int nets_passes(const struct sbx_net *n, const struct nets_filter *f, int today_wd)
{
    if (f->day != NETS_DAY_ALL) {
        int wd = f->day == NETS_DAY_TODAY ? today_wd : f->day;
        if (!nets_meets_wd(n, wd))
            return 0;
    }
    if (f->band != NETS_BAND_ALL && nets_band_of(n->freq_hz) != f->band)
        return 0;
    return 1;
}

/* the local day number (days since 1970) and seconds-into-day of @u + off */
static void split(uint32_t u, int off_min, int64_t *day, int *sod)
{
    int64_t t = (int64_t)u + (int64_t)off_min * 60;
    int64_t d = t / DAY;
    int64_t s = t - d * DAY;

    if (s < 0) {                        /* floor, for a negative local time */
        s += DAY;
        d -= 1;
    }
    *day = d;
    *sod = (int)s;
}

static void hhmm(uint32_t u, int off_min, char *out, int cap)
{
    int64_t day;
    int s;

    if (cap < 6) {
        if (cap > 0)
            out[0] = 0;
        return;
    }
    split(u, off_min, &day, &s);
    out[0] = (char)('0' + s / 36000 % 10);
    out[1] = (char)('0' + s / 3600 % 10);
    out[2] = ':';
    out[3] = (char)('0' + s / 600 % 6);
    out[4] = (char)('0' + s / 60 % 10);
    out[5] = 0;
}

void nets_utc_hhmm(uint32_t u, char *out, int cap)
{
    hhmm(u, 0, out, cap);
}

void nets_loc_hhmm(uint32_t u, int off_min, char *out, int cap)
{
    hhmm(u, off_min, out, cap);
}

int nets_loc_daydelta(uint32_t u, int off_min)
{
    int64_t lday, uday;
    int s;

    split(u, off_min, &lday, &s);
    split(u, 0, &uday, &s);
    if (lday > uday)
        return 1;
    if (lday < uday)
        return -1;
    return 0;
}

int nets_weekday_at(uint32_t u, int off_min)
{
    int64_t day;
    int s, wd;

    split(u, off_min, &day, &s);
    wd = (int)(((day % 7) + 4 + 7) % 7); /* 1970-01-01 was a Thursday (4) */
    return wd;
}

static int app(char *out, int cap, int at, const char *s)
{
    while (*s && at < cap - 1)
        out[at++] = *s++;
    if (cap > 0)
        out[at < cap ? at : cap - 1] = 0;
    return at;
}

void nets_days_text(const struct sbx_net *n, const char *const wd[7], const char *daily,
                    const char *last, char *out, int cap)
{
    int at = 0;

    if (cap <= 0)
        return;
    out[0] = 0;
    switch (n->repeat) {
    case SBX_NET_REPEAT_DAILY:
        app(out, cap, 0, daily);
        return;
    case SBX_NET_REPEAT_WEEKLY: {
        int count = 0;

        for (int d = 0; d < 7; d++)
            if ((n->days >> d) & 1)
                count++;
        if (count == 7) {
            app(out, cap, 0, daily);
            return;
        }
        for (int d = 0; d < 7; d++)
            if ((n->days >> d) & 1) {
                if (at)
                    at = app(out, cap, at, " ");
                at = app(out, cap, at, wd[d]);
            }
        return;
    }
    case SBX_NET_REPEAT_MONTHLY: {
        static const char *const ord[5] = { "1st", "2nd", "3rd", "4th", "5th" };

        for (int w = 0; w < 5; w++)
            if ((n->days >> w) & 1) {
                if (at)
                    at = app(out, cap, at, " ");
                at = app(out, cap, at, ord[w]);
            }
        if (n->days & SBX_NET_WEEK_LAST) {
            if (at)
                at = app(out, cap, at, " ");
            at = app(out, cap, at, last);
        }
        at = app(out, cap, at, " ");
        if (n->weekday >= 0 && n->weekday < 7)
            at = app(out, cap, at, wd[n->weekday]);
        return;
    }
    default:
        return;
    }
}

const char *nets_mode_name(int mode)
{
    static const char *const name[SBX_NET_MODE_DATA + 1] = {
        "LSB", "USB", "CW", "AM", "FM", "DSTAR", "DMR", "YSF",
        "P25", "NXDN", "M17", "RTTY", "PSK", "FT8", "DATA",
    };

    if (mode < 0 || mode > SBX_NET_MODE_DATA)
        return "?";
    return name[mode];
}

int nets_kit_mode(int net_mode, uint32_t hz)
{
    switch (net_mode) {
    case SBX_NET_MODE_CW:
        return KIT_CW;
    case SBX_NET_MODE_LSB:
        return KIT_LSB;
    case SBX_NET_MODE_USB:
        return KIT_USB;
    case SBX_NET_MODE_AM:
        return KIT_AM;
    case SBX_NET_MODE_RTTY:
        return KIT_RTTY;
    case SBX_NET_MODE_FM:
    case SBX_NET_MODE_DSTAR:
    case SBX_NET_MODE_DMR:
    case SBX_NET_MODE_YSF:
    case SBX_NET_MODE_P25:
    case SBX_NET_MODE_NXDN:
    case SBX_NET_MODE_M17:
        return KIT_FM;                  /* the analog carrier, enough to hear the channel */
    case SBX_NET_MODE_PSK:
    case SBX_NET_MODE_FT8:
    case SBX_NET_MODE_DATA:
    default:
        return hz < 10000000u ? KIT_LSB : KIT_USB;
    }
}
