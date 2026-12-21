/* Host test of the POTA activator's C interface (shackbox_pota.h). Made-up
 * calls and parks. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shackbox_pota.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static struct sbx_pota_qso qso(const char *call, uint32_t time, uint32_t hz, const char *mode)
{
    struct sbx_pota_qso q;
    memset(&q, 0, sizeof q);
    q.call = call;
    q.date = 20261221;
    q.time = time;
    q.freq_hz = hz;
    q.mode = mode;
    q.rst_sent = "599";
    q.rst_rcvd = "579";
    return q;
}

static const char parks[] =
    "reference,name,location,grid,latitude,longitude\n"
    "K-0059,\"Made-up Park, East\",US-RI,FN41,41.5,-71.25\n"
    "US-0005,Made-up Park Five,US-MA,,,\n"
    "US-0999,Made-up Park 999,US-CT,FN31pr,41.25,-72.75\n"
    "US-1234,Made-up Park 1234,US-RI,FN41ab,41.75,-71.5\n"
    "US-10012,Made-up Park 10012,US-NH,,,\n";

static int reads;
static int read_mem(void *ctx, uint32_t off, uint8_t *buf, uint32_t cap)
{
    const char *s = ctx;
    uint32_t len = (uint32_t)strlen(s);
    reads++;
    if (off > len)
        return -1;
    uint32_t n = len - off < cap ? len - off : cap;
    memcpy(buf, s + off, n);
    return (int)n;
}

static int read_fail(void *ctx, uint32_t off, uint8_t *buf, uint32_t cap)
{
    (void)ctx; (void)off; (void)buf; (void)cap;
    return -1;
}

int main(void)
{
    char ref[SBX_POTA_REF_MAX + 1];
    CHECK(sbx_pota_ref_check(" us-1234 ", ref, sizeof ref) == 7 && strcmp(ref, "US-1234") == 0);
    CHECK(sbx_pota_ref_check("VE-5082@CA-AB", ref, sizeof ref) == 13);
    CHECK(sbx_pota_ref_check("US-12", ref, sizeof ref) == -1);
    CHECK(sbx_pota_ref_check("US-1234", ref, 4) == -1);

    uint32_t size = sbx_pota_work_size();
    printf("work size %u bytes\n", size);
    uint8_t *mem = malloc(size + 3);
    void *w = mem + 3; /* any alignment */
    CHECK(sbx_pota_len(w) == SBX_POTA_BAD_WORK);
    CHECK(sbx_pota_work_init(w, size - 1) == -2);
    CHECK(sbx_pota_work_init(w, size) == 0);
    CHECK(sbx_pota_len(w) == 0);
    CHECK(sbx_pota_set_station(w, "W1BAW") == 0);

    struct sbx_pota_qso q = qso("K1ABC", 150000, 14062000, "CW");
    CHECK(sbx_pota_log(w, &q) == SBX_POTA_E_NO_PARK);
    CHECK(sbx_pota_set_parks(w, "US-1234,XX") == SBX_POTA_E_BAD_REF);
    CHECK(sbx_pota_set_parks(w, "US-1234,K-0059") == 0);

    char call[16];
    for (int i = 0; i < 9; i++) {
        snprintf(call, sizeof call, "K%dABC", i);
        q = qso(call, 150000 + (uint32_t)i, 14062000, "CW");
        CHECK(sbx_pota_log(w, &q) == 0);
    }
    CHECK(sbx_pota_count(w, 20261221, "US-1234") == 9);
    q = qso("K1ABC", 151000, 14030000, "CW");
    CHECK(sbx_pota_is_dupe(w, &q) == 1);
    CHECK(sbx_pota_log(w, &q) == 1);
    CHECK(sbx_pota_count(w, 20261221, "US-1234") == 9);
    q = qso("K1ABC", 151100, 14250000, "SSB");      /* other mode: new */
    CHECK(sbx_pota_log(w, &q) == 0);
    CHECK(sbx_pota_count(w, 20261221, "us-1234") == 10);
    CHECK(sbx_pota_count(w, 20261221, "K-0059") == 10);
    CHECK(sbx_pota_count(w, 20261222, "US-1234") == 0);
    CHECK(sbx_pota_count(w, 20261221, "nope") == SBX_POTA_E_BAD_REF);

    q = qso("W1BAW/P", 151200, 14062000, "CW");
    CHECK(sbx_pota_log(w, &q) == SBX_POTA_E_SELF);
    q = qso("K2XYZ", 151300, 0, "MFSK");
    q.submode = "FT4";
    CHECK(sbx_pota_log(w, &q) == SBX_POTA_E_NO_BAND);
    q.band = "20m";
    q.their_parks = "US-0005,US-0006";
    CHECK(sbx_pota_log(w, &q) == 0);
    q.their_parks = "US-0005,BAD";
    CHECK(sbx_pota_log(w, &q) == SBX_POTA_E_BAD_REF);
    CHECK(sbx_pota_len(w) == 12);

    CHECK(sbx_pota_park_of_day(w, 20261221, 0, ref, sizeof ref) == 7 && strcmp(ref, "US-1234") == 0);
    CHECK(sbx_pota_park_of_day(w, 20261221, 1, ref, sizeof ref) == 6 && strcmp(ref, "K-0059") == 0);
    CHECK(sbx_pota_park_of_day(w, 20261221, 2, ref, sizeof ref) == -1);

    /* Export US-1234's file, then load it into a second log. */
    static uint8_t file[16384];
    uint8_t rec[SBX_POTA_RECORD_MAX];
    int n = sbx_pota_adif_header(file, sizeof file);
    CHECK(n > 0);
    uint32_t len = (uint32_t)n, cur[2] = {0, 0}, records = 0;
    CHECK(sbx_pota_adif_next(w, 20261221, "US-1234", cur, rec, 10) == -1);
    CHECK(cur[0] == 0 && cur[1] == 0);
    while ((n = sbx_pota_adif_next(w, 20261221, "US-1234", cur, rec, sizeof rec)) > 0) {
        memcpy(file + len, rec, (size_t)n);
        len += (uint32_t)n;
        records++;
    }
    CHECK(n == 0);
    CHECK(records == 12);   /* 10 + the FT4 park to park twice, no dupe row */
    file[len] = 0;
    CHECK(strstr((char *)file, "<MY_SIG_INFO:7>US-1234") != NULL);
    CHECK(strstr((char *)file, "<POTA_REF:7>US-0006") != NULL);
    CHECK(strstr((char *)file, "<SUBMODE:3>FT4") != NULL);

    uint8_t *mem2 = malloc(size);
    CHECK(sbx_pota_work_init(mem2, size) == 0);
    uint32_t pos = 0;
    int r, loaded = 0;
    while ((r = sbx_pota_adif_load(mem2, file, len, &pos)) != 2) {
        CHECK(r == 0);
        loaded++;
    }
    CHECK(loaded == 12);
    CHECK(sbx_pota_count(mem2, 20261221, "US-1234") == 11);
    CHECK(sbx_pota_count(w, 20261221, "US-1234") == 11);
    sbx_pota_work_done(mem2);
    CHECK(sbx_pota_len(mem2) == SBX_POTA_BAD_WORK);
    free(mem2);

    CHECK(sbx_pota_clear(w) == 0 && sbx_pota_len(w) == 0);
    sbx_pota_work_done(w);
    free(mem);

    /* The park file. */
    uint8_t line[SBX_POTA_LINE_MAX];
    uint32_t flen = (uint32_t)strlen(parks), ln = 0;
    struct sbx_pota_park p;
    CHECK(sbx_pota_park_check(read_mem, (void *)parks, flen, line, sizeof line, &ln) == 5);
    CHECK(sbx_pota_park_find(read_mem, (void *)parks, flen, line, sizeof line, "us-1234", &p) == 1);
    CHECK(strcmp(p.reference, "US-1234") == 0 && strcmp(p.name, "Made-up Park 1234") == 0);
    CHECK(strcmp(p.grid, "FN41ab") == 0 && p.has_pos && p.lat_e6 == 41750000 && p.lon_e6 == -71500000);
    CHECK(sbx_pota_park_find(read_mem, (void *)parks, flen, line, sizeof line, "K-0059", &p) == 1);
    CHECK(strcmp(p.name, "Made-up Park, East") == 0);
    CHECK(sbx_pota_park_find(read_mem, (void *)parks, flen, line, sizeof line, "US-10012", &p) == 1);
    CHECK(!p.has_pos);
    CHECK(sbx_pota_park_find(read_mem, (void *)parks, flen, line, sizeof line, "US-1235", &p) == 0);
    CHECK(sbx_pota_park_find(read_mem, (void *)parks, flen, line, sizeof line, "bad", &p) == SBX_POTA_E_BAD_REF);
    CHECK(sbx_pota_park_find(read_fail, NULL, flen, line, sizeof line, "US-1234", &p) == SBX_POTA_E_PARK_READ);
    CHECK(sbx_pota_park_find(read_mem, (void *)parks, flen, line, 8, "US-1234", &p) == SBX_POTA_E_PARK_BUF);
    CHECK(sbx_pota_park_find(NULL, NULL, flen, line, sizeof line, "US-1234", &p) == SBX_POTA_E_PARK_READ);

    uint32_t off = 0;
    CHECK(sbx_pota_park_from(read_mem, (void *)parks, flen, line, sizeof line, "US-0006", &off) == 0);
    CHECK(sbx_pota_park_next(read_mem, (void *)parks, flen, line, sizeof line, &off, &p) == 1 && strcmp(p.reference, "US-0999") == 0);
    CHECK(sbx_pota_park_next(read_mem, (void *)parks, flen, line, sizeof line, &off, &p) == 1 && strcmp(p.reference, "US-1234") == 0);
    CHECK(sbx_pota_park_next(read_mem, (void *)parks, flen, line, sizeof line, &off, &p) == 1 && strcmp(p.reference, "US-10012") == 0);
    CHECK(sbx_pota_park_next(read_mem, (void *)parks, flen, line, sizeof line, &off, &p) == 0);

    static const char unsorted[] = "US-0002,B\nUS-0001,A\n";
    CHECK(sbx_pota_park_check(read_mem, (void *)unsorted, (uint32_t)strlen(unsorted), line, sizeof line, &ln) == SBX_POTA_E_PARK_UNSORTED && ln == 2);

    if (fails) {
        printf("test_pota: %d failed\n", fails);
        return 1;
    }
    printf("test_pota: all passed\n");
    return 0;
}
