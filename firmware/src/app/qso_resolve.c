/* See qso_resolve.h. Pure byte work over an ADIF journal buffer. */
#include "qso_resolve.h"

#include <string.h>

/* case-insensitive compare of @a[0..alen) with the NUL-terminated @b */
static int name_is(const uint8_t *a, uint32_t alen, const char *b)
{
    uint32_t i;
    for (i = 0; i < alen && b[i]; i++) {
        uint8_t c = a[i];
        if ((c | 0x20) != (uint8_t)(b[i] | 0x20))
            return 0;
    }
    return i == alen && b[i] == 0;
}

static uint32_t digits(const uint8_t *v, uint32_t n)
{
    uint32_t x = 0;
    for (uint32_t i = 0; i < n; i++)
        if (v[i] >= '0' && v[i] <= '9')
            x = x * 10u + (uint32_t)(v[i] - '0');
    return x;
}

/* Walk the ADIF record at @rec[0..n): read its APP_SHACKBOX_ID/REV/DEL and
 * return the offset just past its <EOR> and any trailing CR/LF. 0 when no
 * complete record remains (a torn tail: an unterminated tag, a field length
 * that runs off the buffer, or no <EOR>). @has_id is 0 for an unnumbered
 * record. Every field is skipped by its declared length, so the bytes "<EOR>"
 * or "<...>" inside a field's VALUE are data, never mistaken for a tag. */
static uint32_t rec_walk(const uint8_t *rec, uint32_t n, int *has_id,
                         uint32_t *id, uint32_t *rev, int *del)
{
    uint32_t i = 0;

    *has_id = 0;
    *id = 0;
    *rev = 0;
    *del = 0;
    while (i < n) {
        if (rec[i] != '<') {
            i++;
            continue;
        }
        uint32_t j = i + 1;
        while (j < n && rec[j] != '>')
            j++;
        if (j >= n)
            return 0;             /* an unterminated tag: torn */
        const uint8_t *tag = &rec[i + 1];
        uint32_t tlen = j - (i + 1);
        uint32_t ni = 0;
        while (ni < tlen && tag[ni] != ':')
            ni++;
        if (name_is(tag, ni, "EOR")) {
            uint32_t e = j + 1;
            while (e < n && (rec[e] == '\r' || rec[e] == '\n'))
                e++;
            return e;             /* the record ends here */
        }
        if (ni >= tlen) {         /* a control tag with no length (EOH ...) */
            i = j + 1;
            continue;
        }
        uint32_t vlen = 0, k = ni + 1;
        while (k < tlen && tag[k] >= '0' && tag[k] <= '9') {
            vlen = vlen * 10u + (uint32_t)(tag[k] - '0');
            k++;
        }
        uint32_t vstart = j + 1;
        if (vstart + vlen > n)     /* a length that runs off the buffer: torn */
            return 0;
        const uint8_t *v = &rec[vstart];
        if (name_is(tag, ni, "APP_SHACKBOX_ID")) {
            *has_id = 1;
            *id = digits(v, vlen);
        } else if (name_is(tag, ni, "APP_SHACKBOX_REV")) {
            *rev = digits(v, vlen);
        } else if (name_is(tag, ni, "APP_SHACKBOX_DEL")) {
            *del = 1;
        }
        i = vstart + vlen;         /* skip the value by its length */
    }
    return 0;                      /* no <EOR>: torn tail */
}

/* Read one record's APP_SHACKBOX_ID/REV/DEL. @has_id 0 when unnumbered. */
static void rec_fields(const uint8_t *rec, uint32_t n, int *has_id, uint32_t *id,
                       uint32_t *rev, int *del)
{
    rec_walk(rec, n, has_id, id, rev, del);
}

/* The end (exclusive) of the record starting at @s: just past its <EOR> and
 * any trailing CR/LF. 0 if no complete record remains (a torn tail). */
static uint32_t rec_end(const uint8_t *log, uint32_t n, uint32_t s)
{
    int has_id, del;
    uint32_t id, rev;
    uint32_t e = rec_walk(&log[s], n - s, &has_id, &id, &rev, &del);
    return e ? s + e : 0;
}

/* Note id/rev/del in the table. 0 if the table is full and the id was not
 * already there (the caller flags an overflow). */
