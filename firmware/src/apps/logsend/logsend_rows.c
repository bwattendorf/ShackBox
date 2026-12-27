/* LOG SEND, from the log to what LoTW gets of it: see logsend_rows.h */
#include <stddef.h>
#include "lib.h"
#include "logsend_rows.h"
#include "shackbox_logj.h"

/* ---- LOG.STA ---- */

void ls_state_start(struct ls_state *s, struct ls_sent *mem, uint32_t room)
{
    memset(s, 0, sizeof *s);
    memset(mem, 0, room * sizeof *mem);
    s->at = mem;
    s->room = room;
}

static struct ls_sent *slot_of(const struct ls_state *s, uint32_t id)
{
    uint32_t i = s->room ? (id * 2654435761u) % s->room : 0;

    for (uint32_t k = 0; k < s->room; k++, i = i + 1 < s->room ? i + 1 : 0)
        if (!s->at[i].id || s->at[i].id == id)
            return &s->at[i];
    return 0;
}

const struct ls_sent *ls_state_of(const struct ls_state *s, uint32_t id)
{
    const struct ls_sent *t = id ? slot_of(s, id) : 0;

    return t && t->id ? t : 0;
}

struct ls_sta_file *ls_state_file(struct ls_state *s, const char *name)
{
    for (int i = 0; i < s->files; i++)
        if (!strcmp(s->file[i].name, name))
            return &s->file[i];
    return 0;
}

int ls_file_open(const struct ls_sta_file *f)
{
    return f->state == LSF_SIGNED || f->state == LSF_SENT || f->state == LSF_AGAIN;
}

void ls_state_line(struct ls_state *s, const struct ls_sta_line *l)
{
    struct ls_sent *t;
    int n;

    if (l->kind == 'B' && s->svc != LSVC_LOTW)
        return;                         /* the files are LoTW's */
    if (l->kind == 'B') {
        struct ls_sta_file *f = ls_state_file(s, l->f.name);

        if (!f) {
            if (s->files == LS_FILES) {
                /* the oldest that is settled goes; none that is open is
                 * forgotten: no more are signed than there is room for */
                int i = 0;

                while (i < LS_FILES - 1 && ls_file_open(&s->file[i]))
                    i++;
                memmove(&s->file[i], &s->file[i + 1], (unsigned)(LS_FILES - 1 - i) * sizeof s->file[0]);
                s->files--;
            }
            f = &s->file[s->files++];
            memset(f, 0, sizeof *f);
        }
        n = s->run ? s->run : f->n;     /* a line on its own: its contacts stay the same */
        *f = l->f;
        f->n = (uint8_t)(n > 255 ? 255 : n);
        s->run = 0;
        return;
    }
    if ((l->kind != 'S' && l->kind != 'K' && l->kind != 'G') || l->r.svc != s->svc || !l->r.id)
        return;
    if (l->r.state == (l->kind == 'S' ? LSQ_SENT : LSQ_SIGNED) && l->kind != 'K')
        s->run++;
    else if (l->kind == 'S')
        s->run = 0;                     /* not a file's contacts */
    if (!(t = slot_of(s, l->r.id)) || (!t->id && s->used + 1 >= s->room)) {
        s->full = 1;
        return;
    }
    if (!t->id) {
        t->id = l->r.id;
        t->state = LSQ_WAITING;
        s->used++;
    }
    if (l->kind != 'S' && l->sum) {
        t->sum = l->sum;
        t->sum_rev = l->r.rev;
    }
    if (l->kind == 'K')
        return;
    if (l->r.rev >= t->rev) {
        t->rev = l->r.rev;
        t->state = l->r.state;
    }
}

int ls_state_new(const struct ls_sent *was, uint16_t rev, uint32_t sum)
{
    if (!was || was->state == LSQ_WAITING || was->state == LSQ_HELD)
        return 1;
    if (was->state == LSQ_SENT || was->state == LSQ_SIGNED)
        return 0;                       /* in doubt, or not sent yet: only its own file may go */
    /* taken, uploaded by hand, or refused: again only when something LoTW gets was edited.
     * With no sum it was not this radio that sent it: left alone. */
    return rev > was->rev && was->sum && was->sum != sum;
}

/* ---- a contact ---- */

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
}

static int same_n(const char *a, const char *b, int n)
{
    for (int i = 0; i < n; i++)
        if (upper(a[i]) != upper(b[i]))
            return 0;
        else if (!a[i])
            return 1;
    return 1;
}

int ls_place(const struct log_loc *l, int n, const char *named, const char *grid, const char *state)
{
    int len = grid ? (int)strlen(grid) : 0, found = -1, home;

    if (len < 4)
        return -1;
    home = log_locs_find(l, n, named);
    for (int k = -1; k < n; k++) {
        int i = k < 0 ? home : k, m;

        if (i < 0 || (k >= 0 && i == home))
            continue;
        m = (int)strlen(l[i].grid) >= 6 && len >= 6 ? 6 : 4;
        if (strlen(l[i].grid) < 4 || !same_n(l[i].grid, grid, m))
            continue;
        if (state && state[0] && l[i].state[0] && !same_n(l[i].state, state, 4))
            continue;
        if (i == home)
            return i;
        if (found >= 0)
            return -1;                  /* two of them: which one is not ours to say */
        found = i;
    }
    return found;
}

