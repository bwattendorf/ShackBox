/* The LOG SEND certificate store policy (app/cert_store.c,
 * docs/LOGGING_DESIGN.md B5.3/B5.5/B5.7): the Cn.CRT record round-trips,
 * the list/find/free-slot rules, and above all that a replace and a remove
 * overwrite the OLD files with zeros BEFORE writing or deleting. A RAM
 * fake stands in for the card and records every operation in order.
 * Made-up calls only (Q-prefix). No card, FFI or radio. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../app/cert_store.h"

/* ---- a RAM store that logs its operations ---- */
#define SLOT_CAP 512
struct fake {
    uint8_t crt[CERT_SLOTS][SLOT_CAP];
    uint32_t crt_len[CERT_SLOTS];
    uint8_t sea[CERT_SLOTS][SLOT_CAP];
    uint32_t sea_len[CERT_SLOTS];
    char ops[64][24];           /* "read 0", "wipe 0 SEA", "put 1 CRT 40" */
    int nops;
    int fail_at;                /* op number to fail (-1 none) */
    int opn;
};

static void logop(struct fake *f, const char *s)
{
    if (f->nops < 64) {
        int i;
        for (i = 0; i < 23 && s[i]; i++)
            f->ops[f->nops][i] = s[i];
        f->ops[f->nops][i] = 0;
        f->nops++;
    }
}

static const char *which_name(int w) { return w == CERT_WHICH_SEA ? "SEA" : "CRT"; }

static int fk_read(void *ctx, int slot, uint8_t *buf, uint32_t cap, uint32_t *len)
{
    struct fake *f = ctx;
    char line[24];
    format(line, sizeof line, "read %d", slot);
    logop(f, line);
    if (f->fail_at == f->opn++)
        return -5;
    if (!f->crt_len[slot])
        return CERT_IO_NONE;
    if (f->crt_len[slot] > cap)
        return -6;
    memcpy(buf, f->crt[slot], f->crt_len[slot]);
    *len = f->crt_len[slot];
    return CERT_IO_OK;
}

static int fk_wipe(void *ctx, int slot, int which)
{
    struct fake *f = ctx;
    char line[24];
    format(line, sizeof line, "wipe %d %s", slot, which_name(which));
    logop(f, line);
    if (f->fail_at == f->opn++)
        return -5;
    if (which == CERT_WHICH_SEA) {
        memset(f->sea[slot], 0, SLOT_CAP);
        f->sea_len[slot] = 0;
    } else {
        memset(f->crt[slot], 0, SLOT_CAP);
        f->crt_len[slot] = 0;
    }
    return 0;
}

static int fk_put(void *ctx, int slot, int which, const uint8_t *buf, uint32_t len)
{
    struct fake *f = ctx;
    char line[24];
    format(line, sizeof line, "put %d %s %lu", slot, which_name(which), (unsigned long)len);
    logop(f, line);
    if (f->fail_at == f->opn++)
        return -5;
    if (len > SLOT_CAP)
        return -6;
    if (which == CERT_WHICH_SEA) {
        memcpy(f->sea[slot], buf, len);
        f->sea_len[slot] = len;
    } else {
        memcpy(f->crt[slot], buf, len);
        f->crt_len[slot] = len;
    }
    return 0;
}

static void fake_init(struct fake *f, struct cert_io *io)
{
    memset(f, 0, sizeof *f);
    f->fail_at = -1;
    io->read_crt = fk_read;
    io->wipe = fk_wipe;
    io->put = fk_put;
    io->ctx = f;
}

static struct cert_rec rec(const char *call, int dxcc, const char *serial, const char *prof)
{
    struct cert_rec r;
    int i;
    memset(&r, 0, sizeof r);
    for (i = 0; i < 15 && call[i]; i++)
        r.f.call[i] = call[i];
    r.f.dxcc = dxcc;
    r.f.valid_from.y = 2026; r.f.valid_from.m = 3; r.f.valid_from.d = 14;
    r.f.valid_to.y = 2029; r.f.valid_to.m = 3; r.f.valid_to.d = 14;
    r.f.issuer_is_arrl = 1;
    format(r.serial, sizeof r.serial, "%s", serial);
    format(r.profile, sizeof r.profile, "%s", prof);
    return r;
}

/* the op after op @from whose text starts with @pre; -1 none */
static int op_after(struct fake *f, int from, const char *pre)
{
    for (int i = from; i < f->nops; i++)
        if (!strncmp(f->ops[i], pre, strlen(pre)))
            return i;
    return -1;
}

