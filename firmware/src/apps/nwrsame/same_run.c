/* NWRSAME.BIN's work: see same_run.h */
#include <string.h>
#include "same_run.h"
#include "shackbox_nwrsame.h"

/* the year length for the expiry wrap; the SAME header carries no year, so
 * 365 is used (a 1-day slip only across a leap-year New Year, and expiry is
 * shown for information, never acted on) */
#define SAME_YEAR_DAYS 365

static struct {
    int on;
    uint32_t samples;                   /* samples decoded at the started rate */
    int rate;
    int n;
    struct same_alert a[SAME_ALERTS];
    uint32_t last_eom_seq;
    int counties;
} r;

int same_run_start(int rate)
{
    int counties = r.counties;

    if (sbx_nwr_init(rate))             /* keeps the county filter in the library */
        return -1;
    memset(&r, 0, sizeof r);
    r.on = 1;
    r.rate = rate;
    r.counties = counties;              /* the library kept it; mirror the count */
    return 0;
}

static int sep(char c)
{
    return c == ' ' || c == '\t' || c == ',' || c == ';' || c == '\r' || c == '\n';
}

int same_run_counties(const char *text, int len)
{
    uint32_t codes[16];
    int ncodes = 0, i = 0;

    while (text && i < len && ncodes < (int)(sizeof codes / sizeof codes[0])) {
        uint32_t v = 0;
        int d = 0;

        if (text[i] == '#') {           /* a comment to the line's end */
            while (i < len && text[i] != '\n')
                i++;
            continue;
        }
        if (sep(text[i]) || !text[i]) {
            i++;
            continue;
        }
        while (i < len && text[i] >= '0' && text[i] <= '9') {
            if (d < 6)                  /* PSSCCC is six digits; longer is skipped below */
                v = v * 10u + (uint32_t)(text[i] - '0');
            d++;
            i++;
        }
        /* a word that is not a clean 5- or 6-digit code is dropped */
        if ((d == 5 || d == 6) && (i >= len || sep(text[i]) || !text[i] || text[i] == '#'))
            codes[ncodes++] = v;        /* 5 digits: part 0 (whole county) */
        else
            while (i < len && text[i] && !sep(text[i]) && text[i] != '#')
                i++;
    }
    r.counties = sbx_nwr_set_counties(ncodes ? codes : 0, ncodes);
    if (r.counties < 0)
        r.counties = 0;
    return r.counties;
}

/* the newest alert to the top of the list */
static void add_alert(const struct same_alert *al)
{
    if (r.n < SAME_ALERTS)
        r.n++;
    memmove(&r.a[1], &r.a[0], (size_t)(r.n - 1) * sizeof r.a[0]);
    r.a[0] = *al;
}

void same_run_audio(const int16_t *x, int n)
{
    struct sbx_nwr_msg m;
    char text[SBX_NWR_TEXT_MAX];

    if (!r.on || !x || n <= 0)
        return;
    sbx_nwr_push(x, n);
    r.samples += (uint32_t)n;
    while (sbx_nwr_take(&m, text, (int)sizeof text) == 1) {
        if (m.kind == 2) {              /* End Of Message: the warning is over */
            r.last_eom_seq = m.seq;
            continue;
        }
        if (m.kind != 1)
            continue;
        struct same_alert al;
        int nl = m.loc_count;

        memset(&al, 0, sizeof al);
        memcpy(al.org, m.org, sizeof al.org > sizeof m.org ? sizeof m.org : sizeof al.org);
        memcpy(al.event, m.event, sizeof al.event > sizeof m.event ? sizeof m.event : sizeof al.event);
        memcpy(al.station, m.station, sizeof al.station > sizeof m.station ? sizeof m.station : sizeof al.station);
        al.org[sizeof al.org - 1] = 0;
        al.event[sizeof al.event - 1] = 0;
        al.station[sizeof al.station - 1] = 0;
        al.for_me = m.for_me;
        al.loc_count = m.loc_count;
        if (nl > SAME_LOCS)
            nl = SAME_LOCS;
        for (int i = 0; i < nl; i++)
            al.loc[i] = m.locations[i];
        al.purge_min = m.purge_min;
        al.issue_day = m.issue_day;
        al.issue_hour = m.issue_hour;
        al.issue_min = m.issue_min;
        sbx_nwr_expiry(m.issue_day, m.issue_hour, m.issue_min, m.purge_min, SAME_YEAR_DAYS, &al.exp_day,
                       &al.exp_hour, &al.exp_min);
        al.seq = m.seq;
        {
            int k = (int)m.text_len;

            if (k > (int)sizeof al.text - 1)
                k = (int)sizeof al.text - 1;
            memcpy(al.text, text, (size_t)k);
            al.text[k] = 0;
        }
        add_alert(&al);
    }
}

