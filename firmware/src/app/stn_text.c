/* The station page's words: see stn_text.h */
#include "lang.h"
#include "lib.h"
#include "sd_paths.h"
#include "shackbox_lookup.h"
#include "stn_text.h"
#include "timeset.h"

/* text after what @out (@size) holds */
#define ADD(...) (n += n < size ? format(out + n, size - n, __VA_ARGS__) : 0)

static void age_text(uint32_t s, char *out, int size)
{
    if (s < 60)
        format(out, size, tr(STR_STN_AGO_NOW));
    else if (s < 3600)
        format(out, size, tr(STR_STN_AGO_MIN), (int)(s / 60));
    else if (s < 2 * 86400u)
        format(out, size, tr(STR_STN_AGO_H), (int)(s / 3600));
    else
        format(out, size, tr(STR_STN_AGO_DAYS), (int)(s / 86400u));
}

static void date_text(uint32_t unix_s, char *out, int size)
{
    struct timeset_tm t;

    timeset_civil(unix_s, &t);
    format(out, size, "%04d-%02d-%02d", t.year, t.month, t.day);
}

void stn_from_text(struct stn_from f, uint32_t now, char *out, int size)
{
    static const uint16_t names[] = { [STN_S_SENT] = STR_STN_SRC_SENT, [STN_S_CONTACT] = STR_STN_SRC_CONTACT,
                                      [STN_S_PEOPLE] = STR_STN_SRC_PEOPLE, [STN_S_PREFIX] = STR_STN_SRC_PREFIX };
    char t[24] = "";
    int n = 0;

    out[0] = 0;
    if (f.src == STN_S_NONE || f.src > STN_S_PREFIX)
        return;
    ADD("%s", f.src == STN_S_ONLINE ? sbx_lookup_name(f.svc)
              : f.src == STN_S_IDS ? IDS_FILE : f.src == STN_S_STATIONS ? STATIONS_FILE : tr_id(names[f.src]));
    if (!f.at)
        return;
    if ((f.src == STN_S_SENT || f.src == STN_S_ONLINE) && now >= f.at)
        age_text(now - f.at, t, sizeof t);
    else
        date_text(f.at, t, sizeof t);   /* a file: the day it was written */
    ADD(" %s", t);
}

int stn_row_name(int row)
{
    static const uint16_t names[STN_ROWS] = { STR_STN_NAME, STR_STN_PLACE, STR_STN_WHERE, STR_STN_IDS, STR_STN_HEARD,
                                              STR_STN_LOGS, STR_STN_SAVED };

    return names[row < 0 || row >= STN_ROWS ? 0 : row];
}

static int join(char *out, int size, int n, const char *s)
{
    if (s[0])
        ADD("%s%s", n ? ", " : "", s);
    return n;
}

static void missing(struct stn_row *r, const char *t)
{
    format(r->text, sizeof r->text, "%s", t);
    r->missing = 1;
}

/* why a station without a callsign has none */
static int has_id(const struct stn_info *i)
{
    return i->dmr[0] || i->nxdn || i->p25;
}

static const char *no_call(const struct stn_info *i)
{
    return has_id(i) ? tr(STR_STN_NO_CALL) : tr(STR_STN_NOT_A_CALL);
}

static void row_place(const struct stn_view *v, struct stn_row *r)
{
    const struct stn_info *i = v->i;
    int n = 0;

    n = join(r->text, sizeof r->text, n, i->city);
    n = join(r->text, sizeof r->text, n, i->state);
    n = join(r->text, sizeof r->text, n, i->country);
    if (!n)
        missing(r, !i->call[0] ? no_call(v->i) : tr(STR_STN_NO_COUNTRY));
    else
        stn_from_text(i->city[0] || i->state[0] ? i->place_from : i->country_from, v->now, r->from, sizeof r->from);
}

