/* Host test of the SD-card self-test C interface: fill/read patterns, the
 * probe plan, the checker verdict, and FAT32 parsing, including a simulated
 * wrap-around fake card driven entirely through the C functions. */
#include "shackbox_cardcheck.h"
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

enum { BLOCK = 512 };

/* A simulated card: `real` bytes of storage, writes wrap at `real`. */
struct card {
    uint8_t *store;
    uint64_t real;
};

static void card_write(struct card *c, uint64_t off, const uint8_t *buf, int len) {
    uint64_t p = off % c->real;
    memcpy(c->store + p, buf, (size_t)len);
}

static void card_read(struct card *c, uint64_t off, uint8_t *buf, int len) {
    uint64_t p = off % c->real;
    memcpy(buf, c->store + p, (size_t)len);
}

/* Run the whole self-test against a card and return the verdict code. */
static int run_card(struct card *c, uint64_t span, uint32_t seed,
                    struct sbx_cardck_result *res) {
    struct sbx_cardck_plan plan;
    uint8_t buf[BLOCK];
    CHECK(sbx_cardck_plan(span, BLOCK, SBX_CARDCK_MAX_PROBES, &plan) == 0);
    int n = sbx_cardck_plan_count(&plan);
    CHECK(n > 0);

    /* write phase, in index (increasing-offset) order */
    for (int i = 0; i < n; i++) {
        uint64_t off = 0;
        CHECK(sbx_cardck_plan_offset(&plan, i, &off) == 0);
        CHECK(sbx_cardck_fill(off, seed, buf, BLOCK) == 0);
        card_write(c, off, buf, BLOCK);
    }

    /* read phase */
    struct sbx_cardck ck;
    CHECK(sbx_cardck_init(&ck, n, BLOCK) == 0);
    for (int i = 0; i < n; i++) {
        uint64_t off = 0, stored = 0;
        CHECK(sbx_cardck_plan_offset(&plan, i, &off) == 0);
        card_read(c, off, buf, BLOCK);
        int r = sbx_cardck_read(off, seed, buf, BLOCK, &stored);
        CHECK(sbx_cardck_observe(&ck, off, r, stored) == 0);
    }
    return sbx_cardck_verdict(&ck, res);
}

int main(void) {
    /* Struct sizes match the Rust side. */
    CHECK(sizeof(struct sbx_cardck_plan) == 8 + 8 + SBX_CARDCK_MAX_PROBES * 8);
    CHECK(sizeof(struct sbx_cardck) == SBX_CARDCK_WORDS * 8);

    /* fill then read: match, and aliased at a different offset. */
    {
        uint8_t buf[BLOCK];
        uint64_t stored = 0;
        CHECK(sbx_cardck_fill(4096, 7, buf, BLOCK) == 0);
        CHECK(sbx_cardck_read(4096, 7, buf, BLOCK, &stored) == SBX_CARDCK_MATCH);
        CHECK(stored == 4096);
        CHECK(sbx_cardck_read(0, 7, buf, BLOCK, &stored) == SBX_CARDCK_ALIASED);
        CHECK(stored == 4096);
        /* a flipped byte is corrupt */
        buf[100] ^= 0xFF;
        CHECK(sbx_cardck_read(4096, 7, buf, BLOCK, &stored) == SBX_CARDCK_CORRUPT);
    }

    /* genuine 8 MiB card: healthy. */
    {
        uint64_t span = 8ull << 20;
        static uint8_t store8[8 << 20];
        struct card c = { store8, span };
        struct sbx_cardck_result res;
        memset(store8, 0, span);
        CHECK(run_card(&c, span, 0xABCD, &res) == SBX_CARDCK_HEALTHY);
        CHECK(res.verified_bytes > 0);
    }

    /* fake: claims 8 MiB, really 1 MiB; caught with exact estimate. */
    {
        uint64_t span = 8ull << 20, real = 1ull << 20;
        static uint8_t store1[1 << 20];
        struct card c = { store1, real };
        struct sbx_cardck_result res;
        memset(store1, 0, real);
        CHECK(run_card(&c, span, 0x1234, &res) == SBX_CARDCK_FAKE);
        CHECK(res.estimated_real_bytes == real);
    }

    /* FAT32 boot sector: a sane ~1 GiB card. */
    {
        uint8_t boot[512];
        struct sbx_cardck_fat fat;
        memset(boot, 0, sizeof boot);
        boot[0x0B] = 0x00; boot[0x0C] = 0x02;          /* 512 bytes/sector */
        boot[0x0D] = 8;                                 /* 8 sectors/cluster */
        boot[0x0E] = 32; boot[0x0F] = 0;                /* reserved 32 */
        boot[0x10] = 2;                                 /* 2 FATs */
        /* fat32 size = 2048 */
        boot[0x24] = 0x00; boot[0x25] = 0x08; boot[0x26] = 0; boot[0x27] = 0;
        /* total32 = 2097152 = 0x200000 */
        boot[0x20] = 0x00; boot[0x21] = 0x00; boot[0x22] = 0x20; boot[0x23] = 0x00;
        boot[0x2C] = 2;                                 /* root cluster */
        boot[510] = 0x55; boot[511] = 0xAA;
        CHECK(sbx_cardck_fat32(boot, NULL, &fat) == 0);
        CHECK(fat.bytes_per_sector == 512);
        CHECK(fat.cluster_bytes == 4096);
        CHECK(fat.has_free == 0);
        CHECK(fat.capacity_bytes == 2097152ull * 512);
        CHECK(sbx_cardck_fits_device(&fat, 2097152) == 1);
        CHECK(sbx_cardck_fits_device(&fat, 1000000) == 0);
        /* kill the signature -> negative */
        boot[510] = 0;
        CHECK(sbx_cardck_fat32(boot, NULL, &fat) == -SBX_CARDCK_FAT_E_SIGNATURE);
    }

    if (fails) { printf("test_cardcheck: %d FAILED\n", fails); return 1; }
    printf("test_cardcheck: ok\n");
    return 0;
}