void same_run_flush(void)
{
    if (r.on)
        sbx_nwr_flush();
}

void same_run_view(struct same_view *v)
{
    struct sbx_nwr_counts c;

    memset(v, 0, sizeof *v);
    v->n = r.n;
    memcpy(v->a, r.a, sizeof v->a);
    v->counties = r.counties;
    v->last_eom_seq = r.last_eom_seq;
    if (r.rate > 0)
        v->audio_ms = (uint32_t)((uint64_t)r.samples * 1000u / (uint32_t)r.rate);
    if (!r.on)
        return;
    sbx_nwr_counts(&c);
    v->c.preambles = c.preambles;
    v->c.alerts = c.alerts;
    v->c.eoms = c.eoms;
    v->c.discarded = c.discarded;
    v->c.filtered = c.filtered;
    v->c.msgs_lost = c.msgs_lost;
    v->tone = sbx_nwr_tone();
    v->level = sbx_nwr_level();
}

/* a few common codes, from 47 CFR 11.31's event-code list (public domain);
 * any code not here is named by its category letter instead */
static const char *known_event(const char *eee)
{
    static const struct {
        char code[4];
        const char *name;
    } tab[] = {
        { "TOR", "Tornado Warning" },     { "TOA", "Tornado Watch" },
        { "SVR", "Severe Tstorm Warning" }, { "SVA", "Severe Tstorm Watch" },
        { "SVS", "Severe Weather Stmt" },
        { "FFW", "Flash Flood Warning" }, { "FFA", "Flash Flood Watch" },
        { "FFS", "Flash Flood Stmt" },
        { "FLW", "Flood Warning" },       { "FLA", "Flood Watch" },
        { "WSW", "Winter Storm Warning" },{ "WSA", "Winter Storm Watch" },
        { "BZW", "Blizzard Warning" },    { "HWW", "High Wind Warning" },
        { "HWA", "High Wind Watch" },
        { "HUW", "Hurricane Warning" },   { "HUA", "Hurricane Watch" },
        { "TRW", "Tropical Storm Warn" }, { "TRA", "Tropical Storm Watch" },
        { "SMW", "Special Marine Warn" }, { "EWW", "Extreme Wind Warning" },
        { "EAN", "Emergency Action" },    { "EAT", "Emergency Action Term" },
        { "NPT", "National Periodic Test" }, { "NIC", "National Info Center" },
        { "RMT", "Monthly Test" },        { "RWT", "Weekly Test" },
        { "DMO", "Practice/Demo" },
        { "ADR", "Administrative Msg" },  { "CAE", "Child Abduction" },
        { "CEM", "Civil Emergency" },     { "LEW", "Law Enforcement Warn" },
        { "EVI", "Evacuation Immediate" },{ "SPS", "Special Weather Stmt" },
        { "SPW", "Shelter in Place Warn" },
    };

    for (unsigned i = 0; i < sizeof tab / sizeof tab[0]; i++)
        if (eee[0] == tab[i].code[0] && eee[1] == tab[i].code[1] && eee[2] == tab[i].code[2])
            return tab[i].name;
    return 0;
}

static const char *category(char last)
{
    switch (last) {
    case 'W':
        return "Warning";
    case 'A':
        return "Watch";
    case 'E':
        return "Emergency";
    case 'S':
        return "Statement";
    case 'T':
        return "Test";
    case 'N':
        return "Notice";
    default:
        return "alert";
    }
}

void same_run_event_line(const char *eee, char *out, int cap)
{
    const char *name;
    int k = 0;

    if (cap <= 0)
        return;
    out[0] = 0;
    if (!eee || !eee[0] || !eee[1] || !eee[2])
        return;
    name = known_event(eee);
    /* "TOR (Tornado Warning)" without a library format call */
    for (int i = 0; i < 3 && k < cap - 1; i++)
        out[k++] = eee[i];
    if (k < cap - 1)
        out[k++] = ' ';
    if (k < cap - 1)
        out[k++] = '(';
    {
        const char *s = name ? name : category(eee[2]);

        while (*s && k < cap - 1)
            out[k++] = *s++;
    }
    if (k < cap - 1)
        out[k++] = ')';
    out[k] = 0;
}
