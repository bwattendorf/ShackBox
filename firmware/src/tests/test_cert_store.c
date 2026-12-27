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
    uint8_t der[CERT_SLOTS][SLOT_CAP];   /* Cn.DER: the public certificate */
    uint32_t der_len[CERT_SLOTS];
    char ops[64][24];           /* "read 0", "wipe 0 SEA", "put 1 CRT 40" */
    int nops;
    int fail_at;                /* op number to fail (-1 none) */
    int opn;
    int stop_after;             /* a "power cut": apply this many mutating ops, then fail the rest with no change (-1 = never) */
    int applied;                /* mutating ops applied so far */
    int spoil;                  /* what is put as a Cn.CRT reads back wrong */
    int no_wipe;                /* 1 + the CERT_WHICH_ that can not be wiped; 0 none */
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

static const char *which_name(int w)
{
    return w == CERT_WHICH_SEA ? "SEA" : w == CERT_WHICH_CER ? "DER" : "CRT";
}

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
    if (f->stop_after >= 0 && f->applied >= f->stop_after)
        return -9;              /* a power cut: nothing more is written */
    if (f->no_wipe == 1 + which)
        return -7;
    f->applied++;
    if (which == CERT_WHICH_SEA) {
        memset(f->sea[slot], 0, SLOT_CAP);
        f->sea_len[slot] = 0;
    } else if (which == CERT_WHICH_CER) {
        memset(f->der[slot], 0, SLOT_CAP);
        f->der_len[slot] = 0;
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
    if (f->stop_after >= 0 && f->applied >= f->stop_after)
        return -9;              /* a power cut: nothing more is written */
    f->applied++;
    if (len > SLOT_CAP)
        return -6;
    if (which == CERT_WHICH_SEA) {
        memcpy(f->sea[slot], buf, len);
        f->sea_len[slot] = len;
    } else if (which == CERT_WHICH_CER) {
        memcpy(f->der[slot], buf, len);
        f->der_len[slot] = len;
    } else {
        memcpy(f->crt[slot], buf, len);
        f->crt_len[slot] = len;
        if (f->spoil == 1)
            memset(f->crt[slot], '?', len);         /* the card says yes and keeps something else */
        if (f->spoil == 2)
            f->crt[slot][5] ^= 1;                   /* ... the call of somebody else */
    }
    return 0;
}

static int fk_read_der(void *ctx, int slot, uint8_t *buf, uint32_t cap, uint32_t *len)
{
    struct fake *f = ctx;
    if (!f->der_len[slot])
        return CERT_IO_NONE;
    if (f->der_len[slot] > cap)
        return -6;
    memcpy(buf, f->der[slot], f->der_len[slot]);
    *len = f->der_len[slot];
    return CERT_IO_OK;
}

static int fk_state(void *ctx, int slot)
{
    struct fake *f = ctx;

    return f->sea_len[slot] ? CERT_AT_KEY : f->crt_len[slot] || f->der_len[slot] ? CERT_AT_RESTS : CERT_AT_EMPTY;
}

