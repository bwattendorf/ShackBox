/* See log_edit.h. Pure: no card, no screen, nothing keys. */
#include "log_edit.h"

#include "lib.h"
#include "str_id.h"

static void copy_str(char *dst, uint32_t cap, const char *src)
{
    uint32_t i = 0;

    if (!cap)
        return;
    if (src)
        for (; i + 1 < cap && src[i]; i++)
            dst[i] = src[i];
    dst[i] = 0;
}

static uint32_t dec(const char *s)
{
    uint32_t v = 0;

    if (!s)
        return 0;
    for (; *s >= '0' && *s <= '9'; s++)
        v = v * 10u + (uint32_t)(*s - '0');
    return v;
}

/* the editable fields, in screen order */
static const struct log_edit_fdesc FD[LE_N] = {
    [LE_CALL]       = { STR_QSO_CALL,       LE_KIND_CALL,   15 },
    [LE_DATE]       = { STR_LOGBK_F_DATE,   LE_KIND_DIGITS,  8 },
    [LE_TIME]       = { STR_LOGBK_F_TIME,   LE_KIND_DIGITS,  6 },
    [LE_FREQ]       = { STR_LOGBK_F_FREQ,   LE_KIND_DIGITS, 10 },
    [LE_MODE]       = { STR_LOGBK_F_MODE,   LE_KIND_CALL,    8 },
    [LE_SUBMODE]    = { STR_LOGBK_F_SUBMODE, LE_KIND_CALL,   8 },
    [LE_RST_S]      = { STR_QSO_RST_S,      LE_KIND_CALL,    6 },
    [LE_RST_R]      = { STR_QSO_RST_R,      LE_KIND_CALL,    6 },
    [LE_GRID]       = { STR_QSO_GRID,       LE_KIND_CALL,    8 },
    [LE_NAME]       = { STR_QSO_NAME,       LE_KIND_CALL,   20 },
    [LE_STATE]      = { STR_QSO_ST,         LE_KIND_CALL,    6 },
    [LE_THEIR_PARK] = { STR_LOGBK_F_PARK,   LE_KIND_CALL,   12 },
    [LE_THEIR_SOTA] = { STR_LOGBK_F_SUMMIT, LE_KIND_CALL,   12 },
    [LE_THEIR_WWFF] = { STR_LOGBK_F_WWFF,   LE_KIND_CALL,   12 },
    [LE_COMMENT]    = { STR_QSO_COMMENT,    LE_KIND_CALL,   40 },
};

const struct log_edit_fdesc *log_edit_fdesc(enum log_edit_field f)
{
    if (f < 0 || f >= LE_N)
        return 0;
    return &FD[f];
}

/* the text buffer for a text field, or 0 for a number field */
static char *field_buf(struct log_edit *d, enum log_edit_field f)
{
    switch (f) {
    case LE_CALL:       return d->call;
    case LE_MODE:       return d->mode;
    case LE_SUBMODE:    return d->submode;
    case LE_RST_S:      return d->rst_sent;
    case LE_RST_R:      return d->rst_rcvd;
    case LE_GRID:       return d->grid;
    case LE_NAME:       return d->name;
    case LE_STATE:      return d->state;
    case LE_THEIR_PARK: return d->their_park;
    case LE_THEIR_SOTA: return d->their_sota;
    case LE_THEIR_WWFF: return d->their_wwff;
    case LE_COMMENT:    return d->comment;
    default:            return 0;       /* a number field */
    }
}

static uint32_t field_cap(enum log_edit_field f)
{
    switch (f) {
    case LE_CALL:       return sizeof ((struct log_edit *)0)->call;
    case LE_MODE:       return sizeof ((struct log_edit *)0)->mode;
    case LE_SUBMODE:    return sizeof ((struct log_edit *)0)->submode;
    case LE_RST_S:      return sizeof ((struct log_edit *)0)->rst_sent;
    case LE_RST_R:      return sizeof ((struct log_edit *)0)->rst_rcvd;
    case LE_GRID:       return sizeof ((struct log_edit *)0)->grid;
    case LE_NAME:       return sizeof ((struct log_edit *)0)->name;
    case LE_STATE:      return sizeof ((struct log_edit *)0)->state;
    case LE_THEIR_PARK: return sizeof ((struct log_edit *)0)->their_park;
    case LE_THEIR_SOTA: return sizeof ((struct log_edit *)0)->their_sota;
    case LE_THEIR_WWFF: return sizeof ((struct log_edit *)0)->their_wwff;
    case LE_COMMENT:    return sizeof ((struct log_edit *)0)->comment;
    default:            return 0;
    }
}

struct load_to {
    struct log_edit *d;
    int have;
};

static void load_cb(const struct sbx_logj_entry *e, void *user)
{
    struct load_to *lt = (struct load_to *)user;
    struct log_edit *d = lt->d;

    lt->have = e->call && e->call[0];
    d->id = e->id;
    d->rev = e->rev;
    d->date = e->date;
    d->time = e->time;
    d->freq_hz = e->freq_hz;
    d->freq_rx_hz = e->freq_rx_hz;
    d->dxcc = e->dxcc;
    d->tsrc = e->tsrc;
    d->conf = e->conf;
    copy_str(d->call, sizeof d->call, e->call);
    copy_str(d->mode, sizeof d->mode, e->mode);
    copy_str(d->submode, sizeof d->submode, e->submode);
    copy_str(d->rst_sent, sizeof d->rst_sent, e->rst_sent);
    copy_str(d->rst_rcvd, sizeof d->rst_rcvd, e->rst_rcvd);
    copy_str(d->name, sizeof d->name, e->name);
    copy_str(d->grid, sizeof d->grid, e->grid);
    copy_str(d->state, sizeof d->state, e->state);
    copy_str(d->their_park, sizeof d->their_park, e->their_park);
    copy_str(d->my_park, sizeof d->my_park, e->my_park);
    copy_str(d->their_sota, sizeof d->their_sota, e->their_sota);
    copy_str(d->my_sota, sizeof d->my_sota, e->my_sota);
    copy_str(d->their_wwff, sizeof d->their_wwff, e->their_wwff);
    copy_str(d->my_wwff, sizeof d->my_wwff, e->my_wwff);
    copy_str(d->prop_mode, sizeof d->prop_mode, e->prop_mode);
    copy_str(d->sat_name, sizeof d->sat_name, e->sat_name);
    copy_str(d->station_callsign, sizeof d->station_callsign, e->station_callsign);
    copy_str(d->operator_call, sizeof d->operator_call, e->operator_call);
    copy_str(d->my_grid, sizeof d->my_grid, e->my_gridsquare);
    copy_str(d->my_state, sizeof d->my_state, e->my_state);
    copy_str(d->comment, sizeof d->comment, e->comment);
}

