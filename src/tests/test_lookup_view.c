/* app/lookup_view.c (the LOOKUP popup's lines) on shackbox-modes' card
 * cache of call lookups: its PC build when it is there (src/Makefile,
 * LOOKUP_HOST_LIB), the simulator's stand-in otherwise (LOOKUP_FAKE_LIB).
 * The file is made with sbx_lookup_cache_pack, as a fetcher would write
 * it. A heard call is keyed in upper case; a hashed call or no call finds
 * nothing; each service's record on two lines, QRZ first; the age and
 * "stale" past the service's freshness; no clock, no age; a damaged slot
 * or a file past LOOKUP_FILE_MAX is not read; aprs.fi's record asks for
 * its credit. Nothing here opens a connection or names a credential. */
#include "host.h"
#include "../app/lookup_view.c"

#define DAY 86400u
#define NOW 1797000000u                 /* 2026-12-12, near enough */

static uint8_t file[LOOKUP_FILE_MAX + 4 * SBX_LOOKUP_CACHE_LEN];
static char lines[LOOKUP_LINES][LOOKUP_LINE_MAX];

/* slot @i: a made-up record of @call from @service, fetched @age s ago */
static void put(int i, int service, const char *call, uint32_t age)
{
    struct sbx_lookup_rec r;

    memset(&r, 0, sizeof r);
    r.source = service;
    r.fetched = NOW - age;
    strcpy(r.call, call);
    if (service != SBX_LOOKUP_APRSFI) {
        strcpy(r.name, "Test Station");
        strcpy(r.qth, "Sampletown");
        strcpy(r.state, "CT");
        strcpy(r.country, "United States");
        strcpy(r.grid, "FN31pr");
        r.dxcc = 291;
        r.cq = 5;
        r.itu = 8;
    } else {
        strcpy(r.grid, "FN31");
    }
    if (service == SBX_LOOKUP_RADIOID)
        r.dmr_id = 3100001;
    CHECK_EQ(sbx_lookup_cache_pack(&r, file + i * SBX_LOOKUP_CACHE_LEN, SBX_LOOKUP_CACHE_LEN),
             SBX_LOOKUP_CACHE_LEN);
}

static void test_call(void)
{
    char k[LOOKUP_CALL_MAX + 1];

    CHECK_EQ(lookup_view_call("k1abc", k), 0);
    CHECK_STR(k, "K1ABC");
    CHECK_EQ(lookup_view_call(" W9XYZ ", k), 0);
    CHECK_STR(k, "W9XYZ");
    CHECK_EQ(lookup_view_call("<...>", k), -1);         /* a hashed call: no key */
    CHECK_STR(k, "");
    CHECK_EQ(lookup_view_call("", k), -1);
    CHECK_EQ(lookup_view_call(0, k), -1);
    CHECK_EQ(lookup_view_call("VE3ABC/P", k), 0);
    CHECK_STR(k, "VE3ABC/P");
    CHECK_EQ(lookup_view_call("ABCDEFGHIJKLM", k), -1); /* longer than any cached call */
    CHECK_EQ(lookup_view_call("ABCDEFGHIJKL", k), 0);
}

static void test_age(void)
{
    char t[16];

    lookup_view_age(59, t, sizeof t);
    CHECK_STR(t, "0 min");
    lookup_view_age(45 * 60, t, sizeof t);
    CHECK_STR(t, "45 min");
    lookup_view_age(5 * 3600 + 59, t, sizeof t);
    CHECK_STR(t, "5 h");
    lookup_view_age(3 * DAY, t, sizeof t);
    CHECK_STR(t, "3 days");
}

