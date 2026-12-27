/* The LOG SEND certificate store policy. See cert_store.h. Pure logic over
 * the cert_io vtable; the Cn.CRT record is our own small text. */

#include "cert_store.h"
#include "lib.h"                /* format, lib_mem* */

/* ---- small parse helpers (no stdlib) ---- */

static int str_eq(const char *a, const char *b)
{
    int i;
    for (i = 0; i < 16; i++) {
        if (a[i] != b[i])
            return 0;
        if (a[i] == 0)
            return 1;
    }
    return 1;
}

/* parse a signed decimal from @p[0..n); *@out the value, returns bytes used */
static int parse_int(const char *p, int n, int32_t *out)
{
    int i = 0, neg = 0;
    int32_t v = 0;
    if (i < n && p[i] == '-') { neg = 1; i++; }
    while (i < n && p[i] >= '0' && p[i] <= '9') {
        v = v * 10 + (p[i] - '0');
        i++;
    }
    *out = neg ? -v : v;
    return i;
}

/* parse "y m d" from @p[0..n) into @d */
static void parse_ymd(const char *p, int n, struct cert_date *d)
{
    int i = 0;
    int32_t y = 0, m = 0, dd = 0;
    i += parse_int(p + i, n - i, &y);
    while (i < n && p[i] == ' ') i++;
    i += parse_int(p + i, n - i, &m);
    while (i < n && p[i] == ' ') i++;
    i += parse_int(p + i, n - i, &dd);
    d->y = (uint16_t)y;
    d->m = (uint8_t)m;
    d->d = (uint8_t)dd;
}

/* ---- the record ---- */

int cert_rec_write(const struct cert_rec *r, uint8_t *out, uint32_t cap)
{
    char tmp[CERT_REC_MAX];
    int off = 0;

    off += format(tmp + off, (int)sizeof tmp - off, "CALL %s\n", (const char *)r->f.call);
    off += format(tmp + off, (int)sizeof tmp - off, "DXCC %ld\n", (long)r->f.dxcc);
    off += format(tmp + off, (int)sizeof tmp - off, "VF %u %u %u\n",
                  r->f.valid_from.y, r->f.valid_from.m, r->f.valid_from.d);
    off += format(tmp + off, (int)sizeof tmp - off, "VT %u %u %u\n",
                  r->f.valid_to.y, r->f.valid_to.m, r->f.valid_to.d);
    off += format(tmp + off, (int)sizeof tmp - off, "QF %u %u %u\n",
                  r->f.qso_from.y, r->f.qso_from.m, r->f.qso_from.d);
    off += format(tmp + off, (int)sizeof tmp - off, "QT %u %u %u\n",
                  r->f.qso_to.y, r->f.qso_to.m, r->f.qso_to.d);
    off += format(tmp + off, (int)sizeof tmp - off, "ARRL %d\n", r->f.issuer_is_arrl ? 1 : 0);
    if (r->serial[0])
        off += format(tmp + off, (int)sizeof tmp - off, "SER %s\n", r->serial);
    if (r->profile[0])
        off += format(tmp + off, (int)sizeof tmp - off, "PROF %s\n", r->profile);

    if (off <= 0 || (uint32_t)off > cap)
        return -1;
    memcpy(out, tmp, (unsigned)off);
    return off;
}

/* the start and length of the next line in @data[*at..len); 0 if no more */
static int next_line(const uint8_t *data, uint32_t len, uint32_t *at, const char **line, int *ll)
{
    uint32_t s, e;
    if (*at >= len)
        return 0;
    s = *at;
    e = s;
    while (e < len && data[e] != '\n')
        e++;
    *line = (const char *)(data + s);
    *ll = (int)(e - s);
    /* drop a trailing CR */
    if (*ll > 0 && (*line)[*ll - 1] == '\r')
        (*ll)--;
    *at = (e < len) ? e + 1 : len;
    return 1;
}

/* does line start with @key followed by a space? if so, *@val/@vl the rest */
static int key_is(const char *line, int ll, const char *key, const char **val, int *vl)
{
    int k = 0;
    while (key[k]) {
        if (k >= ll || line[k] != key[k])
            return 0;
        k++;
    }
    if (k >= ll || line[k] != ' ')
        return 0;
    k++;
    *val = line + k;
    *vl = ll - k;
    return 1;
}