static int table_put(struct qso_rslot *slots, uint32_t nslots, uint32_t id,
                     uint32_t rev, int del)
{
    if (!nslots)
        return 0;
    uint32_t h = (id * 2654435761u) % nslots;
    for (uint32_t probe = 0; probe < nslots; probe++) {
        uint32_t k = (h + probe) % nslots;
        if (!slots[k].used) {
            slots[k].used = 1;
            slots[k].id = id;
            slots[k].rev = rev;
            slots[k].deleted = del ? 1 : 0;
            return 1;
        }
        if (slots[k].id == id) {
            if (rev > slots[k].rev) {
                slots[k].rev = rev;
                slots[k].deleted = del ? 1 : 0;
            } else if (rev == slots[k].rev && del) {
                slots[k].deleted = 1;
            }
            return 1;
        }
    }
    return 0;
}

static const struct qso_rslot *table_get(const struct qso_rslot *slots,
                                         uint32_t nslots, uint32_t id)
{
    if (!nslots)
        return 0;
    uint32_t h = (id * 2654435761u) % nslots;
    for (uint32_t probe = 0; probe < nslots; probe++) {
        uint32_t k = (h + probe) % nslots;
        if (!slots[k].used)
            return 0;
        if (slots[k].id == id)
            return &slots[k];
    }
    return 0;
}

int qso_rslv_scan(const uint8_t *log, uint32_t len, struct qso_rslot *slots,
                  uint32_t nslots)
{
    int overflow = 0;
    uint32_t s = 0;

    memset(slots, 0, (size_t)nslots * sizeof *slots);
    while (s < len) {
        uint32_t e = rec_end(log, len, s);
        if (!e)
            break;              /* torn tail: no complete record left */
        int has_id, del;
        uint32_t id, rev;
        rec_fields(&log[s], e - s, &has_id, &id, &rev, &del);
        if (has_id && id && !table_put(slots, nslots, id, rev, del))
            overflow = 1;
        s = e;
    }
    return overflow;
}

int qso_rslv_keep(const uint8_t *rec, uint32_t n, const struct qso_rslot *slots,
                  uint32_t nslots)
{
    int has_id, del;
    uint32_t id, rev;

    rec_fields(rec, n, &has_id, &id, &rev, &del);
    if (!has_id || !id)
        return 1;               /* unnumbered: always kept */
    const struct qso_rslot *sl = table_get(slots, nslots, id);
    if (!sl)
        return 1;               /* dropped by an overflow: keep, never lose it */
    return rev == sl->rev && !sl->deleted;
}

int qso_rslv_feed(const uint8_t *log, uint32_t len, struct qso_rslot *slots,
                  uint32_t nslots,
                  void (*emit)(const uint8_t *rec, uint32_t n, void *user),
                  void *user)
{
    int overflow = qso_rslv_scan(log, len, slots, nslots);
    uint32_t s = 0;

    while (s < len) {
        uint32_t e = rec_end(log, len, s);
        if (!e)
            break;
        if (qso_rslv_keep(&log[s], e - s, slots, nslots))
            emit(&log[s], e - s, user);
        s = e;
    }
    return overflow;
}

void qso_rslv_start(struct qso_rstream *t, uint32_t from)
{
    memset(t, 0, sizeof *t);
    t->pos = from & ~511u;
    t->skip = from & 511u;
}

uint32_t qso_rslv_end(const struct qso_rstream *t)
{
    return t->pos - t->carry;
}

/* One window of either pass: whole sectors read at a 512-aligned card offset
 * into @win after a partial-record carry, the whole records in it noted or
 * emitted, the rest slid down for the next turn. */