/* field @name of the ADIF text @a (@n bytes) into @out: its length */
static int adif(const uint8_t *a, uint32_t n, const char *name, char *out, uint32_t size)
{
    uint32_t w = (uint32_t)strlen(name), i = 0;

    out[0] = 0;
    while (i < n) {
        uint32_t from, len = 0;

        while (i < n && a[i] != '<')
            i++;
        from = ++i;
        while (i < n && a[i] != ':' && a[i] != '>')
            i++;
        if (i >= n)
            return 0;
        if (a[i] == '>')
            continue;                   /* <EOR> */
        if (i - from == w && !memcmp(a + from, name, w))
            from = 0;
        for (i++; i < n && a[i] >= '0' && a[i] <= '9'; i++)
            len = len * 10 + a[i] - '0';
        while (i < n && a[i] != '>')
            i++;
        i++;
        if (i > n || len > n - i)
            return 0;
        if (!from) {
            if (len >= size)
                return 0;
            memcpy(out, a + i, len);
            out[len] = 0;
            return (int)len;
        }
        i += len;
    }
    return 0;
}

struct take {
    const struct ls_with *w;
    struct ls_row *r;
    int got;
    uint8_t rec[600], line[1200], out[600]; /* the other band's, asked of the library */
};

static uint8_t path_of(const char *p)
{
    return !p ? LS_PATH_DIRECT : !strcmp(p, "RPT") ? LS_PATH_RPT : !strcmp(p, "INTERNET") ? LS_PATH_INTERNET :
           !strcmp(p, "ECH") ? LS_PATH_ECHO : !strcmp(p, "IRL") ? LS_PATH_IRLP : LS_PATH_DIRECT;
}

/* the receiving side's band and frequency, where they are not the sending
 * one's (a satellite's, a split over two bands) */
static void other_band(struct take *t, const struct sbx_logj_entry *e)
{
    struct sbx_logj_entry x;
    int n;

    memset(&x, 0, sizeof x);
    x.call = "Q0AAA";
    x.date = 20260101;
    x.time = 120000;
    x.freq_hz = e->freq_rx_hz;
    x.mode = "CW";
    x.tsrc = 'G';
    x.id = x.rev = 1;
    if ((n = sbx_logj_write(&x, t->rec, sizeof t->rec)) <= 0)
        return;
    n = sbx_logj_export_record(t->rec, (uint32_t)n, SBX_LOGJ_EXPORT_TQSL, "Q0AAA", 0, 0, t->line, sizeof t->line,
                               t->out, sizeof t->out);
    if (n > 0) {
        adif(t->out, (uint32_t)n, "BAND", t->r->band_rx, sizeof t->r->band_rx);
        adif(t->out, (uint32_t)n, "FREQ", t->r->freq_rx, sizeof t->r->freq_rx);
    }
    if (!strcmp(t->r->band_rx, t->r->band))
        t->r->band_rx[0] = t->r->freq_rx[0] = 0;        /* the same band: nothing to say */
}