int cert_rec_parse(const uint8_t *data, uint32_t len, struct cert_rec *r)
{
    uint32_t at = 0;
    const char *line, *v;
    int ll, vl;
    char tmp[64];

    memset(r, 0, sizeof *r);
    r->f.dxcc = -1;

    while (next_line(data, len, &at, &line, &ll)) {
        if (key_is(line, ll, "CALL", &v, &vl)) {
            int i;
            for (i = 0; i < 15 && i < vl; i++)
                r->f.call[i] = (uint8_t)v[i];
            r->f.call[i] = 0;
        } else if (key_is(line, ll, "DXCC", &v, &vl)) {
            int32_t d;
            parse_int(v, vl, &d);
            r->f.dxcc = d;
        } else if (key_is(line, ll, "VF", &v, &vl)) {
            parse_ymd(v, vl, &r->f.valid_from);
        } else if (key_is(line, ll, "VT", &v, &vl)) {
            parse_ymd(v, vl, &r->f.valid_to);
        } else if (key_is(line, ll, "QF", &v, &vl)) {
            parse_ymd(v, vl, &r->f.qso_from);
        } else if (key_is(line, ll, "QT", &v, &vl)) {
            parse_ymd(v, vl, &r->f.qso_to);
        } else if (key_is(line, ll, "ARRL", &v, &vl)) {
            int32_t a;
            parse_int(v, vl, &a);
            r->f.issuer_is_arrl = a ? 1 : 0;
        } else if (key_is(line, ll, "SER", &v, &vl)) {
            int c = vl < CERT_SERIAL_MAX - 1 ? vl : CERT_SERIAL_MAX - 1;
            memcpy(r->serial, v, (unsigned)c);
            r->serial[c] = 0;
        } else if (key_is(line, ll, "PROF", &v, &vl)) {
            int c = vl < CERT_PROFILE_MAX - 1 ? vl : CERT_PROFILE_MAX - 1;
            memcpy(r->profile, v, (unsigned)c);
            r->profile[c] = 0;
        }
    }
    (void)tmp;
    return r->f.call[0] ? 0 : -1;
}

/* ---- the store ---- */

/* read + parse slot: CERT_USED (and *@r), CERT_DAMAGED, 0 empty, -1 card error */
static int slot_rec(const struct cert_io *io, int slot, struct cert_rec *r)
{
    uint8_t buf[CERT_REC_MAX];
    uint32_t len = 0;
    int rv = io->read_crt(io->ctx, slot, buf, sizeof buf, &len);
    if (rv == CERT_IO_NONE)
        return 0;
    if (rv < 0)
        return -1;
    if (rv == CERT_IO_BAD || cert_rec_parse(buf, len, r)) {
        memset(r, 0, sizeof *r);        /* garbage, and a key beside it: not ours to write over */
        r->f.dxcc = -1;
        return CERT_DAMAGED;
    }
    return CERT_USED;
}

int cert_store_tidy(const struct cert_io *io)
{
    int n = 0, s;

    for (s = 0; s < CERT_SLOTS; s++) {
        int at = io->state(io->ctx, s);

        if (at < 0)
            return -1;
        if (at != CERT_AT_RESTS)
            continue;
        if (io->wipe(io->ctx, s, CERT_WHICH_SEA) < 0 || io->wipe(io->ctx, s, CERT_WHICH_CER) < 0 ||
            io->wipe(io->ctx, s, CERT_WHICH_CRT) < 0)
            return -1;
        n++;
    }
    return n;
}

int cert_store_list(const struct cert_io *io, struct cert_rec recs[CERT_SLOTS],
                    int used[CERT_SLOTS], int *err)
{
    int n = 0, s;
    for (s = 0; s < CERT_SLOTS; s++) {
        int rv = slot_rec(io, s, &recs[s]);
        if (rv < 0) {
            if (err)
                *err = s;
            return -1;
        }
        used[s] = rv;
        n += rv != 0;
    }
    return n;
}

int cert_store_find(const struct cert_io *io, const char *call, int32_t dxcc, int arrl)
{
    int s;
    struct cert_rec r;
    for (s = 0; s < CERT_SLOTS; s++) {
        int rv = slot_rec(io, s, &r);
        if (rv < 0)
            return -2;
        if (rv == CERT_USED && r.f.dxcc == dxcc && !r.f.issuer_is_arrl == !arrl && str_eq((const char *)r.f.call, call))
            return s;
    }
    return -1;
}

int cert_store_free_slot(const struct cert_io *io)
{
    int s;
    struct cert_rec r;
    for (s = 0; s < CERT_SLOTS; s++) {
        int rv = slot_rec(io, s, &r);
        if (rv < 0)
            return -2;
        if (!rv)
            return s;
    }
    return -1;
}