int qso_rslv_step(struct qso_rstream *t, void *user, qso_rd512 rd, uint32_t size,
                  uint8_t *win, uint32_t wincap, struct qso_rslot *slots,
                  uint32_t nslots, enum qso_rpass what,
                  void (*emit)(const uint8_t *rec, uint32_t n, void *euser),
                  void *euser)
{
    /* t->base is 0..3: so that win + base + carry, where the card reads to,
     * is 4-byte aligned (drivers/sd.h) */
    uint32_t room = ((wincap - t->base - t->carry) / 512u) * 512u;
    uint32_t left = t->pos < size ? size - t->pos : 0;
    uint32_t want = left > room ? room : left;  /* the last part ends with the
                                                   file: fat_read_at refuses more */
    uint32_t have, s, e;

    if (want) {
        if (rd(user, t->pos, win + t->base + t->carry, want))
            return -1;
        t->pos += want;
    }
    have = t->base + t->carry + want;
    s = t->base + (t->skip < want ? t->skip : want);    /* the first turn: up to where it starts */
    t->skip = 0;
    while ((e = rec_end(win, have, s)) != 0) {
        int has_id, del;
        uint32_t id, rev;

        if (what == QSO_R_IDS || what == QSO_R_REVISED) {
            rec_fields(&win[s], e - s, &has_id, &id, &rev, &del);
            if (has_id && id && (what == QSO_R_IDS || rev || del) && !table_put(slots, nslots, id, rev, del))
                t->flag |= QSO_R_FULL;
        } else if (what == QSO_R_ALL || qso_rslv_keep(&win[s], e - s, slots, nslots)) {
            emit(&win[s], e - s, euser);
        }
        s = e;
    }
    t->carry = have - s;                        /* a partial record remains, or nothing */
    if (t->pos >= size)
        return 0;                               /* at the end: a torn tail is left */
    if (!t->carry) {
        t->base = 0;
        return 1;
    }
    t->base = (4u - (t->carry & 3u)) & 3u;
    if (t->base + t->carry + 512u > wincap) {   /* a record bigger than the window */
        t->flag |= QSO_R_BIG;
        t->carry = t->base = 0;                 /* drop it and read on */
    } else {
        memmove(win + t->base, win + s, t->carry);
    }
    return 1;
}

/* a whole pass at once: 1 for any trouble (a card error: the count is low) */
static int stream(void *user, qso_rd512 rd, uint32_t size, uint8_t *win,
                  uint32_t wincap, struct qso_rslot *slots, uint32_t nslots,
                  enum qso_rpass what,
                  void (*emit)(const uint8_t *rec, uint32_t n, void *euser),
                  void *euser)
{
    struct qso_rstream t;
    int r;

    qso_rslv_start(&t, 0);
    while ((r = qso_rslv_step(&t, user, rd, size, win, wincap, slots, nslots, what, emit, euser)) > 0)
        ;
    return r < 0 || t.flag;
}

int qso_rslv_scan_stream(void *user, qso_rd512 rd, uint32_t size, uint8_t *win,
                         uint32_t wincap, struct qso_rslot *slots,
                         uint32_t nslots)
{
    memset(slots, 0, (size_t)nslots * sizeof *slots);
    return stream(user, rd, size, win, wincap, slots, nslots, QSO_R_IDS, 0, 0);
}

int qso_rslv_feed_stream(void *user, qso_rd512 rd, uint32_t size, uint8_t *win,
                         uint32_t wincap, const struct qso_rslot *slots,
                         uint32_t nslots,
                         void (*emit)(const uint8_t *rec, uint32_t n, void *euser),
                         void *euser)
{
    return stream(user, rd, size, win, wincap, (struct qso_rslot *)slots,
                  nslots, QSO_R_EMIT, emit, euser);
}

uint32_t qso_rec_end(const uint8_t *log, uint32_t len, uint32_t s)
{
    return s < len ? rec_end(log, len, s) : 0;
}

int qso_rec_id(const uint8_t *rec, uint32_t n, uint32_t *id, uint32_t *rev, int *del)
{
    int has_id, d;
    uint32_t i, r;

    rec_fields(rec, n, &has_id, &i, &r, &d);
    if (id)
        *id = i;
    if (rev)
        *rev = r;
    if (del)
        *del = d;
    return has_id;
}

#define QSO_SEEN_ZERO 0xA5A5A5A5u        /* the stored value for signature 0 */

void qso_seen_reset(struct qso_seen *s, uint32_t *mem, uint32_t words)
{
    s->slots = mem;
    s->words = words;
    s->used = 0;
    if (words)
        memset(mem, 0, (size_t)words * sizeof *mem);
}

int qso_seen_add(struct qso_seen *s, uint32_t sig)
{
    if (!s->words)
        return 1;                        /* no set: never dedup, count all */
    if (!sig)
        sig = QSO_SEEN_ZERO;
    uint32_t h = (sig * 2654435761u) % s->words;
    for (uint32_t probe = 0; probe < s->words; probe++) {
        uint32_t k = (h + probe) % s->words;
        if (!s->slots[k]) {
            s->slots[k] = sig;
            s->used++;
            return 1;                    /* new */
        }
        if (s->slots[k] == sig)
            return 0;                    /* already present */
    }
    return 1;                            /* full: stop deduping, count it */
}