static void row_where(const struct stn_view *v, struct stn_row *r)
{
    static const char dirs[8][3] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
    const struct stn_info *i = v->i;
    char *out = r->text;
    int size = sizeof r->text, n = 0, deg = 0;
    uint32_t km = 0;

    if (!i->has_pos) {
        missing(r, !i->call[0] ? no_call(v->i) : tr(STR_STN_NO_COUNTRY));
        return;
    }
    if (i->home)
        ADD("%s ", tr(STR_STN_ITS_HOME));
    if (i->grid[0])
        ADD("%s", i->grid);
    if (v->have_own && !stn_path(i, v->own_lat_e6, v->own_lon_e6, &km, &deg))
        ADD(i->approx ? tr(STR_STN_ABOUT_KM) : "%s%lu km  %d\xC2\xB0 %s", n ? "  " : "", (unsigned long)km, deg,
            dirs[(deg * 2 + 45) / 90 % 8]);
    else
        ADD("%s%s", n ? "  " : "", tr(STR_STN_NO_OWN));
    stn_from_text(i->pos_from, v->now, r->from, sizeof r->from);
}

static void row_ids(const struct stn_view *v, struct stn_row *r)
{
    const struct stn_info *i = v->i;
    char *out = r->text;
    int size = sizeof r->text, n = 0;

    if (i->dmr[0])
        ADD("DMR %lu", (unsigned long)i->dmr[0]);
    if (i->dmr[1])
        ADD(", %lu", (unsigned long)i->dmr[1]);
    if (i->n_dmr > 2)
        ADD(" +%d", i->n_dmr - 2);
    if (i->nxdn)
        ADD("%sNXDN %lu", n ? "  " : "", (unsigned long)i->nxdn);
    if (i->p25)
        ADD("%sP25 %lu", n ? "  " : "", (unsigned long)i->p25);
    if (!n)
        missing(r, v->whole ? tr(STR_STN_NO_IDS) : tr(STR_STN_LOOKING));
    else
        stn_from_text(i->id_from, v->now, r->from, sizeof r->from);
}

static void row_heard(const struct stn_view *v, struct stn_row *r)
{
    const struct stn_heard *h = v->h;
    char *out = r->text;
    int size = sizeof r->text, n = 0;

    if (h && !h->have && h->me[0]) {
        ADD(tr(STR_STN_HEARD_ME), h->me);
        return;
    }
    if (!h || !h->have) {
        missing(r, h && h->not_kept ? tr(STR_STN_NOT_KEPT) : tr(STR_STN_NOT_HEARD));
        return;
    }
    if (h->hz)
        ADD("%lu.%03lu MHz", (unsigned long)(h->hz / 1000000), (unsigned long)(h->hz / 1000 % 1000));
    if (h->mode[0])
        ADD("%s%s", n ? "  " : "", h->mode);
    if (h->has_snr)
        ADD("%s%s%d dB", n ? "  " : "", h->snr > 0 ? "+" : "", h->snr);
    if (h->text[0])
        ADD("%s%s", n ? "  " : "", h->text);
    if (!n)
        ADD("%s", tr(STR_STN_HEARD_HERE));
    if (h->me[0]) {
        ADD("; ");
        ADD(tr(STR_STN_HEARD_ME), h->me);
    }
    if (h->ago_s != STN_AGO_NONE)
        age_text(h->ago_s, r->from, sizeof r->from);
}

static void row_logs(const struct stn_view *v, struct stn_row *r)
{
    static const uint16_t names[STN_L_N] = { STR_STN_LOG_APPS, STR_STN_LOG_EMG, STR_STN_LOG_POTA, STR_STN_LOG_CONTEST };
    const struct stn_past *p = &v->i->past;
    int st = v->i->st[STN_F_LOGS];
    char *out = r->text;
    int size = sizeof r->text, n = 0;

    if (p->n) {
        ADD(p->n == 1 ? tr(STR_STN_ONE_CONTACT) : tr(STR_STN_CONTACTS), (int)p->n);
        if (p->last.date)
            ADD(tr(STR_STN_LAST_ON), (int)(p->last.date / 10000), (int)(p->last.date / 100 % 100),
                (int)(p->last.date % 100), p->last.band, p->last.mode);
        if (p->cut)
            ADD("  %s", tr(STR_STN_NEWEST_LOGS));
        format(r->from, sizeof r->from, "%s", tr_id(names[p->last.log < STN_L_N ? p->last.log : 0]));
        return;
    }
    missing(r, !v->i->call[0] && v->whole ? no_call(v->i)
               : st == STN_ST_WAIT ? tr(STR_STN_LOOKING)
               : st == STN_ST_MISS ? p->cut ? tr(STR_STN_NO_CONTACT_CUT) : tr(STR_STN_NO_CONTACT)
               : st == STN_ST_NOFILE ? tr(STR_STN_NO_LOG)
               : st == STN_ST_NOCARD ? tr(STR_STN_ST_NOCARD)
               : st == STN_ST_NOMEM ? tr(STR_STN_ST_NOMEM) : tr(STR_STN_LOG_BAD));
}