static void test_lines(void)
{
    int aprs = -1;

    memset(file, 0, sizeof file);
    put(0, SBX_LOOKUP_HAMQTH, "K1ABC", 40 * DAY);      /* past its 30 days */
    put(1, SBX_LOOKUP_QRZ, "K1ABC", 3 * DAY);
    put(2, SBX_LOOKUP_QRZ, "W9XYZ", DAY);
    put(3, SBX_LOOKUP_APRSFI, "K1ABC", 600);

    CHECK_EQ(lookup_view_lines(file, 4 * SBX_LOOKUP_CACHE_LEN, "k1abc", NOW, lines, &aprs), 3);
    CHECK_STR(lines[0], "QRZ  Test Station, Sampletown, CT, United States");
    CHECK_STR(lines[1], "   FN31pr  DXCC 291  CQ 5  ITU 8  3 days old");
    CHECK_STR(lines[2], "HamQTH  Test Station, Sampletown, CT, United States");
    CHECK_STR(lines[3], "   FN31pr  DXCC 291  CQ 5  ITU 8  40 days old (stale)");
    CHECK_STR(lines[4], "aprs.fi  K1ABC");
    CHECK_STR(lines[5], "   FN31  10 min old");
    CHECK_STR(lines[6], "");
    CHECK_EQ(aprs, 1);

    /* no clock: no age */
    CHECK_EQ(lookup_view_lines(file, 4 * SBX_LOOKUP_CACHE_LEN, "W9XYZ", 0, lines, &aprs), 1);
    CHECK_STR(lines[1], "   FN31pr  DXCC 291  CQ 5  ITU 8  ");
    CHECK_EQ(aprs, 0);

    /* not cached, a hashed call, no file: nothing, every line empty */
    CHECK_EQ(lookup_view_lines(file, 4 * SBX_LOOKUP_CACHE_LEN, "DL1ABC", NOW, lines, &aprs), 0);
    CHECK_STR(lines[0], "");
    CHECK_EQ(lookup_view_lines(file, 4 * SBX_LOOKUP_CACHE_LEN, "<...>", NOW, lines, &aprs), 0);
    CHECK_EQ(lookup_view_lines(0, 0, "K1ABC", NOW, lines, &aprs), 0);

    /* RadioID's: the DMR ID */
    put(4, SBX_LOOKUP_RADIOID, "K1ABC", DAY);
    CHECK_EQ(lookup_view_lines(file, 5 * SBX_LOOKUP_CACHE_LEN, "K1ABC", NOW, lines, 0), 4);
    CHECK_STR(lines[4], "RadioID  Test Station, Sampletown, CT, United States  DMR 3100001");

    /* a damaged slot: not read (QRZ's K1ABC gone, HamQTH's still there) */
    file[1 * SBX_LOOKUP_CACHE_LEN + 20] ^= 0x01;
    file[1 * SBX_LOOKUP_CACHE_LEN + 0] ^= 0x01;
    CHECK_EQ(lookup_view_lines(file, 5 * SBX_LOOKUP_CACHE_LEN, "K1ABC", NOW, lines, 0), 3);
    CHECK(!strncmp(lines[0], "HamQTH", 6));

    /* only LOOKUP_FILE_MAX bytes are read: a record past them is not */
    memset(file, 0, sizeof file);
    put(LOOKUP_SLOTS, SBX_LOOKUP_QRZ, "K1ABC", DAY);
    CHECK_EQ(lookup_view_lines(file, sizeof file, "K1ABC", NOW, lines, 0), 0);
    put(LOOKUP_SLOTS - 1, SBX_LOOKUP_QRZ, "K1ABC", DAY);
    CHECK_EQ(lookup_view_lines(file, sizeof file, "K1ABC", NOW, lines, 0), 1);
}

/* the longest fields fit: lines cut, never past LOOKUP_LINE_MAX */
static void test_long(void)
{
    struct sbx_lookup_rec r;

    memset(&r, 0, sizeof r);
    memset(file, 0, sizeof file);
    r.source = SBX_LOOKUP_QRZ;
    r.fetched = NOW;
    memset(r.call, 'K', 12);
    memset(r.name, 'N', 40);
    memset(r.qth, 'Q', 32);
    memset(r.state, 'S', 16);
    memset(r.country, 'C', 32);
    memset(r.grid, 'A', 8);
    r.dxcc = 999;
    r.cq = 40;
    r.itu = 90;
    CHECK_EQ(sbx_lookup_cache_pack(&r, file, SBX_LOOKUP_CACHE_LEN), SBX_LOOKUP_CACHE_LEN);
    CHECK_EQ(lookup_view_lines(file, SBX_LOOKUP_CACHE_LEN, "KKKKKKKKKKKK", NOW, lines, 0), 1);
    CHECK_EQ(strlen(lines[0]), LOOKUP_LINE_MAX - 1);
    CHECK(strlen(lines[1]) < LOOKUP_LINE_MAX);
}

int main(void)
{
    test_call();
    test_age();
    test_lines();
    test_long();
    return check_done("test_lookup_view");
}