static void fake_init(struct fake *f, struct cert_io *io)
{
    memset(f, 0, sizeof *f);
    f->fail_at = -1;
    f->stop_after = -1;
    io->read_crt = fk_read;
    io->read_der = fk_read_der;
    io->wipe = fk_wipe;
    io->put = fk_put;
    io->state = fk_state;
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
    uint8_t der[12];                    /* a made-up public certificate DER */
    int n;

    memset(der, 0xDE, sizeof der);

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
        CHECK(cert_store_find(&io, "Q0ABC", 291, 1) == -1);
    }

    /* ---- add to a free slot: SEA then CRT, no wipe ---- */
    fake_init(&f, &io);
    {
        uint8_t sealed[40];
        memset(sealed, 0xAA, sizeof sealed);
        int slot = cert_store_add(&io, &r, der, sizeof der, sealed, sizeof sealed);
        CHECK(slot == 0);
        /* no wipe happened; a put SEA came before a put CRT */
        CHECK(op_after(&f, 0, "wipe") == -1);
        int ps = op_after(&f, 0, "put 0 SEA");
        int pd = op_after(&f, 0, "put 0 DER");
        int pc = op_after(&f, 0, "put 0 CRT");
        CHECK(ps >= 0 && pd >= 0 && pc >= 0);
        CHECK(ps < pd && pd < pc);          /* key, then public DER, then record */
        CHECK(f.sea_len[0] == 40 && f.crt_len[0] > 0 && f.der_len[0] == sizeof der);
        /* the sender can read the public certificate DER back */
        uint8_t rb[16];
        uint32_t rl = 0;
        CHECK(cert_store_read_der(&io, 0, rb, sizeof rb, &rl) == CERT_IO_OK);
        CHECK(rl == sizeof der && rb[0] == 0xDE);
        /* a slot with no DER (a pre-DER certificate) reads NONE, not an error */
        CHECK(cert_store_read_der(&io, 1, rb, sizeof rb, &rl) == CERT_IO_NONE);
    }
    /* list shows it, find locates it */
    {
        struct cert_rec recs[CERT_SLOTS];
        int used[CERT_SLOTS], e = 0;
        CHECK(cert_store_list(&io, recs, used, &e) == 1);
        CHECK(used[0] && !used[1]);
        CHECK(!strcmp((char *)recs[0].f.call, "Q0ABC"));
        CHECK(cert_store_find(&io, "Q0ABC", 291, 1) == 0);
        CHECK(cert_store_find(&io, "Q0ABC", 1, 1) == -1);   /* different entity */
        CHECK(cert_store_free_slot(&io) == 1);
    }

    /* ---- replace: the SAME call+entity. The NEW certificate is written to
     *      a FREE slot, read back, and only THEN the old slot is wiped, so a
     *      power cut never leaves the call with no usable certificate ---- */
    {
        struct cert_rec r2 = rec("Q0ABC", 291, "999", "Park");
        uint8_t sealed[20];
        memset(sealed, 0xBB, sizeof sealed);
        f.nops = 0;                     /* fresh op log */
        int slot = cert_store_add(&io, &r2, der, sizeof der, sealed, sizeof sealed);
        CHECK(slot == 1);               /* a new free slot, not the old one */
        int ps = op_after(&f, 0, "put 1 SEA");
        int pd = op_after(&f, 0, "put 1 DER");
        int pc = op_after(&f, 0, "put 1 CRT");
        int ws = op_after(&f, 0, "wipe 0 SEA");
        int wd = op_after(&f, 0, "wipe 0 DER");
        int wc = op_after(&f, 0, "wipe 0 CRT");
        CHECK(ps >= 0 && pd >= 0 && pc >= 0 && ws >= 0 && wd >= 0 && wc >= 0);
        CHECK(ps < pd && pd < pc);      /* new key, then public DER, then record */
        /* the OLD slot is wiped only AFTER the new is fully written */
        CHECK(pc < ws && pc < wd && pc < wc);
        CHECK(ws < wc);                 /* the old key first */
        CHECK(f.der_len[1] == sizeof der && f.der_len[0] == 0);
        /* only the new certificate remains, in slot 1 */
        struct cert_rec recs[CERT_SLOTS];
        int used[CERT_SLOTS], e = 0;
        CHECK(cert_store_list(&io, recs, used, &e) == 1);
        CHECK(!used[0] && used[1]);
        CHECK(!strcmp(recs[1].serial, "999") && !strcmp(recs[1].profile, "Park"));
        /* put it back in slot 0 for the remove test below */
        fake_init(&f, &io);
        {
            uint8_t s2[20];
            memset(s2, 0xBB, sizeof s2);
            CHECK(cert_store_add(&io, &r2, der, sizeof der, s2, sizeof s2) == 0);
        }
    }

    /* ---- a test certificate never takes a real one's place, nor the other
     *      way round ---- */
    {
        struct cert_rec test = r;
        uint8_t sealed[20];
        struct cert_rec recs[CERT_SLOTS];
        int used[CERT_SLOTS], e = 0;

        memset(sealed, 0xBB, sizeof sealed);
        fake_init(&f, &io);
        CHECK(cert_store_add(&io, &r, der, sizeof der, sealed, sizeof sealed) == 0);
        test.f.issuer_is_arrl = 0;
        CHECK(cert_store_find(&io, "Q0ABC", 291, 0) == -1);
        CHECK(cert_store_add(&io, &test, der, sizeof der, sealed, sizeof sealed) == 1);
        CHECK(op_after(&f, 0, "wipe") == -1);
        CHECK(cert_store_list(&io, recs, used, &e) == 2);
        CHECK(cert_store_find(&io, "Q0ABC", 291, 0) == 1 && cert_store_find(&io, "Q0ABC", 291, 1) == 0);
    }

    /* ---- the new one is proven before the old is touched: a card that says
     *      yes and keeps something else leaves the old as it was ---- */
    for (int spoil = 1; spoil <= 2; spoil++) {
        struct cert_rec r2 = rec("Q0ABC", 291, "999", "Park");
        uint8_t sealed[20];

        memset(sealed, 0xBB, sizeof sealed);
        fake_init(&f, &io);
        CHECK(cert_store_add(&io, &r, der, sizeof der, sealed, sizeof sealed) == 0);
        f.nops = 0;
        f.spoil = spoil;
        CHECK(cert_store_add(&io, &r2, der, sizeof der, sealed, sizeof sealed) == CERT_ADD_IO);
        CHECK(op_after(&f, 0, "wipe 0") == -1);
        CHECK(f.sea_len[0] == sizeof sealed && f.crt_len[0] && f.der_len[0]);
        CHECK(cert_store_find(&io, "Q0ABC", 291, 1) == 0);
        CHECK(!f.sea_len[1] && !f.der_len[1] && !f.crt_len[1]);
    }

    /* ---- the old one can not be erased: the new one is stored all the same,
     *      and that is said; its public files are left to the next look ---- */
    for (int which = CERT_WHICH_CRT; which <= CERT_WHICH_CER; which++) {
        struct cert_rec r2 = rec("Q0ABC", 291, "999", "Park"), recs[CERT_SLOTS];
        int used[CERT_SLOTS], e = 0, got;
        uint8_t sealed[20];

        memset(sealed, 0xBB, sizeof sealed);
        fake_init(&f, &io);
        CHECK(cert_store_add(&io, &r, der, sizeof der, sealed, sizeof sealed) == 0);
        f.no_wipe = 1 + which;
        got = cert_store_add(&io, &r2, der, sizeof der, sealed, sizeof sealed);
        CHECK(got >= 0 && CERT_ADD_SLOT(got) == 1);
        CHECK(((got & CERT_ADD_OLD_KEPT) != 0) == (which == CERT_WHICH_SEA));
        CHECK(f.crt_len[1] && f.sea_len[1] && f.der_len[1]);
        f.no_wipe = 0;
        CHECK(cert_store_tidy(&io) == (which != CERT_WHICH_SEA));
        CHECK(cert_store_list(&io, recs, used, &e) == 1 + (which == CERT_WHICH_SEA));
        CHECK(which == CERT_WHICH_SEA || (!f.crt_len[0] && !f.der_len[0]));
        CHECK(used[1] == CERT_USED && !strcmp(recs[1].serial, "999"));
    }

    /* ---- a power cut in a REMOVE: finished at the next look ---- */
    for (int cut = 0; cut <= 3; cut++) {
        struct cert_rec recs[CERT_SLOTS];
        int used[CERT_SLOTS], e = 0;
        uint8_t sealed[20];

        memset(sealed, 0xBB, sizeof sealed);
        fake_init(&f, &io);
        CHECK(cert_store_add(&io, &r, der, sizeof der, sealed, sizeof sealed) == 0);
        f.stop_after = f.applied + cut;
        CHECK((cert_store_remove(&io, 0) == 0) == (cut == 3));
        f.stop_after = -1;
        CHECK(cert_store_tidy(&io) == (cut == 1 || cut == 2));
        CHECK(cert_store_list(&io, recs, used, &e) == (cut == 0));
        CHECK(cut ? !f.sea_len[0] && !f.der_len[0] && !f.crt_len[0] : f.sea_len[0] && f.der_len[0] && f.crt_len[0]);
        CHECK(cert_store_tidy(&io) == 0);       /* and nothing of a whole one */
    }

    /* ---- a key whose Cn.CRT can not be read: listed as that, its slot not
     *      free, never written over, and REMOVE takes it away ---- */
    {
        struct cert_rec recs[CERT_SLOTS];
        int used[CERT_SLOTS], e = 0;
        uint8_t sealed[20];

        memset(sealed, 0xBB, sizeof sealed);
        fake_init(&f, &io);
        CHECK(cert_store_add(&io, &r, der, sizeof der, sealed, sizeof sealed) == 0);
        memset(f.crt[0], '?', f.crt_len[0]);
        CHECK(cert_store_tidy(&io) == 0);
        CHECK(cert_store_list(&io, recs, used, &e) == 1);
        CHECK(used[0] == CERT_DAMAGED && !recs[0].f.call[0]);
        CHECK(cert_store_free_slot(&io) == 1);
        CHECK(cert_store_find(&io, "", -1, 0) == -1);
        CHECK(cert_store_add(&io, &r, der, sizeof der, sealed, sizeof sealed) == 1);
        CHECK(f.sea_len[0] == sizeof sealed);
        CHECK(cert_store_remove(&io, 0) == 0 && !f.sea_len[0]);
        CHECK(cert_store_list(&io, recs, used, &e) == 1 && used[1] == CERT_USED);
    }

    /* ---- power cut at ANY step of a replace leaves old OR new usable,
     *      never neither (the core crash-safety requirement) ---- */
    {
        struct cert_rec r2 = rec("Q0ABC", 291, "777", "Field");
        uint8_t sealed[16];
        int k;
        memset(sealed, 0xEE, sizeof sealed);
        /* a replace now has six mutating writes: put SEA, put DER, put CRT,
         * then wipe the old SEA, DER and CRT. Cut after each (k == 6 is no
         * cut). */
        for (k = 0; k <= 6; k++) {
            /* a fresh card holding the OLD Q0ABC in slot 0 (a pre-DER
             * certificate: key + record, no public DER file) */
            struct cert_rec old = rec("Q0ABC", 291, "111", "Home");
            uint8_t crt[CERT_REC_MAX];
            int n;
            fake_init(&f, &io);
            n = cert_rec_write(&old, crt, sizeof crt);
            memcpy(f.crt[0], crt, (unsigned)n); f.crt_len[0] = (uint32_t)n;
            memset(f.sea[0], 0x11, 16);        f.sea_len[0] = 16;
            /* cut the power after k mutating writes */
            f.stop_after = k;
            cert_store_add(&io, &r2, der, sizeof der, sealed, sizeof sealed);
            /* whatever happened, some slot still holds a complete,
             * readable certificate for Q0ABC */
            int good = 0, s;
            for (s = 0; s < CERT_SLOTS; s++) {
                struct cert_rec got;
                if (f.crt_len[s] && f.sea_len[s] &&
                    cert_rec_parse(f.crt[s], f.crt_len[s], &got) == 0 &&
                    !strcmp((char *)got.f.call, "Q0ABC")) {
                    good = 1;
                    /* a listed NEW record (serial 777) is the commit point,
                     * written only after its DER, so its DER is on the card */
                    if (!strcmp(got.serial, "777"))
                        CHECK(f.der_len[s] == sizeof der);
                }
            }
            CHECK(good);
            if (!good)
                printf("  cut after %d mutating ops: NEITHER usable\n", k);
        }
    }

    /* ---- remove: SEA (the key) then CRT, each zeros-then-deleted ---- */
    {
        uint8_t sealed[20];
        fake_init(&f, &io);
        memset(sealed, 0xBB, sizeof sealed);
        CHECK(cert_store_add(&io, &r, der, sizeof der, sealed, sizeof sealed) == 0);
        f.nops = 0;
        CHECK(cert_store_remove(&io, 0) == 0);
        int ws = op_after(&f, 0, "wipe 0 SEA");
        int wd = op_after(&f, 0, "wipe 0 DER");
        int wc = op_after(&f, 0, "wipe 0 CRT");
        CHECK(ws >= 0 && wd >= 0 && wc >= 0 && ws < wc);   /* key first */
        CHECK(f.sea_len[0] == 0 && f.der_len[0] == 0 && f.crt_len[0] == 0);
        /* the public DER is gone too */
        uint8_t rb[16];
        uint32_t rl = 0;
        CHECK(cert_store_read_der(&io, 0, rb, sizeof rb, &rl) == CERT_IO_NONE);
        struct cert_rec recs[CERT_SLOTS];
        int used[CERT_SLOTS], e = 0;
        CHECK(cert_store_list(&io, recs, used, &e) == 0);
    }

    /* ---- full store: 8 distinct, the 9th distinct is refused; a replace
     *      needs a free slot too, so it is also refused when full ---- */
    fake_init(&f, &io);
    {
        uint8_t sealed[8];
        memset(sealed, 0xCC, sizeof sealed);
        for (int i = 0; i < CERT_SLOTS; i++) {
            char call[8];
            format(call, sizeof call, "Q0AB%d", i);
            struct cert_rec ri = rec(call, 100 + i, "1", "Home");
            CHECK(cert_store_add(&io, &ri, der, sizeof der, sealed, sizeof sealed) == i);
        }
        CHECK(cert_store_free_slot(&io) == -1);
        struct cert_rec r9 = rec("Q0ZZZ", 200, "1", "Home");
        CHECK(cert_store_add(&io, &r9, der, sizeof der, sealed, sizeof sealed) == CERT_ADD_FULL);
        /* a replace when full is refused (no free slot to stage the new):
         * the app asks the operator to remove one first */
        struct cert_rec r3 = rec("Q0AB3", 103, "7", "Home");
        CHECK(cert_store_add(&io, &r3, der, sizeof der, sealed, sizeof sealed) == CERT_ADD_FULL);
    }

    /* ---- a card error partway is reported, not a crash ---- */
    fake_init(&f, &io);
    {
        uint8_t sealed[8];
        memset(sealed, 0xDD, sizeof sealed);
        f.fail_at = 0;                  /* the first io call fails */
        CHECK(cert_store_add(&io, &r, der, sizeof der, sealed, sizeof sealed) == CERT_ADD_IO);
    }

    return check_done("test_cert_store");
}