static void row_saved(const struct stn_view *v, struct stn_row *r)
{
    const struct stn_info *i = v->i;
    int st = i->st[STN_F_ONLINE];

    if (st == STN_ST_FOUND) {
        format(r->text, sizeof r->text, i->dxcc ? tr(STR_STN_SAVED_DXCC) : tr(STR_STN_SAVED_YES), (int)i->dxcc, i->cq,
               i->itu);
        return;
    }
    missing(r, !i->call[0] && v->whole ? no_call(v->i)
               : st == STN_ST_WAIT ? tr(STR_STN_LOOKING)
               : st == STN_ST_MISS ? tr(STR_STN_SAVED_MISS)
               : st == STN_ST_NOFILE ? tr(STR_STN_SAVED_NONE)
               : st == STN_ST_NOCARD ? tr(STR_STN_ST_NOCARD)
               : st == STN_ST_NOMEM ? tr(STR_STN_ST_NOMEM) : tr(STR_STN_SAVED_BAD));
}

void stn_row(const struct stn_view *v, int row, struct stn_row *out)
{
    const struct stn_info *i = v->i;

    memset(out, 0, sizeof *out);
    switch (row) {
    case STN_R_NAME:
        if (i->name[0]) {
            format(out->text, sizeof out->text, "%s", i->name);
            stn_from_text(i->name_from, v->now, out->from, sizeof out->from);
        } else {
            missing(out, v->whole ? tr(STR_STN_NO_NAME) : tr(STR_STN_LOOKING));
        }
        break;
    case STN_R_PLACE: row_place(v, out); break;
    case STN_R_WHERE: row_where(v, out); break;
    case STN_R_IDS:   row_ids(v, out); break;
    case STN_R_HEARD: row_heard(v, out); break;
    case STN_R_LOGS:  row_logs(v, out); break;
    case STN_R_SAVED: row_saved(v, out); break;
    default: break;
    }
}

void stn_looked(const struct stn_view *v, char *out, int size)
{
    const char *src[] = { tr(STR_STN_SRC_PEOPLE), IDS_FILE, STATIONS_FILE };
    static const uint16_t st[] = { [STN_ST_WAIT] = STR_STN_ST_WAIT, [STN_ST_FOUND] = STR_STN_ST_FOUND,
                                   [STN_ST_MISS] = STR_STN_ST_MISS, [STN_ST_NOFILE] = STR_STN_ST_NOFILE,
                                   [STN_ST_BAD] = STR_STN_ST_BAD, [STN_ST_NOID] = STR_STN_ST_NOID,
                                   [STN_ST_NOCARD] = STR_STN_ST_NOCARD, [STN_ST_NOMEM] = STR_STN_ST_NOMEM,
                                   [STN_ST_NOBUILD] = STR_STN_ST_NOBUILD, [STN_ST_CHECKING] = STR_STN_ST_CHECKING };
    int n = 0, one = v->i->st[STN_F_PLUG];

    out[0] = 0;
    if ((one == STN_ST_NOCARD || one == STN_ST_NOMEM) && one == v->i->st[STN_F_IDS]) {
        ADD("%s", tr_id(st[one]));      /* the same for all of them: once */
        return;
    }
    if (v->whole && one == STN_ST_WAIT && !v->i->call[0] && !has_id(v->i)) {
        ADD("%s", tr(STR_STN_NOT_A_CALL));  /* nothing was looked for: not "looking" for ever */
        return;
    }
    for (int k = STN_F_PLUG; k <= STN_F_STATIONS; k++) {
        int s = v->i->st[k];

        ADD("%s%s: %s", n ? "; " : "", src[k], tr_id(st[s <= STN_ST_CHECKING ? s : 0]));
    }
}

