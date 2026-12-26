/* Host test of the whole-radio logbook C interface (shackbox_logj.h). */
#include "shackbox_logj.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CHECK(c, msg)                                                          \
    do {                                                                       \
        if (!(c)) {                                                            \
            printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);             \
            fails++;                                                           \
        }                                                                      \
    } while (0)

static struct sbx_logj_entry blank(void) {
    struct sbx_logj_entry e;
    memset(&e, 0, sizeof e);
    e.tsrc = 'M';
    return e;
}

/* The read callback collects what it gets. */
struct got {
    int n;
    char last_call[16];
    uint32_t last_id;
    uint32_t last_date;
    char last_park[16];
    uint8_t last_conf;
    char last_mode[16];
};

static void on_rec(const struct sbx_logj_entry *e, void *user) {
    struct got *g = (struct got *)user;
    g->n++;
    snprintf(g->last_call, sizeof g->last_call, "%s", e->call ? e->call : "");
    snprintf(g->last_park, sizeof g->last_park, "%s", e->their_park ? e->their_park : "");
    snprintf(g->last_mode, sizeof g->last_mode, "%s", e->mode ? e->mode : "");
    g->last_id = e->id;
    g->last_date = e->date;
    g->last_conf = e->conf;
}

int main(void) {
    /* CRC-32 known vector. */
    CHECK(sbx_logj_crc32((const uint8_t *)"123456789", 9) == 0xCBF43926u, "crc32");

    /* Mode class and LoTW mode. */
    CHECK(sbx_logj_mode_class("CW", "") == 0, "class cw");
    CHECK(sbx_logj_mode_class("DIGITALVOICE", "DMR") == 1, "class phone");
    CHECK(sbx_logj_mode_class("SSTV", "") == 2, "class image");
    CHECK(sbx_logj_mode_class("FT8", "") == 3, "class data");
    char lm[16];
    int n = sbx_logj_lotw_mode("MFSK", "FT4", (uint8_t *)lm, sizeof lm);
    CHECK(n == 3 && strcmp(lm, "FT4") == 0, "lotw FT4");
    CHECK(sbx_logj_lotw_mode("FOO", "", (uint8_t *)lm, sizeof lm) == -1, "lotw unknown");
    CHECK(sbx_logj_lotw_prop("RPT") == 2, "prop exclude");
    CHECK(sbx_logj_lotw_prop("LOS") == 1, "prop drop");
    CHECK(sbx_logj_lotw_prop("TR") == 0, "prop keep");
    CHECK(sbx_logj_lotw_sat_ok("SAT", "AO-91") == 1, "sat ok");
    CHECK(sbx_logj_lotw_sat_ok("SAT", "") == 0, "sat no name");

    /* Write a contact, read it back. */
    struct sbx_logj_entry e = blank();
    e.call = "K1ABC";
    e.date = 20261225;
    e.time = 183000;
    e.freq_hz = 14074000;
    e.mode = "FT8";
    e.rst_sent = "-08";
    e.rst_rcvd = "-12";
    e.grid = "FN42";
    e.their_park = "US-1234";
    e.station_callsign = "K1XYZ";
    e.id = 7;
    e.rev = 0;
    e.tsrc = 'G';
    e.conf = 1; /* card */

    uint8_t line[512];
    int w = sbx_logj_write(&e, line, sizeof line);
    CHECK(w > 0 && w < 512, "write bytes");

    uint8_t rbuf[1024];
    struct got g;
    memset(&g, 0, sizeof g);
    uint32_t skipped = 99;
    int rd = sbx_logj_read(line, (uint32_t)w, rbuf, sizeof rbuf, 1, on_rec, &g, &skipped);
    CHECK(rd == 1, "read one");
    CHECK(skipped == 0, "none skipped");
    CHECK(strcmp(g.last_call, "K1ABC") == 0, "read call");
    CHECK(g.last_id == 7, "read id");
    CHECK(g.last_date == 20261225, "read date");
    CHECK(strcmp(g.last_park, "US-1234") == 0, "read park");
    CHECK(strcmp(g.last_mode, "FT8") == 0, "read mode");
    CHECK(g.last_conf == 1, "read conf");

    /* A record with no check is refused by the strict reader, taken by the
     * lenient one. */
    const char *third = "<CALL:6>N0CALL <QSO_DATE:8>20261225 <MODE:2>CW <EOR>\r\n";
    uint32_t clen = (uint32_t)strlen(third);
    memset(&g, 0, sizeof g);
    int strict = sbx_logj_read((const uint8_t *)third, clen, rbuf, sizeof rbuf, 1, on_rec, &g, &skipped);
    CHECK(strict == 0 && skipped == 1, "strict refuses no-check");
    memset(&g, 0, sizeof g);
    int lenient = sbx_logj_read((const uint8_t *)third, clen, rbuf, sizeof rbuf, 0, on_rec, &g, &skipped);
    CHECK(lenient == 1 && strcmp(g.last_call, "N0CALL") == 0, "lenient takes it");

    /* Bloom filter. */
    static uint8_t bits[4096];
    memset(bits, 0, sizeof bits);
    sbx_logj_filter_add(bits, sizeof bits, "K1ABC");
    sbx_logj_filter_add(bits, sizeof bits, "W1AW");
    CHECK(sbx_logj_filter_maybe(bits, sizeof bits, "K1ABC") == 1, "filter has K1ABC");
    CHECK(sbx_logj_filter_maybe(bits, sizeof bits, "W1AW") == 1, "filter has W1AW");
    CHECK(sbx_logj_filter_maybe(bits, sizeof bits, "ZZ9ZZZ") == 0, "filter miss");

    /* Status line write/parse. */
    uint8_t sl[64];
    int sn = sbx_logj_status_write(42, 1, 0 /*LOTW*/, 2 /*DONE*/, 20261225, sl, sizeof sl);
    CHECK(sn > 0, "status write");
    uint32_t id = 0, rev = 0, day = 0;
    int svc = -1, stt = -1;
    int ps = sbx_logj_status_parse(sl, (uint32_t)sn, &id, &rev, &svc, &stt, &day);
    CHECK(ps == 0 && id == 42 && rev == 1 && svc == 0 && stt == 2 && day == 20261225, "status parse");
    CHECK(sbx_logj_status_parse((const uint8_t *)"junk", 4, &id, &rev, &svc, &stt, &day) == -1,
          "status junk");

    /* file_is_lotw. */
    const char *lotw = "<PROGRAMID:4>LoTW <EOH>\n";
    const char *other = "<PROGRAMID:3>N1MM <EOH>\n";
    CHECK(sbx_logj_file_is_lotw((const uint8_t *)lotw, (uint32_t)strlen(lotw)) == 1, "is lotw");
    CHECK(sbx_logj_file_is_lotw((const uint8_t *)other, (uint32_t)strlen(other)) == 0, "not lotw");

    /* index_check on an empty (0-record) index: build a header by writing no
     * entries is firmware's job; here just confirm a junk buffer is refused. */
    uint8_t junk[16];
    memset(junk, 0, sizeof junk);
    CHECK(sbx_logj_index_check(junk, sizeof junk, 0) == -1, "index not-index");

    /* band id from a frequency, and a hand-built 16-byte call-table entry. */
    int band20 = sbx_logj_band_id(14074000u);
    CHECK(band20 >= 0 && band20 < 255, "20m has a band id");
    CHECK(sbx_logj_band_id(1u) == 255, "1 Hz is no band");
    uint8_t ent[SBX_LOGJ_CALLTABLE_ENTRY];
    memset(ent, 0, sizeof ent);
    uint32_t h = sbx_logj_call_hash32("K1ABC");
    ent[0] = (uint8_t)h;
    ent[1] = (uint8_t)(h >> 8);
    ent[2] = (uint8_t)(h >> 16);
    ent[3] = (uint8_t)(h >> 24);
    int bit = band20 * 4 + 3;            /* class 3 = DATA */
    ent[4 + bit / 8] |= (uint8_t)(1 << (bit % 8));
    CHECK(sbx_logj_calltable_hash(ent) == h, "calltable hash round-trips");
    CHECK(sbx_logj_calltable_worked(ent, band20, 3) == 1, "worked 20m DATA");
    CHECK(sbx_logj_calltable_worked(ent, band20, 0) == 0, "not 20m CW");
    CHECK(sbx_logj_calltable_worked(ent, band20, 9) == 0, "bad class is 0");

    if (fails == 0) {
        printf("test_logj: all checks passed\n");
        return 0;
    }
    printf("test_logj: %d checks FAILED\n", fails);
    return 1;
}
