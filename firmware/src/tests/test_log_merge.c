/* Resolving the one logbook's revisions for a counting reader
 * (app/log_merge.c, docs/LOGGING_DESIGN.md C1): the highest revision of a
 * contact wins, a winning deletion means it does not count, and a copy in
 * another file counts once. Made-up ids only; no card, FFI or radio. */
#include <stdio.h>
#include "host.h"
#include "../app/log_merge.h"

/* a record as a reader would pull it: id, rev, deleted */
struct rec {
    uint32_t id;
    uint32_t rev;
    int del;
};

/* run both passes over @recs and count the kept ones; also note which ids
 * were kept into @kept (one bit per index) */
static uint32_t run(struct log_merge *m, const struct rec *recs, int n, unsigned *kept_mask)
{
    uint32_t kept = 0;
    if (kept_mask)
        *kept_mask = 0;
    for (int i = 0; i < n; i++)
        lm_note(m, recs[i].id, recs[i].rev, recs[i].del);
    for (int i = 0; i < n; i++)
        if (lm_keep(m, recs[i].id, recs[i].rev, recs[i].del)) {
            kept++;
            if (kept_mask && i < 32)
                *kept_mask |= 1u << i;
        }
    return kept;
}

int main(void)
{
    static uint8_t mem[4096];
    struct log_merge m;

    /* cap: a 12-byte entry each */
    CHECK(lm_cap(0) == 0);
    CHECK(lm_cap(12) == 1);
    CHECK(lm_cap(4096) == 4096u / LM_ENTRY);

    /* one plain contact counts */
    {
        struct rec r[] = { { 1, 0, 0 } };
        lm_reset(&m, mem, sizeof mem);
        CHECK(run(&m, r, 1, 0) == 1);
        CHECK(!lm_overflow(&m));
        CHECK(lm_ids(&m) == 1);
        CHECK(lm_seen(&m, 1));
        CHECK(!lm_seen(&m, 2));
    }

    /* an edit: id 1 at rev 0 then rev 1 -> counts once, at the later rev */
    {
        struct rec r[] = { { 1, 0, 0 }, { 1, 1, 0 } };
        unsigned mask;
        lm_reset(&m, mem, sizeof mem);
        CHECK(run(&m, r, 2, &mask) == 1);
        CHECK(mask == 0x2);              /* the rev-1 line (index 1) is the one kept */
    }

    /* order does not matter: the higher rev wins even when it comes first */
    {
        struct rec r[] = { { 1, 2, 0 }, { 1, 1, 0 }, { 1, 0, 0 } };
        unsigned mask;
        lm_reset(&m, mem, sizeof mem);
        CHECK(run(&m, r, 3, &mask) == 1);
        CHECK(mask == 0x1);              /* the rev-2 line (index 0) */
    }

    /* a delete at the winning rev: the contact does not count */
    {
        struct rec r[] = { { 1, 0, 0 }, { 1, 1, 1 } };   /* rev 1 is a deletion */
        lm_reset(&m, mem, sizeof mem);
        CHECK(run(&m, r, 2, 0) == 0);
    }
    /* a delete, then a later revive (rev 2, not deleted): it counts again */
    {
        struct rec r[] = { { 1, 0, 0 }, { 1, 1, 1 }, { 1, 2, 0 } };
        unsigned mask;
        lm_reset(&m, mem, sizeof mem);
        CHECK(run(&m, r, 3, &mask) == 1);
        CHECK(mask == 0x4);              /* the rev-2 line */
    }
    /* a delete at the SAME rev as an edit wins (stays deleted) */
    {
        struct rec r[] = { { 1, 1, 0 }, { 1, 1, 1 } };
        lm_reset(&m, mem, sizeof mem);
        CHECK(run(&m, r, 2, 0) == 0);
        /* and the other order */
        struct rec r2[] = { { 1, 1, 1 }, { 1, 1, 0 } };
        lm_reset(&m, mem, sizeof mem);
        CHECK(run(&m, r2, 2, 0) == 0);
    }

    /* a copy in a second file counts once (same id and winning rev twice) */
    {
        struct rec r[] = { { 5, 0, 0 }, { 5, 0, 0 } };
        unsigned mask;
        lm_reset(&m, mem, sizeof mem);
        CHECK(run(&m, r, 2, &mask) == 1);
        CHECK(mask == 0x1);              /* only the first */
    }

    /* unnumbered records: each counts, but a deletion among them does not */
    {
        struct rec r[] = { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 7, 1 } };
        lm_reset(&m, mem, sizeof mem);
        CHECK(run(&m, r, 3, 0) == 2);    /* the two non-deletions; the id-0 is never tracked */
        CHECK(lm_ids(&m) == 0);
    }

    /* several distinct ids */
    {
        struct rec r[] = { { 1, 0, 0 }, { 2, 0, 0 }, { 3, 1, 0 }, { 3, 0, 0 }, { 2, 1, 1 } };
        /* id 1 counts, id 2 deleted at rev1, id 3 counts at rev1 */
        lm_reset(&m, mem, sizeof mem);
        CHECK(run(&m, r, 5, 0) == 2);
        CHECK(lm_ids(&m) == 3);
    }

    /* overflow: more ids than the buffer holds -> flagged, counts are low,
     * and an id that did not fit is not kept */
    {
        static uint8_t small[LM_ENTRY * 2];   /* room for 2 ids */
        struct rec r[] = { { 1, 0, 0 }, { 2, 0, 0 }, { 3, 0, 0 } };
        uint32_t kept;
        lm_reset(&m, small, sizeof small);
        CHECK(lm_cap(sizeof small) == 2);
        kept = run(&m, r, 3, 0);
        CHECK(lm_overflow(&m));
        CHECK(lm_ids(&m) == 2);
        CHECK(kept == 2);               /* only the two that fit */
        CHECK(!lm_seen(&m, 3));
    }

    /* a reader dedups across files with lm_seen: id known from file A is
     * skipped in file B even for an unnumbered-free reader */
    {
        struct rec a[] = { { 10, 0, 0 } };
        lm_reset(&m, mem, sizeof mem);
        for (int i = 0; i < 1; i++)
            lm_note(&m, a[i].id, a[i].rev, a[i].del);
        CHECK(lm_seen(&m, 10));
        CHECK(!lm_seen(&m, 11));
    }

    return check_done("test_log_merge");
}