const char *stn_why_text(int why)
{
    static const uint16_t t[STN_WHY_N] = {
        [STN_WHY_NO_TLS] = STR_STN_WHY_NO_TLS, [STN_WHY_OFF] = STR_STN_WHY_OFF, [STN_WHY_NO_WIFI] = STR_STN_WHY_NO_WIFI,
        [STN_WHY_NO_ACCOUNT] = STR_STN_WHY_NO_ACCOUNT, [STN_WHY_REFUSED] = STR_STN_WHY_REFUSED,
        [STN_WHY_NO_SUBSCRIPTION] = STR_STN_WHY_NO_SUB, [STN_WHY_DAILY] = STR_STN_WHY_DAILY,
        [STN_WHY_WAIT] = STR_STN_WHY_WAIT, [STN_WHY_NOT_LISTED] = STR_STN_WHY_NOT_LISTED,
        [STN_WHY_NO_CALL] = STR_STN_NO_CALL, [STN_WHY_APP] = STR_STN_WHY_APP, [STN_WHY_ASKING] = STR_STN_WHY_ASKING,
        [STN_WHY_SAVED] = STR_STN_WHY_SAVED, [STN_WHY_FRESH] = STR_STN_WHY_FRESH,
        [STN_WHY_NOT_SAVED] = STR_STN_WHY_NOT_SAVED, [STN_WHY_NO_LINK] = STR_STN_WHY_NO_LINK,
        [STN_WHY_BUSY] = STR_STN_WHY_BUSY, [STN_WHY_NO_CLOCK] = STR_STN_WHY_NO_CLOCK,
        [STN_WHY_ANSWER] = STR_STN_WHY_ANSWER, [STN_WHY_NO_MEM] = STR_STN_ST_NOMEM,
        [STN_WHY_NOT_CHECKED] = STR_STN_WHY_NOT_CHECKED,
    };

    return tr_id(t[why >= 0 && why < STN_WHY_N ? why : STN_WHY_NO_TLS]);
}

int stn_lookup_why(const struct stn_info *i)
{
    return i->call[0] ? STN_WHY_APP : STN_WHY_NO_CALL;
}

void stn_offer(const struct stn_info *i, char *out, int size)
{
    int n = 0;

    out[0] = 0;
    n = join(out, size, n, i->name);
    if (i->state[0])
        n = join(out, size, n, i->state);
    else if (i->city[0])
        n = join(out, size, n, i->city);
    else if (n || i->away)
        n = join(out, size, n, i->country);
}

/* @s as a JSON string: its characters escaped */
static int quoted(char *out, int size, int n, const char *s)
{
    ADD("\"");
    for (; *s && n < size; s++) {
        unsigned char c = (unsigned char)*s;

        if (c == '"' || c == '\\')
            ADD("\\%c", c);
        else if (c < 0x20)
            ADD(" ");
        else
            ADD("%c", c);
    }
    ADD("\"");
    return n;
}

int stn_json(const struct stn_view *v, char *out, int size)
{
    struct stn_row r;
    char t[256];
    int n = 0;

    ADD("{\"call\":");
    n = quoted(out, size, n, v->i->call);
    ADD(",\"whole\":%d,\"rows\":[", v->whole);
    for (int k = 0; k < STN_ROWS; k++) {
        if (k == STN_R_HEARD && !v->h)
            continue;
        stn_row(v, k, &r);
        ADD("%s[", k ? "," : "");
        n = quoted(out, size, n, tr_id(stn_row_name(k)));
        ADD(",");
        n = quoted(out, size, n, r.text);
        ADD(",");
        n = quoted(out, size, n, r.from);
        ADD(",%d]", r.missing);
    }
    ADD("],\"looked\":");
    stn_looked(v, t, sizeof t);
    n = quoted(out, size, n, t);
    ADD("}");
    return n < size - 1 ? n : -1;
}