int main(void)
{
    struct fake f;
    struct cert_io io;
    struct cert_rec r, back;
    uint8_t buf[CERT_REC_MAX];
    int n;

    /* ---- record round-trip ---- */
    r = rec("Q0ABC", 291, "123456", "Home");
    r.f.qso_from.y = 2009; r.f.qso_from.m = 5; r.f.qso_from.d = 1;
    n = cert_rec_write(&r, buf, sizeof buf);
    CHECK(n > 0);
    CHECK(cert_rec_parse(buf, (uint32_t)n, &back) == 0);
    CHECK(!strcmp((char *)back.f.call, "Q0ABC"));
    CHECK(back.f.dxcc == 291);
    CHECK(back.f.valid_to.y == 2029 && back.f.valid_to.m == 3 && back.f.valid_to.d == 14);
    CHECK(back.f.qso_from.y == 2009);
    CHECK(back.f.issuer_is_arrl == 1);
    CHECK(!strcmp(back.serial, "123456"));
    CHECK(!strcmp(back.profile, "Home"));
    /* a record with no call does not parse */
    {
        const char *bad = "DXCC 291\n";
        CHECK(cert_rec_parse((const uint8_t *)bad, (uint32_t)strlen(bad), &back) == -1);
    }
    /* a buffer too small is refused, nothing written past it */
    CHECK(cert_rec_write(&r, buf, 4) == -1);

    /* ---- empty store ---- */
    fake_init(&f, &io);
    {
        struct cert_rec recs[CERT_SLOTS];
        int used[CERT_SLOTS], e = 0;
        CHECK(cert_store_list(&io, recs, used, &e) == 0);
        CHECK(cert_store_free_slot(&io) == 0);
        CHECK(cert_store_find(&io, "Q0ABC", 291) == -1);
    }

    /* ---- add to a free slot: SEA then CRT, no wipe ---- */
    fake_init(&f, &io);
    {
        uint8_t sealed[40];
        memset(sealed, 0xAA, sizeof sealed);
        int slot = cert_store_add(&io, &r, sealed, sizeof sealed);
        CHECK(slot == 0);
        /* no wipe happened; a put SEA came before a put CRT */
        CHECK(op_after(&f, 0, "wipe") == -1);
        int ps = op_after(&f, 0, "put 0 SEA");
        int pc = op_after(&f, 0, "put 0 CRT");
        CHECK(ps >= 0 && pc >= 0 && ps < pc);
        CHECK(f.sea_len[0] == 40 && f.crt_len[0] > 0);
    }
    /* list shows it, find locates it */
    {
        struct cert_rec recs[CERT_SLOTS];
        int used[CERT_SLOTS], e = 0;
        CHECK(cert_store_list(&io, recs, used, &e) == 1);
        CHECK(used[0] && !used[1]);
        CHECK(!strcmp((char *)recs[0].f.call, "Q0ABC"));
        CHECK(cert_store_find(&io, "Q0ABC", 291) == 0);
        CHECK(cert_store_find(&io, "Q0ABC", 1) == -1);   /* different entity */
        CHECK(cert_store_free_slot(&io) == 1);
    }

    /* ---- replace: the SAME call+entity reuses slot 0, OLD files wiped
     *      with zeros BEFORE the new ones are written ---- */
    {
        struct cert_rec r2 = rec("Q0ABC", 291, "999", "Park");
        uint8_t sealed[20];
        memset(sealed, 0xBB, sizeof sealed);
        f.nops = 0;                     /* fresh op log */
        int slot = cert_store_add(&io, &r2, sealed, sizeof sealed);
        CHECK(slot == 0);               /* reused, not a new slot */
        int ws = op_after(&f, 0, "wipe 0 SEA");
        int wc = op_after(&f, 0, "wipe 0 CRT");
        int ps = op_after(&f, 0, "put 0 SEA");
        int pc = op_after(&f, 0, "put 0 CRT");
        CHECK(ws >= 0 && wc >= 0 && ps >= 0 && pc >= 0);
        /* both wipes come before both puts (zeros over the old first) */
        CHECK(ws < ps && ws < pc && wc < ps && wc < pc);
        CHECK(ps < pc);                 /* SEA before CRT */
        /* the new values are in place */
        struct cert_rec recs[CERT_SLOTS];
        int used[CERT_SLOTS], e = 0;
        CHECK(cert_store_list(&io, recs, used, &e) == 1);
        CHECK(!strcmp(recs[0].serial, "999") && !strcmp(recs[0].profile, "Park"));
        CHECK(f.sea_len[0] == 20);
    }

    /* ---- remove: SEA (the key) then CRT, each zeros-then-deleted ---- */
    {
        f.nops = 0;
        CHECK(cert_store_remove(&io, 0) == 0);
        int ws = op_after(&f, 0, "wipe 0 SEA");
        int wc = op_after(&f, 0, "wipe 0 CRT");
        CHECK(ws >= 0 && wc >= 0 && ws < wc);   /* key first */
        CHECK(f.sea_len[0] == 0 && f.crt_len[0] == 0);
        struct cert_rec recs[CERT_SLOTS];
        int used[CERT_SLOTS], e = 0;
        CHECK(cert_store_list(&io, recs, used, &e) == 0);
    }

    /* ---- full store: 8 distinct, the 9th distinct is refused ---- */
    fake_init(&f, &io);
    {
        uint8_t sealed[8];
        memset(sealed, 0xCC, sizeof sealed);
        for (int i = 0; i < CERT_SLOTS; i++) {
            char call[8];
            format(call, sizeof call, "Q0AB%d", i);
            struct cert_rec ri = rec(call, 100 + i, "1", "Home");
            CHECK(cert_store_add(&io, &ri, sealed, sizeof sealed) == i);
        }
        CHECK(cert_store_free_slot(&io) == -1);
        struct cert_rec r9 = rec("Q0ZZZ", 200, "1", "Home");
        CHECK(cert_store_add(&io, &r9, sealed, sizeof sealed) == CERT_ADD_FULL);
        /* but replacing an existing call still works when full */
        struct cert_rec r3 = rec("Q0AB3", 103, "7", "Home");
        CHECK(cert_store_add(&io, &r3, sealed, sizeof sealed) == 3);
    }

    /* ---- a card error partway is reported, not a crash ---- */
    fake_init(&f, &io);
    {
        uint8_t sealed[8];
        memset(sealed, 0xDD, sizeof sealed);
        f.fail_at = 0;                  /* the first io call fails */
        CHECK(cert_store_add(&io, &r, sealed, sizeof sealed) == CERT_ADD_IO);
    }

    return check_done("test_cert_store");
}
