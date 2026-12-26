/* Winning-non-deleted resolution of the one logbook (app/qso_resolve.c):
 * the highest APP_SHACKBOX_REV of an id wins, a deletion of that id drops it,
 * an unnumbered record is always kept, two records of one id count once, and
 * the id table reports when it overflows. Calls made up (K1ABC, W1AW). Pure:
 * hand-written ADIF journal records, no card, no crate. */
#include <stdio.h>
#include <string.h>

#include "../app/qso_resolve.c"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

/* The journal, made up: id 1 a plain contact; id 2 edited (rev 0 then 1);
 * id 3 logged then deleted (rev 0 then a rev-1 deletion); two unnumbered
 * records; and a torn tail with no <EOR> that must be ignored. */
static const char LOG[] =
    "<CALL:5>K1ABC <QSO_DATE:8>20261225 <TIME_ON:6>143000 <BAND:3>20M <MODE:3>FT8 "
    "<APP_SHACKBOX_ID:1>1 <APP_SHACKBOX_REV:1>0 <APP_SHACKBOX_CK:8>00000000 <EOR>\r\n"
    "<CALL:4>W1AW <QSO_DATE:8>20261225 <TIME_ON:6>150000 <BAND:3>40M <MODE:2>CW "
    "<APP_SHACKBOX_ID:1>2 <APP_SHACKBOX_REV:1>0 <APP_SHACKBOX_CK:8>00000000 <EOR>\r\n"
    "<CALL:4>W1AW <NAME:3>PAT <QSO_DATE:8>20261225 <TIME_ON:6>150000 <BAND:3>40M <MODE:2>CW "
    "<APP_SHACKBOX_ID:1>2 <APP_SHACKBOX_REV:1>1 <APP_SHACKBOX_CK:8>00000000 <EOR>\r\n"
    "<CALL:5>K5XYZ <QSO_DATE:8>20261225 <TIME_ON:6>160000 <BAND:3>15M <MODE:3>FT8 "
    "<APP_SHACKBOX_ID:1>3 <APP_SHACKBOX_REV:1>0 <APP_SHACKBOX_CK:8>00000000 <EOR>\r\n"
    "<APP_SHACKBOX_ID:1>3 <APP_SHACKBOX_REV:1>1 <APP_SHACKBOX_DEL:1>Y <APP_SHACKBOX_CK:8>00000000 <EOR>\r\n"
    "<CALL:5>N0ONE <QSO_DATE:8>20261225 <TIME_ON:6>170000 <BAND:3>80M <MODE:3>SSB <EOR>\r\n"
    "<CALL:5>N0TWO <QSO_DATE:8>20261225 <TIME_ON:6>171000 <BAND:3>80M <MODE:3>SSB <EOR>\r\n"
    "<CALL:5>W9TRN <QSO_DATE:8>20261225 <TIME_ON:6>180000 <BAND:3>20M <MODE:3>FT8 ";
/* the last line has no <EOR>: a torn tail, must be left out */

struct seen {
    int ids[16];      /* APP_SHACKBOX_ID of each emitted record, 0 unnumbered */
    int calls_w1aw;   /* emitted records whose call is W1AW */
    int saw_k5xyz;    /* an emitted record mentions K5XYZ (the deleted one) */
    int saw_w9trn;    /* an emitted record mentions W9TRN (the torn tail) */
    int n;
};

static int rec_id(const uint8_t *rec, uint32_t n)
{
    int has; uint32_t id, rev; int del;
    rec_fields(rec, n, &has, &id, &rev, &del);
    return has ? (int)id : 0;
}

static int rec_has_call(const uint8_t *rec, uint32_t n, const char *call)
{
    uint32_t cl = (uint32_t)strlen(call);
    for (uint32_t i = 0; i + cl <= n; i++)
        if (!memcmp(rec + i, call, cl))
            return 1;
    return 0;
}

static void collect(const uint8_t *rec, uint32_t n, void *user)
{
    struct seen *s = user;
    if (s->n < 16)
        s->ids[s->n] = rec_id(rec, n);
    s->n++;
    if (rec_has_call(rec, n, "W1AW"))
        s->calls_w1aw++;
    if (rec_has_call(rec, n, "K5XYZ"))
        s->saw_k5xyz = 1;
    if (rec_has_call(rec, n, "W9TRN"))
        s->saw_w9trn = 1;
}

