/* Host check of the DMR contact-picker C interface the way the ShackBox
 * firmware would call it: a tiny but valid IDS.BIN (OpenDMR ODID: one block,
 * one record id 3100000 "W1BAW"/"OP", country USA) built in RAM and read
 * through size/read callbacks, then searched by ID, callsign and name.
 * Made-up data only.
 *   make -C crates/shackbox-ffi/c test_ids && ./test_ids */
#include <stdio.h>
#include <string.h>
#include "shackbox_ids.h"

static uint8_t file[16384];
static uint32_t flen;
static uint32_t reads;

static uint32_t size_cb(void *ctx) { (void)ctx; return flen; }
static uint32_t read_cb(void *ctx, uint32_t off, uint8_t *buf, uint32_t n)
{
    (void)ctx;
    reads++;
    if (off >= flen) return 0;
    if (n > flen - off) n = flen - off;
    memcpy(buf, file + off, n);
    return n;
}

/* little-endian u32 into the file */
static void put32(uint32_t at, uint32_t v)
{
    file[at] = v & 0xFF;
    file[at + 1] = (v >> 8) & 0xFF;
    file[at + 2] = (v >> 16) & 0xFF;
    file[at + 3] = (v >> 24) & 0xFF;
}

/* MSB-first bit writer into the block's bits (from byte BLOCK_BITS) */
#define BLOCK_BITS (4096 + 4)
static uint32_t bitpos;
static void putbits(uint32_t v, int w)
{
    for (int i = w - 1; i >= 0; i--) {
        if ((v >> i) & 1)
            file[BLOCK_BITS + bitpos / 8] |= 1 << (7 - (bitpos % 8));
        bitpos++;
    }
}
/* classes all [8,14,20,24]: value fits class 0 here (< 256) */
static void putnum(uint32_t v)
{
    putbits(0, 2); /* class 0 */
    putbits(v, 8);
}
static void puttext(const char *s)
{
    int n = (int)strlen(s);
    putbits((uint32_t)n, 8);
    for (int i = 0; i < n; i++)
        putbits((uint8_t)s[i], 8);
}

#define CHECK(c) do { if (!(c)) { printf("FAIL ids: %s (line %d)\n", #c, __LINE__); return 1; } } while (0)

static int call_is(const struct sbx_ids_info *i, const char *s) { return strcmp(i->callsign, s) == 0; }

int main(void)
{
    const uint8_t classes[4] = { 8, 14, 20, 24 };

    /* ---- header (first 4 KB) ---- */
    memcpy(file, "ODID", 4);
    file[4] = 1;             /* version */
    put32(8, 1);             /* records */
    put32(12, 1);            /* blocks */
    put32(16, 1);            /* countries */
    put32(20, 4096);         /* base */
    for (int f = 0; f < 5; f++)
        for (int k = 0; k < 4; k++)
            file[56 + f * 4 + k] = classes[k];

    /* ---- one block at 4096: record 3100000, inline call "W1BAW", inline
     *      name "OP", no place ---- */
    file[4096] = 0xD1;
    file[4096 + 2] = 1;      /* one record */
    bitpos = 0;
    putnum(1);               /* CALL = 1: inline */
    puttext("W1BAW");
    putnum(0);               /* NAME = 0: inline */
    puttext("OP");
    putnum(0);               /* PLACE = 0: none */

    /* ---- metadata after the block (body offset 4096 = file 8192) ---- */
    uint32_t m = 4096;       /* body-relative cursor */
    uint32_t index_off = m;
    put32(4096 + m, 3100000); m += 4;              /* block index: first id */
    uint32_t prefix_off = m; m += 400;             /* prefix map, all country 0 */
    uint32_t cn_off = m;                           /* country names: 1 entry "USA" */
    put32(4096 + m, 1); m += 4;                    /* count */
    put32(4096 + m, 8); m += 4;                    /* offset of entry 0 */
    file[4096 + m] = 0; file[4096 + m + 1] = 3;
    memcpy(file + 4096 + m + 2, "USA", 3); m += 5;
    uint32_t names_off = m;  put32(4096 + m, 0); m += 4;   /* names: count 0 */
    uint32_t other_off = m;  put32(4096 + m, 0); m += 4;   /* other table (unused) */
    uint32_t dir_off = m;                                  /* directory[0] */
    put32(4096 + m, 0); m += 4;  /* prefixes (unused: inline call) */
    put32(4096 + m, 0); m += 4;  /* states */
    put32(4096 + m, 0); m += 4;  /* places */

    put32(24, m);            /* size = body length */
    put32(32, index_off);
    put32(36, prefix_off);
    put32(40, cn_off);
    put32(44, dir_off);
    put32(48, names_off);
    put32(52, other_off);
    flen = 4096 + m;

    struct sbx_ids_src src = { size_cb, read_cb, 0 };
    CHECK(sizeof(struct sbx_ids_info) == 172);
    CHECK(sbx_ids_open(&src) == 0);

    struct sbx_ids_page page;

    /* by ID prefix */
    CHECK(sbx_ids_search(&src, SBX_IDS_BY_ID, "31", 2, 0, &page) == 1);
    CHECK(page.count == 1 && page.more == 0 && page.skipped == 0);
    CHECK(page.items[0].id == 3100000);
    CHECK(call_is(&page.items[0], "W1BAW"));
    CHECK(strcmp(page.items[0].name, "OP") == 0);
    CHECK(page.items[0].country[0] == 0); /* no place, so no country */

    /* by callsign prefix, case-insensitive */
    CHECK(sbx_ids_search(&src, SBX_IDS_BY_CALL, "w1", 2, 0, &page) == 1);
    CHECK(page.items[0].id == 3100000);

    /* by name */
    CHECK(sbx_ids_search(&src, SBX_IDS_BY_NAME, "op", 2, 0, &page) == 1);

    /* no match, empty query, bad kind */
    CHECK(sbx_ids_search(&src, SBX_IDS_BY_CALL, "ZZ", 2, 0, &page) == 0);
    CHECK(sbx_ids_search(&src, SBX_IDS_BY_ID, "", 0, 0, &page) == 0);
    CHECK(sbx_ids_search(&src, 9, "x", 1, 0, &page) == -7);

    /* page past the end */
    CHECK(sbx_ids_search(&src, SBX_IDS_BY_ID, "31", 2, 1, &page) == 0);
    CHECK(page.count == 0 && page.more == 0);

    /* a bad header is refused, not a crash */
    file[0] = 'X';
    CHECK(sbx_ids_open(&src) == -2);

    printf("ids ok\n");
    return 0;
}
