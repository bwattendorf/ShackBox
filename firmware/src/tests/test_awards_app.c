/* AWARDS.BIN's engine (apps/awards/awards_work.c) over shackbox-modes' PC
 * build: a set of made-up ADIF contacts streamed through, the DXCC, WAS,
 * VUCC and POTA/SOTA counts by slot, the "still needed" lists, a prefix
 * table (cty.csv) resolving a call with no DXCC field, and the ADIF export
 * of the contacts above a marker (whole records, resumable). The log is
 * only read here; nothing is written and nothing can transmit.
 *
 * Needs the library (SBX_MODES_HOST_LIB); without it the test says so and
 * does not run (as test_cwskim and test_weak_app do). */
#include <stdio.h>
#include <string.h>

#include "awards_work.h"
#include "host.h"

#ifndef AWARDS_NO_LIB

/* ---- a tiny ADIF record builder (made-up calls only: K1ABC and the like) */

static char *fld(char *p, const char *tag, const char *val)
{
    p += sprintf(p, "<%s:%u>%s", tag, (unsigned)strlen(val), val);
    return p;
}

static char *eor(char *p)
{
    return p + sprintf(p, "<EOR>\n");
}

/* the work memory the tracker needs, and a spare index for the table */
static char work[65536];
static char index_mem[131072];