static void taken(const struct sbx_logj_entry *e, void *user)
{
    struct take *t = user;
    struct ls_row *r = t->r;
    struct cert_fields f[CERT_SLOTS];
    struct ls_contact c;
    struct ls_queue_cfg q;
    struct cert_date day = { (uint16_t)(e->date / 10000), (uint8_t)(e->date / 100 % 100), (uint8_t)(e->date % 100) };
    const char *station = e->station_callsign && e->station_callsign[0] ? e->station_callsign : t->w->station;
    int slot[CERT_SLOTS], n = 0, k, why = LSH_NONE;

    t->got = 1;
    r->id = e->id;
    r->rev = (uint16_t)e->rev;
    format(r->date, sizeof r->date, "%04u-%02u-%02u", day.y, day.m, day.d);
    format(r->time, sizeof r->time, "%02lu:%02lu:%02luZ", (unsigned long)(e->time / 10000 % 100),
           (unsigned long)(e->time / 100 % 100), (unsigned long)(e->time % 100));
    if (e->freq_rx_hz && e->freq_rx_hz != e->freq_hz)
        other_band(t, e);

    for (int i = 0; i < CERT_SLOTS; i++)
        if (t->w->used[i] == CERT_USED) {
            f[n] = t->w->cert[i].f;
            slot[n++] = i;
        }
    memset(&c, 0, sizeof c);
    k = cert_pick(f, n, station, day);
    if (k >= 0) {
        r->slot = (uint8_t)slot[k];
        c.has_cert = 1;
        c.ended = t->w->today.y && cert_date_status(&f[k], t->w->today) == CERT_DATE_EXPIRED;
        c.no_der = !t->w->has_der[slot[k]];
        k = ls_place(t->w->loc, t->w->locs, t->w->cert[slot[k]].profile, e->my_gridsquare, e->my_state);
        if (k >= 0)
            r->loc = (uint8_t)k;
        c.no_place = k < 0;
    }
    c.path = path_of(e->prop_mode);
    c.time_checked = e->tsrc == 'G' || e->tsrc == 'N';
    c.no_mode = sbx_logj_lotw_mode(e->mode, e->submode, t->out, sizeof t->out) < 0;
    /* a number to know it by, all that is signed, and a satellite with its
     * name: the export would send one without as a plain contact */
    c.adif_ok = e->id && e->rev <= 0xffff && r->call[0] && r->band[0] && day.y > 1900 &&
                sbx_logj_lotw_sat_ok(e->prop_mode ? e->prop_mode : "", e->sat_name ? e->sat_name : "");
    if (c.no_mode || c.path != LS_PATH_DIRECT)
        c.adif_ok = 1;                  /* the export wrote nothing for it: that is why */
    memset(&q, 0, sizeof q);            /* the switches are the page's: here only the contact's own reasons */
    q.master_on = q.svc[LSVC_LOTW].on = q.svc[LSVC_LOTW].checked_tls = 1;
    logsend_decide(&c, LSVC_LOTW, &q, &why);
    r->why = (uint8_t)why;
    {
        char all[160];

        k = format(all, sizeof all, "%s|%s|%s|%s|%s|%s|%s|%s|%s|%s", station, r->call, r->date, r->time, r->band,
                   r->band_rx, r->mode, r->prop, r->sat, r->loc < t->w->locs ? t->w->loc[r->loc].grid : "");
        r->sum = sbx_logj_crc32((const uint8_t *)all, (uint32_t)(k < (int)sizeof all ? k : (int)sizeof all - 1));
        if (!r->sum)
            r->sum = 1;                 /* 0 says "not known" */
    }
}

int ls_row_from(const uint8_t *rec, uint32_t n, const struct ls_with *w, struct ls_row *r)
{
    static struct take t;               /* the worker's alone */
    int k;

    memset(r, 0, sizeof *r);
    r->slot = r->loc = LS_NONE;
    t.w = w;
    t.r = r;
    t.got = 0;
    k = sbx_logj_export_record(rec, n, SBX_LOGJ_EXPORT_TQSL, w->station, 0, 0, t.line, sizeof t.line,
                               t.out, sizeof t.out);
    if (k > 0) {                        /* 0: a mode or a path LoTW does not take */
        adif(t.out, (uint32_t)k, "CALL", r->call, sizeof r->call);
        adif(t.out, (uint32_t)k, "BAND", r->band, sizeof r->band);
        adif(t.out, (uint32_t)k, "FREQ", r->freq, sizeof r->freq);
        adif(t.out, (uint32_t)k, "MODE", r->mode, sizeof r->mode);
        adif(t.out, (uint32_t)k, "PROP_MODE", r->prop, sizeof r->prop);
        adif(t.out, (uint32_t)k, "SAT_NAME", r->sat, sizeof r->sat);
    }
    sbx_logj_read(rec, n, t.line, sizeof t.line, 1, taken, &t, 0);
    if (t.got && !r->call[0])           /* for the list */
        adif(rec, n, "CALL", r->call, sizeof r->call);
    return t.got;
}

/* ---- for the signer ---- */

static sbx_str str(const char *s)
{
    sbx_str r = { (const uint8_t *)s, (int32_t)strlen(s) };

    return r;
}

void ls_item(const struct ls_row *r, const struct log_loc *l, int32_t dxcc, struct ls_zones *z, sbx_tq8_item *out)
{
    memset(out, 0, sizeof *out);
    z->cq[0] = z->itu[0] = 0;
    if (l->cqz)
        format(z->cq, sizeof z->cq, "%u", l->cqz);
    if (l->ituz)
        format(z->itu, sizeof z->itu, "%u", l->ituz);
    out->cqz = str(z->cq);
    out->ituz = str(z->itu);
    out->gridsquare = str(l->grid);
    out->iota = str(l->iota);
    if (log_loc_state_kind(dxcc) == LOG_LOC_PROVINCE) {
        out->ca_province = str(l->state);
    } else if (log_loc_state_kind(dxcc) == LOG_LOC_STATE) {
        out->us_state = str(l->state);
        if (l->state[0])                /* a county is one of a state */
            out->us_county = str(l->county);
    }
    out->call = str(r->call);
    out->band = str(r->band);
    out->band_rx = str(r->band_rx);
    out->freq = str(r->freq);
    out->freq_rx = str(r->freq_rx);
    out->mode = str(r->mode);
    out->prop_mode = str(r->prop);
    out->qso_date = str(r->date);
    out->qso_time = str(r->time);
    out->sat_name = str(r->sat);
}

void ls_file_name(char out[13], uint32_t yyyymmdd, int k)
{
    format(out, 13, "T%06lu%c.TQ8", (unsigned long)(yyyymmdd % 1000000), k < 26 ? 'A' + k : '1' + k - 26);
}