static int emitted_id(const struct seen *s, int id)
{
    int c = 0;
    for (int i = 0; i < s->n && i < 16; i++)
        if (s->ids[i] == id)
            c++;
    return c;
}

/* A card stand-in for the streaming path, as strict as the radio's:
 * fat_read_at refuses a part past the file's end and an offset inside a
 * sector, sd_read needs 4-byte aligned memory; whole sectors are written. */
struct card {
    const uint8_t *buf;
    uint32_t size;
    uint32_t reads;
    uint32_t bad;                       /* the read that fails, 0 none */
    uint32_t refused;
};

static int card_rd(void *user, uint32_t off, uint8_t *dst, uint32_t n)
{
    struct card *c = user;
    c->reads++;
    if ((off % 512u) || off > c->size || n > c->size - off || ((uintptr_t)dst & 3u) || c->reads == c->bad) {
        c->refused++;
        return 1;
    }
    memcpy(dst, c->buf + off, (n + 511u) / 512u * 512u);    /* buf is padded to a whole sector */
    return 0;
}

int main(void)
{
    struct qso_rslot slots[64];
    struct seen s;
    uint32_t len = (uint32_t)(sizeof LOG - 1);

    memset(&s, 0, sizeof s);
    int overflow = qso_rslv_feed((const uint8_t *)LOG, len, slots, 64, collect, &s);

    CHECK(!overflow, "a 64-slot table should not overflow on 3 ids");

    /* id 1: a new contact shows (worked before). */
    CHECK(emitted_id(&s, 1) == 1, "id 1 should be emitted once, got %d", emitted_id(&s, 1));

    /* id 2: edited, only the winning revision (rev 1, with NAME=PAT). */
    CHECK(emitted_id(&s, 2) == 1, "id 2 should be emitted once, got %d", emitted_id(&s, 2));
    CHECK(s.calls_w1aw == 1, "the edited contact (W1AW) counts once, got %d", s.calls_w1aw);

    /* id 3: deleted, nothing for it. */
    CHECK(emitted_id(&s, 3) == 0, "a deleted contact must not be emitted");
    CHECK(!s.saw_k5xyz, "the deleted contact's call must not appear");

    /* unnumbered records: both kept. */
    CHECK(emitted_id(&s, 0) == 2, "both unnumbered records kept, got %d", emitted_id(&s, 0));

    /* the torn tail is left out. */
    CHECK(!s.saw_w9trn, "a record with no <EOR> must be left out");

    /* total emitted: id1 + id2(rev1) + 2 unnumbered = 4. */
    CHECK(s.n == 4, "expected 4 records emitted, got %d", s.n);

    /* overflow is reported when the table is too small for the ids. */
    {
        struct qso_rslot tiny[1];
        int ov = qso_rslv_scan((const uint8_t *)LOG, len, tiny, 1);
        CHECK(ov == 1, "a 1-slot table must report overflow on 3 ids");
    }

    /* A field VALUE that contains the bytes "<EOR>" must not end the record.
     * id 5 is logged (rev 0), then deleted (rev 1) by a record whose COMMENT
     * text is "a<EOR>b", with the DEL field AFTER the comment. Walking fields
     * by their declared length skips the value; searching the bytes for
     * "<EOR>" would split the record there, lose the DEL field and wrongly
     * keep id 5. Calls made up. */
    {
        static const char LOG2[] =
            "<CALL:5>K1ABC <QSO_DATE:8>20261225 <BAND:3>20M <MODE:3>FT8 "
            "<APP_SHACKBOX_ID:1>5 <APP_SHACKBOX_REV:1>0 <EOR>\r\n"
            "<APP_SHACKBOX_ID:1>5 <APP_SHACKBOX_REV:1>1 <COMMENT:7>a<EOR>b "
            "<APP_SHACKBOX_DEL:1>Y <EOR>\r\n";
        uint32_t l2 = (uint32_t)(sizeof LOG2 - 1);
        struct qso_rslot sl2[16];
        struct seen s2;
        memset(&s2, 0, sizeof s2);
        qso_rslv_feed((const uint8_t *)LOG2, l2, sl2, 16, collect, &s2);
        CHECK(emitted_id(&s2, 5) == 0,
              "id 5 deleted by a record whose COMMENT holds <EOR> must not be emitted, got %d",
              emitted_id(&s2, 5));
        CHECK(s2.n == 0, "nothing should be emitted (id 5 deleted), got %d", s2.n);
    }

    /* The streaming path (for 50,000 contacts, never the whole log in RAM)
     * must resolve exactly as the buffer path: read the log sector by sector
     * through a small window with a partial-record carry across the reads. */
    {
        /* LOG padded to whole sectors, as a card holds it. */
        static uint8_t card[4096];
        struct card c;
        struct seen ss;
        uint8_t win[1024] __attribute__((aligned(4)));  /* a window far smaller than the log */
        struct qso_rslot sl[64];
        memset(card, 0, sizeof card);
        memcpy(card, LOG, len);
        c.buf = card;
        c.size = len;
        c.reads = c.bad = c.refused = 0;
        memset(&ss, 0, sizeof ss);
        int ov = qso_rslv_scan_stream(&c, card_rd, c.size, win, sizeof win, sl, 64);
        qso_rslv_feed_stream(&c, card_rd, c.size, win, sizeof win, sl, 64, collect, &ss);
        CHECK(!ov, "streaming scan should not overflow a 64-slot table");
        CHECK(c.reads >= 2, "the window is smaller than the log: expected several reads, got %u", c.reads);
        CHECK(emitted_id(&ss, 1) == 1, "stream: id 1 once, got %d", emitted_id(&ss, 1));
        CHECK(emitted_id(&ss, 2) == 1, "stream: id 2 once (winning rev), got %d", emitted_id(&ss, 2));
        CHECK(ss.calls_w1aw == 1, "stream: edited W1AW once, got %d", ss.calls_w1aw);
        CHECK(emitted_id(&ss, 3) == 0, "stream: deleted id 3 not emitted");
        CHECK(!ss.saw_k5xyz, "stream: deleted call must not appear");
        CHECK(emitted_id(&ss, 0) == 2, "stream: both unnumbered kept, got %d", emitted_id(&ss, 0));
        CHECK(!ss.saw_w9trn, "stream: torn tail left out");
        CHECK(ss.n == 4, "stream: 4 records emitted, got %d", ss.n);
    }

    /* Every length of file and of record: 40 numbered contacts whose
     * comments shift every record's place, read through the window as the
     * card gives them, must all come; and a card error must be said. */
    {
        static uint8_t card[16384] __attribute__((aligned(4)));
        static uint8_t win[2048] __attribute__((aligned(4)));
        struct qso_rslot sl[64];
        uint32_t bad = 0, refused = 0, unsaid = 0;
        for (uint32_t extra = 0; extra < 130; extra++) {
            struct card c = { card, 0, 0, 0, 0 };
            struct seen ss;
            memset(card, 0, sizeof card);
            memset(&ss, 0, sizeof ss);
            for (int k = 1; k <= 40; k++) {
                uint32_t pad = (extra * 7u + (uint32_t)k * 13u) % 150u;
                c.size += (uint32_t)snprintf((char *)card + c.size, sizeof card - c.size,
                    "<CALL:5>K1ABC<COMMENT:%u>%0*d<APP_SHACKBOX_ID:%d>%d<APP_SHACKBOX_REV:1>0<EOR>\r\n",
                    pad + 1, (int)pad + 1, 0, k > 9 ? 2 : 1, k);
            }
            int ov = qso_rslv_scan_stream(&c, card_rd, c.size, win, sizeof win, sl, 64);
            uint32_t reads = c.reads;
            ov |= qso_rslv_feed_stream(&c, card_rd, c.size, win, sizeof win, sl, 64, collect, &ss);
            bad += ov != 0 || ss.n != 40;
            refused += c.refused;
            for (uint32_t k = 1; k <= reads; k++) {
                c.reads = 0;
                c.bad = k;
                unsaid += !qso_rslv_scan_stream(&c, card_rd, c.size, win, sizeof win, sl, 64);
            }
        }
        CHECK(!bad && !refused, "stream: %u of 130 files wrong, %u reads the card refuses", bad, refused);
        CHECK(!unsaid, "stream: %u card errors not said", unsaid);
    }

    /* The signature set (count a contact once across files). */
    {
        uint32_t mem[16];
        struct qso_seen set;
        qso_seen_reset(&set, mem, 16);
        CHECK(qso_seen_add(&set, 0x1111) == 1, "a new signature is new");
        CHECK(qso_seen_add(&set, 0x2222) == 1, "a second new signature is new");
        CHECK(qso_seen_add(&set, 0x1111) == 0, "a repeat signature is not new");
        CHECK(qso_seen_add(&set, 0) == 1, "signature 0 (mapped) is new");
        CHECK(qso_seen_add(&set, 0) == 0, "signature 0 repeats");
    }

    /* The public record iterator steps whole records, skipping a torn tail,
     * and qso_rec_id reads the number of each (for the export's id > marker). */
    {
        uint32_t s = 0, e, n = 0, numbered = 0, maxid = 0;
        while ((e = qso_rec_end((const uint8_t *)LOG, len, s)) != 0) {
            uint32_t id, rev;
            int del;
            n++;
            if (qso_rec_id((const uint8_t *)LOG + s, e - s, &id, &rev, &del)) {
                numbered++;
                if (id > maxid)
                    maxid = id;
            }
            s = e;
        }
        CHECK(n == 7, "qso_rec_end should step the 7 whole records, got %u", n);
        CHECK(numbered == 5, "5 of the records are numbered (ids 1,2,2,3,3), got %u", numbered);
        CHECK(maxid == 3, "the highest id is 3, got %u", maxid);
    }

    /* The same a window at a time (app/needed_card.c, one window a poll):
     * the pass of the edited and deleted only, whose table stays small, then
     * the emitting one; and a start in the middle, on a record of the tail. */
    {
        static uint8_t card[8192];
        struct card c = { card, 0, 0, 0, 0 };
        uint8_t win[1024] __attribute__((aligned(4)));
        struct qso_rslot sl[2];         /* ids 2 and 3: the edited and the deleted one, no other */
        struct qso_rstream t;
        struct seen ss;
        uint32_t second, first;
        int r, steps = 0;

        len = 0;                        /* 20 more without a number before it, for a few windows */
        for (int k = 0; k < 20; k++)
            len += (uint32_t)snprintf((char *)card + len, 200,
                "<CALL:5>N0ONE <QSO_DATE:8>20261225 <TIME_ON:6>1200%02d <BAND:3>80M <MODE:3>SSB <EOR>\r\n", k);
        first = len;
        memcpy(card + len, LOG, sizeof LOG - 1);
        c.size = len += (uint32_t)(sizeof LOG - 1);
        memset(sl, 0, sizeof sl);
        memset(&ss, 0, sizeof ss);
        qso_rslv_start(&t, 0);
        while ((r = qso_rslv_step(&t, &c, card_rd, len, win, sizeof win, sl, 2, QSO_R_REVISED, 0, 0)) == 1)
            steps++;
        CHECK(r == 0 && steps >= 1, "the first pass ends well in steps, got %d after %d", r, steps);
        CHECK(!(t.flag & QSO_R_FULL), "two slots hold the two revised ids");
        CHECK(c.reads <= (uint32_t)steps + 1, "one read a step, got %u in %d", c.reads, steps);
        qso_rslv_start(&t, 0);
        while ((r = qso_rslv_step(&t, &c, card_rd, len, win, sizeof win, sl, 2, QSO_R_EMIT, collect, &ss)) == 1)
            ;
        CHECK(r == 0 && ss.n == 24 && ss.calls_w1aw == 1 && !ss.saw_k5xyz && !ss.saw_w9trn,
              "steps: the same 4 and 20 records as whole, got %d (%d)", ss.n, r);
        CHECK(qso_rslv_end(&t) == (uint32_t)(first + (strstr(LOG, "<CALL:5>W9TRN") - LOG)),
              "it ends before the torn tail, got %u", qso_rslv_end(&t));

        second = qso_rec_end(card, len, first);
        memset(&ss, 0, sizeof ss);
        qso_rslv_start(&t, second);
        while ((r = qso_rslv_step(&t, &c, card_rd, len, win, sizeof win, 0, 0, QSO_R_ALL, collect, &ss)) == 1)
            ;
        CHECK(r == 0 && ss.n == 6 && emitted_id(&ss, 1) == 0, "from its second record: 6 of 7, got %d", ss.n);
        c.reads = 0;
        c.bad = 1;
        qso_rslv_start(&t, 0);
        CHECK(qso_rslv_step(&t, &c, card_rd, len, win, sizeof win, 0, 0, QSO_R_ALL, collect, &ss) == -1,
              "a card error is told from the end");
    }

    if (fails) {
        printf("test_qso_resolve: %d checks failed\n", fails);
        return 1;
    }
    printf("test_qso_resolve: all checks passed\n");
    return 0;
}