int log_edit_load(const uint8_t *rec, uint32_t n, struct log_edit *d)
{
    struct load_to lt = { d, 0 };
    uint8_t line[512];

    for (uint32_t i = 0; i < sizeof *d; i++)
        ((uint8_t *)d)[i] = 0;
    sbx_logj_read(rec, n, line, sizeof line, 0, load_cb, &lt, 0);
    return lt.have;
}

void log_edit_get(const struct log_edit *d, enum log_edit_field f, char *out, int cap)
{
    const char *b = field_buf((struct log_edit *)d, f);

    if (cap <= 0)
        return;
    if (b) {
        copy_str(out, (uint32_t)cap, b);
        return;
    }
    switch (f) {
    case LE_DATE: format(out, cap, "%08lu", (unsigned long)d->date); break;
    case LE_TIME: format(out, cap, "%06lu", (unsigned long)d->time); break;
    case LE_FREQ: format(out, cap, "%lu", (unsigned long)d->freq_hz); break;
    default:      out[0] = 0; break;
    }
}

void log_edit_set(struct log_edit *d, enum log_edit_field f, const char *text)
{
    char *b = field_buf(d, f);

    if (b) {
        copy_str(b, field_cap(f), text);
        return;
    }
    switch (f) {
    case LE_DATE: d->date = dec(text) % 100000000u; d->tsrc = 'M'; break;
    case LE_TIME: d->time = dec(text) % 1000000u;   d->tsrc = 'M'; break;
    case LE_FREQ: d->freq_hz = dec(text); break;
    default: break;
    }
}

/* a field's value, or 0 (so the writer leaves an empty field out) */
static const char *nz(const char *s)
{
    return s && s[0] ? s : 0;
}

static void to_entry_id(const struct log_edit *d, struct sbx_logj_entry *e,
                        uint32_t id, uint32_t rev, int deleted);

static void to_entry(const struct log_edit *d, struct sbx_logj_entry *e)
{
    to_entry_id(d, e, d->id, d->rev + 1, 0);    /* a correction: the next revision */
}

static void to_entry_id(const struct log_edit *d, struct sbx_logj_entry *e,
                        uint32_t id, uint32_t rev, int deleted)
{
    for (uint32_t i = 0; i < sizeof *e; i++)
        ((uint8_t *)e)[i] = 0;
    e->call = nz(d->call);
    e->date = d->date;
    e->time = d->time;
    e->freq_hz = d->freq_hz;
    e->freq_rx_hz = d->freq_rx_hz;
    e->mode = nz(d->mode);
    e->submode = nz(d->submode);
    e->rst_sent = nz(d->rst_sent);
    e->rst_rcvd = nz(d->rst_rcvd);
    e->name = nz(d->name);
    e->grid = nz(d->grid);
    e->state = nz(d->state);
    e->dxcc = d->dxcc;
    e->their_park = nz(d->their_park);
    e->my_park = nz(d->my_park);
    e->their_sota = nz(d->their_sota);
    e->my_sota = nz(d->my_sota);
    e->their_wwff = nz(d->their_wwff);
    e->my_wwff = nz(d->my_wwff);
    e->prop_mode = nz(d->prop_mode);
    e->sat_name = nz(d->sat_name);
    /* e->tx_pwr left 0: see log_edit.h (the receive-only card-app rule) */
    e->station_callsign = nz(d->station_callsign);
    e->operator_call = nz(d->operator_call);
    e->my_gridsquare = nz(d->my_grid);
    e->my_state = nz(d->my_state);
    e->comment = nz(d->comment);
    e->id = id;
    e->rev = rev;
    e->deleted = deleted;
    e->tsrc = d->tsrc ? d->tsrc : 'M';
    e->conf = d->conf;
}

int log_edit_record(const struct log_edit *d, uint8_t *out, uint32_t cap)
{
    struct sbx_logj_entry e;

    to_entry(d, &e);
    return sbx_logj_write(&e, out, cap);
}

int log_edit_import_record(const struct log_edit *d, uint32_t id, uint8_t *out, uint32_t cap)
{
    struct sbx_logj_entry e;

    to_entry_id(d, &e, id, 0, 0);        /* a fresh contact: new id, revision 0 */
    return sbx_logj_write(&e, out, cap);
}

int log_edit_delete_record(uint32_t id, uint32_t rev, uint8_t *out, uint32_t cap)
{
    struct sbx_logj_entry e;

    for (uint32_t i = 0; i < sizeof e; i++)
        ((uint8_t *)&e)[i] = 0;
    e.id = id;
    e.rev = rev + 1;
    e.deleted = 1;
    e.tsrc = 'M';
    return sbx_logj_write(&e, out, cap);
}