int main(void)
{
    static char adif[16384];
    char out[8192];
    char *p;
    uint32_t counted = 0, skipped = 0, overflow = 0;
    uint32_t through = 0, remaining = 0, bytes = 0;
    int err = 0, recs;
    char name[32];

    /* too little memory is refused; the right size is taken */
    CHECK(aw_core_work_size() <= sizeof work);
    CHECK_EQ(aw_core_reset(work, aw_core_work_size() - 1), -1);
    CHECK_EQ(aw_core_reset(0, aw_core_work_size()), -1);
    CHECK_EQ(aw_core_reset(work, aw_core_work_size()), 0);

    /* five numbered contacts, each worked once; #1 confirmed by a card */
    p = adif;
    p += sprintf(p, "ShackBox test log\n<ADIF_VER:5>3.1.8<EOH>\n");
    p = fld(p, "APP_SHACKBOX_ID", "1");
    p = fld(p, "CALL", "K1ABC");
    p = fld(p, "QSO_DATE", "20261220");
    p = fld(p, "TIME_ON", "140000");
    p = fld(p, "BAND", "20M");
    p = fld(p, "MODE", "CW");
    p = fld(p, "DXCC", "291");
    p = fld(p, "STATE", "RI");
    p = fld(p, "GRIDSQUARE", "FN41");
    p = fld(p, "QSL_RCVD", "Y");
    p = eor(p);
    p = fld(p, "APP_SHACKBOX_ID", "2");
    p = fld(p, "CALL", "K2DEF");
    p = fld(p, "QSO_DATE", "20261220");
    p = fld(p, "TIME_ON", "141000");
    p = fld(p, "BAND", "40M");
    p = fld(p, "MODE", "SSB");
    p = fld(p, "DXCC", "1");            /* Canada */
    p = eor(p);
    p = fld(p, "APP_SHACKBOX_ID", "3");
    p = fld(p, "CALL", "K3GHI");
    p = fld(p, "QSO_DATE", "20261220");
    p = fld(p, "TIME_ON", "142000");
    p = fld(p, "BAND", "20M");
    p = fld(p, "MODE", "FT8");
    p = fld(p, "DXCC", "339");          /* Japan */
    p = eor(p);
    p = fld(p, "APP_SHACKBOX_ID", "4");
    p = fld(p, "CALL", "K4JKL");
    p = fld(p, "QSO_DATE", "20261220");
    p = fld(p, "TIME_ON", "143000");
    p = fld(p, "BAND", "2M");
    p = fld(p, "MODE", "FM");
    p = fld(p, "DXCC", "291");
    p = fld(p, "STATE", "MA");
    p = fld(p, "GRIDSQUARE", "FN42");
    p = eor(p);
    p = fld(p, "APP_SHACKBOX_ID", "5");
    p = fld(p, "CALL", "K5MNO");
    p = fld(p, "QSO_DATE", "20261220");
    p = fld(p, "TIME_ON", "144000");
    p = fld(p, "BAND", "20M");
    p = fld(p, "MODE", "CW");
    p = fld(p, "DXCC", "291");
    p = fld(p, "STATE", "CT");
    p = fld(p, "POTA_REF", "K-0001");   /* a park hunted */
    p = eor(p);
    /* a relayed contact with no log number: counts for nothing, and is
     * never exported */
    p = fld(p, "CALL", "K6PQR");
    p = fld(p, "BAND", "20M");
    p = fld(p, "MODE", "FM");
    p = fld(p, "DXCC", "291");
    p = fld(p, "PROP_MODE", "RPT");
    p = eor(p);

    aw_core_set_log((const uint8_t *)adif, (uint32_t)(p - adif));
    CHECK_EQ(aw_core_feed((const uint8_t *)adif, (uint32_t)(p - adif)), 6u);

    aw_core_totals(&counted, &skipped, &overflow);
    CHECK_EQ(counted, 5u);              /* the relayed one did not count */
    CHECK_EQ(skipped, 1u);
    CHECK_EQ(overflow, 0u);

    /* DXCC: three current entities (291, 1, 339); one confirmed (#1) */
    CHECK_EQ(aw_core_dxcc_count(SBX_SLOT_MIXED, 0, 0), 3u);
    CHECK_EQ(aw_core_dxcc_count(SBX_SLOT_MIXED, 1, 0), 1u);
    CHECK_EQ(aw_core_dxcc_count(SBX_SLOT_MIXED, 0, 1), 0u);   /* none deleted */
    CHECK_EQ(aw_core_dxcc_count(SBX_SLOT_CW, 0, 0), 1u);      /* 291 on CW */
    CHECK_EQ(aw_core_dxcc_count(SBX_SLOT_PHONE, 0, 0), 2u);   /* 1 (SSB) and 291 (FM) are phone */
    CHECK_EQ(aw_core_dxcc_count(SBX_SLOT_DATA, 0, 0), 1u);    /* 339 on data (FT8) */
    CHECK_EQ(aw_core_goal(SBX_AWARD_DXCC, SBX_SLOT_MIXED), 100u);

    /* WAS: RI, MA, CT */
    CHECK_EQ(aw_core_count(SBX_AWARD_WAS, SBX_SLOT_MIXED, 0), 3u);
    CHECK_EQ(aw_core_count(SBX_AWARD_WAS, SBX_SLOT_MIXED, 1), 1u);   /* only RI confirmed */
    CHECK_EQ(aw_core_goal(SBX_AWARD_WAS, SBX_SLOT_MIXED), 50u);

    /* VUCC: one 2 m grid */
    {
        uint32_t s, grids = 0;
        for (s = 4; s < sbx_awards_slots(); s++)
            grids += aw_core_count(SBX_AWARD_VUCC, s, 0);
        CHECK_EQ(grids, 1u);
    }

    /* POTA hunter: one park */
    CHECK_EQ(aw_core_count(SBX_AWARD_POTA_HUNTER, SBX_SLOT_MIXED, 0), 1u);

    /* "still needed" for WAS: 47 states (50 - 3) in the mixed slot */
    {
        int i, n = 0;
        while (aw_core_needed(SBX_AWARD_WAS, SBX_SLOT_MIXED, 0, (uint32_t)n, name, sizeof name) &&
               n < 100)
            n++;
        CHECK_EQ(n, 47);
        /* a DXCC needed name is a real entity name, not empty */
        i = aw_core_needed(SBX_AWARD_DXCC, SBX_SLOT_MIXED, 0, 0, name, sizeof name);
        CHECK(i == 1 && name[0]);
    }

    /* ---- the ADIF export of the contacts above a marker ---- */

    CHECK_EQ(aw_core_to_export(0, (uint8_t *)out, sizeof out), 5u);
    CHECK_EQ(aw_core_to_export(2, (uint8_t *)out, sizeof out), 3u);
    CHECK_EQ(aw_core_to_export(5, (uint8_t *)out, sizeof out), 0u);

    recs = aw_core_export(0, (uint8_t *)out, sizeof out, &through, &remaining, &bytes, &err);
    CHECK_EQ(recs, 5);
    CHECK_EQ(through, 5u);
    CHECK_EQ(remaining, 0u);
    CHECK(bytes > 0 && bytes <= sizeof out);
    CHECK(strstr(out, "K1ABC") && strstr(out, "K5MNO"));

    recs = aw_core_export(2, (uint8_t *)out, sizeof out, &through, &remaining, &bytes, &err);
    CHECK_EQ(recs, 3);                  /* ids 3, 4, 5 */
    CHECK_EQ(through, 5u);
    CHECK(!strstr(out, "K1ABC"));       /* below the marker: left out */
    CHECK(strstr(out, "K3GHI"));

    recs = aw_core_export(5, (uint8_t *)out, sizeof out, &through, &remaining, &bytes, &err);
    CHECK_EQ(recs, 0);
    CHECK_EQ(through, 5u);

    /* chunking: a small buffer drains the log in pieces, 5 records in all */
    {
        uint32_t since = 0, total = 0;
        int guard = 0;
        do {
            recs = aw_core_export(since, (uint8_t *)out, 256, &through, &remaining, &bytes, &err);
            CHECK(recs >= 1);           /* always at least one record fits */
            total += (uint32_t)recs;
            since = through;
        } while (remaining && ++guard < 20);
        CHECK_EQ(total, 5u);
        CHECK_EQ(since, 5u);
    }

    /* ---- POTA and SOTA activations (10 and 4), and SOTA chaser ---- */

    CHECK_EQ(aw_core_reset(work, aw_core_work_size()), 0);
    aw_core_set_log(0, 0);
    p = adif;
    for (int i = 0; i < 10; i++) {      /* 10 different stations at one park, one day */
        char call[8];
        sprintf(call, "W%dAAA", i);
        p = fld(p, "CALL", call);
        p = fld(p, "QSO_DATE", "20261221");
        p = fld(p, "TIME_ON", "150000");
        p = fld(p, "BAND", "20M");
        p = fld(p, "MODE", "CW");
        p = fld(p, "MY_POTA_REF", "K-0002");
        p = eor(p);
    }
    for (int i = 0; i < 4; i++) {       /* 4 different stations at one summit */
        char call[8];
        sprintf(call, "N%dBBB", i);
        p = fld(p, "CALL", call);
        p = fld(p, "QSO_DATE", "20261221");
        p = fld(p, "TIME_ON", "160000");
        p = fld(p, "BAND", "40M");
        p = fld(p, "MODE", "SSB");
        p = fld(p, "MY_SOTA_REF", "W1/AM-001");
        p = eor(p);
    }
    p = fld(p, "CALL", "G0ABC");        /* a summit chased */
    p = fld(p, "BAND", "20M");
    p = fld(p, "MODE", "SSB");
    p = fld(p, "SOTA_REF", "G/SP-001");
    p = eor(p);
    CHECK_EQ(aw_core_feed((const uint8_t *)adif, (uint32_t)(p - adif)), 15u);
    CHECK_EQ(aw_core_count(SBX_AWARD_POTA_ACTIVATOR, SBX_SLOT_MIXED, 0), 1u);   /* one valid */
    CHECK_EQ(aw_core_count(SBX_AWARD_SOTA_ACTIVATOR, SBX_SLOT_MIXED, 0), 1u);
    CHECK_EQ(aw_core_count(SBX_AWARD_SOTA_CHASER, SBX_SLOT_MIXED, 0), 1u);

    /* ---- the prefix table resolves a call that carries no DXCC field ---- */

    CHECK_EQ(aw_core_reset(work, aw_core_work_size()), 0);
    {
        static const char cty[] =
            "K,United States,291,NA,5,8,37.5,91.7,5.0,AA K N W;\n"
            "VE,Canada,1,NA,5,9,44.3,78.7,5.0,VA VE VO VY;\n"
            "JA,Japan,339,AS,25,45,35.6,-139.7,-9.0,JA JE JF JG JH JI JJ JK JL JM JN JO JP JQ JR JS;\n";
        uint32_t line = 0, sz;
        int kind = 0, ents;
        sz = aw_core_table_size((const uint8_t *)cty, sizeof cty - 1, 0);
        CHECK(sz > 0 && sz <= sizeof index_mem);
        ents = aw_core_table_load((const uint8_t *)cty, sizeof cty - 1, 0, index_mem, sz, &line,
                                  &kind);
        CHECK(ents >= 3);
        CHECK(aw_core_have_table());
    }
    p = adif;
    p = fld(p, "CALL", "VE3XYZ");       /* no DXCC field: the table says Canada (1) */
    p = fld(p, "BAND", "20M");
    p = fld(p, "MODE", "CW");
    p = eor(p);
    CHECK_EQ(aw_core_feed((const uint8_t *)adif, (uint32_t)(p - adif)), 1u);
    CHECK_EQ(aw_core_dxcc_count(SBX_SLOT_MIXED, 0, 0), 0u);     /* undated: DXCC counts from 15 November 1945 */
    p = adif;
    p = fld(p, "CALL", "VE3XYZ");
    p = fld(p, "QSO_DATE", "20260102");
    p = fld(p, "TIME_ON", "0304");
    p = fld(p, "BAND", "20M");
    p = fld(p, "MODE", "CW");
    p = eor(p);
    CHECK_EQ(aw_core_feed((const uint8_t *)adif, (uint32_t)(p - adif)), 1u);
    CHECK_EQ(aw_core_dxcc_count(SBX_SLOT_MIXED, 0, 0), 1u);

    /* ---- count a contact once across files (aw_core_feed_once) ---- */
    /* The same contact in the one logbook AND in an old file (APPLOG, a POTA
     * day file, the emergency log) must count once. The dupe key is (call,
     * band, mode group, UTC day), so an edited time or a second band is a
     * different contact. Made-up calls only. */
    {
        char book[512], old[512];
        uint32_t seen_mem[256];

        /* one BOOK contact (ShackBox's files always carry FREQ, so the band
         * key is the frequency's band) */
        p = book;
        p = fld(p, "APP_SHACKBOX_ID", "1");
        p = fld(p, "APP_SHACKBOX_REV", "0");
        p = fld(p, "CALL", "K1ABC");
        p = fld(p, "QSO_DATE", "20261225");
        p = fld(p, "TIME_ON", "140000");
        p = fld(p, "FREQ", "14.074000");
        p = fld(p, "MODE", "FT8");
        p = eor(p);
        uint32_t book_len = (uint32_t)(p - book);

        /* the SAME contact as an old file holds it (no id, a different exact
         * time, same band): the band key still matches, so it is a dup */
        p = old;
        p = fld(p, "CALL", "K1ABC");
        p = fld(p, "QSO_DATE", "20261225");
        p = fld(p, "TIME_ON", "140132");
        p = fld(p, "FREQ", "14.074500");
        p = fld(p, "MODE", "FT8");
        p = eor(p);
        /* plus a genuinely different contact (another band) that must count */
        p = fld(p, "CALL", "K1ABC");
        p = fld(p, "QSO_DATE", "20261225");
        p = fld(p, "FREQ", "7.074000");
        p = fld(p, "MODE", "FT8");
        p = eor(p);
        uint32_t old_len = (uint32_t)(p - old);

        /* BOOK fed first seeds the set; the old file's duplicate is skipped,
         * its new-band contact is kept. Same for a POTA day and the
         * emergency log: the three "old" sources share one set. */
        CHECK_EQ(aw_core_reset(work, aw_core_work_size()), 0);
        aw_core_dedup_reset(seen_mem, 256);
        CHECK_EQ(aw_core_feed_once((const uint8_t *)book, book_len), 1u);   /* BOOK */
        CHECK_EQ(aw_core_feed_once((const uint8_t *)old, old_len), 1u);     /* APPLOG: dup skipped, 1 new */
        CHECK_EQ(aw_core_feed_once((const uint8_t *)old, old_len), 0u);     /* POTA day: both already seen */
        CHECK_EQ(aw_core_feed_once((const uint8_t *)old, old_len), 0u);     /* emergency: both already seen */
        aw_core_totals(&counted, &skipped, &overflow);
        CHECK_EQ(counted, 2u);          /* the 20M contact once, the 40M one once */

        /* with deduping off (words 0), the same feeds count every record */
        CHECK_EQ(aw_core_reset(work, aw_core_work_size()), 0);
        aw_core_dedup_reset(0, 0);
        aw_core_feed_once((const uint8_t *)book, book_len);
        aw_core_feed_once((const uint8_t *)old, old_len);
        aw_core_totals(&counted, &skipped, &overflow);
        CHECK_EQ(counted, 3u);          /* 1 (BOOK) + 2 (old), nothing deduped */
    }

    return check_done("test_awards_app");
}

#else /* no library */

int main(void)
{
    printf("test_awards_app: not run: no shackbox-modes PC build (SBX_MODES_HOST_LIB)\n");
    return check_done("test_awards_app");
}

#endif