int cert_store_add(const struct cert_io *io, const struct cert_rec *r,
                   const uint8_t *cert_der, uint32_t cert_der_len,
                   const uint8_t *sealed, uint32_t sealed_len)
{
    uint8_t crt[CERT_REC_MAX];
    struct cert_rec check;
    int old, new_slot, n;

    old = cert_store_find(io, (const char *)r->f.call, r->f.dxcc, r->f.issuer_is_arrl);
    if (old == -2)
        return CERT_ADD_IO;

    /* always write the new certificate into a FREE slot first */
    new_slot = cert_store_free_slot(io);
    if (new_slot == -2)
        return CERT_ADD_IO;
    if (new_slot < 0)
        return CERT_ADD_FULL;           /* a replace needs a free slot too */

    /* the key first, then the public certificate DER, then the public
     * record: the Cn.CRT is written last, so a complete (listing) slot
     * always has its key and its DER too, while an interrupted write leaves
     * the new slot without a Cn.CRT (it does not list) and the old whole */
    if (io->put(io->ctx, new_slot, CERT_WHICH_SEA, sealed, sealed_len) < 0)
        return CERT_ADD_IO;
    /* with none, not one that a power cut left there of another certificate */
    if (!cert_der_len && io->wipe(io->ctx, new_slot, CERT_WHICH_CER) < 0) {
        io->wipe(io->ctx, new_slot, CERT_WHICH_SEA);
        return CERT_ADD_IO;
    }
    if (cert_der_len &&
        io->put(io->ctx, new_slot, CERT_WHICH_CER, cert_der, cert_der_len) < 0) {
        io->wipe(io->ctx, new_slot, CERT_WHICH_SEA);
        return CERT_ADD_IO;
    }
    n = cert_rec_write(r, crt, sizeof crt);
    if (n < 0) {
        io->wipe(io->ctx, new_slot, CERT_WHICH_CER);
        io->wipe(io->ctx, new_slot, CERT_WHICH_SEA);    /* tidy the orphan key */
        return CERT_ADD_IO;
    }
    if (io->put(io->ctx, new_slot, CERT_WHICH_CRT, crt, (uint32_t)n) < 0) {
        io->wipe(io->ctx, new_slot, CERT_WHICH_CRT);
        io->wipe(io->ctx, new_slot, CERT_WHICH_CER);
        io->wipe(io->ctx, new_slot, CERT_WHICH_SEA);
        return CERT_ADD_IO;
    }

    /* check the new slot is readable before touching the old one */
    if (slot_rec(io, new_slot, &check) != CERT_USED || !str_eq(check.f.call, r->f.call) || check.f.dxcc != r->f.dxcc) {
        io->wipe(io->ctx, new_slot, CERT_WHICH_CRT);
        io->wipe(io->ctx, new_slot, CERT_WHICH_CER);
        io->wipe(io->ctx, new_slot, CERT_WHICH_SEA);
        return CERT_ADD_IO;
    }

    /* now the new certificate is complete and proven: wipe the old one,
     * key first (B5.5 Replace, B5.7). A crash here leaves the new whole. */
    if (old >= 0 && old != new_slot) {
        if (io->wipe(io->ctx, old, CERT_WHICH_SEA) < 0)
            return new_slot | CERT_ADD_OLD_KEPT;
        /* no secret, but the ham's name and e-mail: if one fails, the next
         * look at the store does it (cert_store_tidy) */
        io->wipe(io->ctx, old, CERT_WHICH_CER);
        io->wipe(io->ctx, old, CERT_WHICH_CRT);
    }
    return new_slot;
}

int cert_store_read_der(const struct cert_io *io, int slot, uint8_t *buf,
                        uint32_t cap, uint32_t *len)
{
    if (slot < 0 || slot >= CERT_SLOTS)
        return -1;
    if (!io->read_der)
        return CERT_IO_NONE;        /* a provider that predates Cn.DER */
    return io->read_der(io->ctx, slot, buf, cap, len);
}

int cert_store_remove(const struct cert_io *io, int slot)
{
    int r;
    if (slot < 0 || slot >= CERT_SLOTS)
        return -1;
    if ((r = io->wipe(io->ctx, slot, CERT_WHICH_SEA)) < 0)
        return r;
    if ((r = io->wipe(io->ctx, slot, CERT_WHICH_CER)) < 0)
        return r;
    if ((r = io->wipe(io->ctx, slot, CERT_WHICH_CRT)) < 0)
        return r;
    return 0;
}
