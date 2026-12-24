/* card_check.c: the SD card's start-up check on made-up cards that are
 * never written: a genuine card (with an MBR, and without), fake cards
 * that wrap at 4 GB, 8 GB and 16 GB, one that fails reads past its real
 * flash, a genuine card holding a copy of sector 0 in a file (a disk
 * image), and cards not checked (no signature, FAT16, an unreadable start).
 * The check only reads, and never past the size the volume claims. */
#include "host.h"
#include "lib.h"
#include "errors.h"
#include "card_check.h"

#define CLAIMED  62500000u              /* a "32 GB" card's sectors */
#define PART     8192u                  /* the partition's start (an MBR card) */

struct card {
    uint32_t sectors;                   /* the size claimed */
    uint32_t real;                      /* 0: genuine; else wraps (or fails, below) past this */
    int fail_past;                      /* reads past @real fail instead of wrapping */
    uint32_t part;                      /* 0: no MBR, the boot sector at 0 */
    int fat16;                          /* the boot sector a FAT16 one */
    uint32_t image_at;                  /* a copy of sector 0 here (0: none) */
    int unsigned0;                      /* sector 0 without 55 AA */
    int fail0;                          /* sector 0 does not read */
    uint32_t highest;                   /* the highest sector asked for */
    int asked_past;                     /* a sector at or past @sectors asked for */
    int reads;
};

static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }

static void mbr(const struct card *c, uint8_t *b)
{
    memset(b, 0, 512);
    for (int i = 0; i < 446; i++)
        b[i] = (uint8_t)(i * 7 + 3);    /* boot code */
    b[446 + 4] = 0x0C;                  /* FAT32 LBA */
    put32(b + 446 + 8, c->part);
    put32(b + 446 + 12, c->sectors - c->part);
    b[510] = 0x55;
    b[511] = 0xAA;
}

static void boot(const struct card *c, uint8_t *b)
{
    uint32_t total = c->sectors - c->part, spc = 64, fat = (total / spc + 2) * 4 / 512 + 1;

    memset(b, 0, 512);
    b[0] = 0xEB; b[1] = 0x58; b[2] = 0x90;
    memcpy(b + 3, "MSDOS5.0", 8);
    put16(b + 11, 512);
    b[13] = (uint8_t)spc;
    put16(b + 14, 32);
    b[16] = 2;
    b[21] = 0xF8;
    if (c->fat16) {
        put16(b + 19, 0);
        put16(b + 22, 256);
        put32(b + 32, 1000000);
        put16(b + 17, 512);
    } else {
        put32(b + 32, total);
        put32(b + 36, fat);
        put32(b + 44, 2);
        put16(b + 48, 1);
        put16(b + 50, 6);
    }
    b[510] = 0x55;
    b[511] = 0xAA;
}

static void fsinfo(uint8_t *b)
{
    memset(b, 0, 512);
    put32(b, 0x41615252);
    put32(b + 484, 0x61417272);
    put32(b + 488, 900000);
    put32(b + 492, 3);
    put32(b + 508, 0xAA550000);
}

static void sector_of(const struct card *c, uint32_t s, uint8_t *b)
{
    uint32_t x = s * 2654435761u + 12345u;

    if (s == 0 || (c->image_at && s == c->image_at)) {
        if (c->part)
            mbr(c, b);
        else
            boot(c, b);
        if (c->unsigned0 && s == 0)
            b[511] = 0;
        return;
    }
    if (s == c->part) {
        boot(c, b);
        return;
    }
    if (s == c->part + 1) {
        fsinfo(b);
        return;
    }
    for (int i = 0; i < 512; i++) {     /* any other sector: its own bytes */
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        b[i] = (uint8_t)x;
    }
}

static int rd(uint32_t lba, void *buf, void *ctx)
{
    struct card *c = ctx;

    c->reads++;
    if (lba > c->highest)
        c->highest = lba;
    if (lba >= c->sectors) {
        c->asked_past = 1;
        return E_CARD;
    }
    if (c->fail0 && lba == 0)
        return E_TIMEOUT;
    if (c->real && lba >= c->real) {
        if (c->fail_past)
            return E_CARD;
        lba %= c->real;
    }
    sector_of(c, lba, buf);
    return 0;
}

static struct card_check_work w;

static int run(struct card *c, struct card_check_result *r)
{
    int v = card_check_run(rd, c, &w, r);

    CHECK(!c->asked_past);              /* never past the size claimed */
    CHECK_EQ(r->reads, c->reads);
    CHECK(c->reads <= 40);              /* quick: a few for each doubling */
    return v;
}

static void genuine(void)
{
    struct card c = { .sectors = CLAIMED, .part = PART };
    struct card_check_result r;

    CHECK_EQ(run(&c, &r), CC_GOOD);
    CHECK_EQ(r.part, PART);
    CHECK_EQ(r.end, CLAIMED);
    CHECK(r.rungs >= 15);               /* 1 MiB .. 16 GiB, and the last sector */
    CHECK(c.highest == CLAIMED - 1);    /* up to the very end */
    {
        struct card f = { .sectors = CLAIMED };     /* no MBR: the boot sector at 0 */

        CHECK_EQ(run(&f, &r), CC_GOOD);
        CHECK_EQ(r.part, 0);
        CHECK_EQ(r.end, CLAIMED);
    }
}

static void fakes(void)
{
    static const uint32_t real[] = { 8388608u, 16777216u, 33554432u };     /* 4, 8, 16 GiB */

    for (int i = 0; i < 3; i++) {
        struct card c = { .sectors = CLAIMED, .real = real[i], .part = PART };
        struct card f = { .sectors = CLAIMED, .real = real[i] };
        struct card_check_result r;

        CHECK_EQ(run(&c, &r), CC_FAKE);
        CHECK_EQ(r.wrap, real[i]);      /* where it wraps: its real size */
        CHECK_EQ(card_check_mb(r.wrap), real[i] / 2048u);
        CHECK_EQ(run(&f, &r), CC_FAKE);
        CHECK_EQ(r.wrap, real[i]);
    }
    {   /* one that fails reads past its flash */
        struct card c = { .sectors = CLAIMED, .real = 16777216u, .fail_past = 1, .part = PART };
        struct card_check_result r;

        CHECK_EQ(run(&c, &r), CC_UNREADABLE);
        CHECK_EQ(r.wrap, 16777216u);
    }
}

static void not_fooled(void)
{
    /* a genuine card with a copy of sector 0 at a rung (a disk image in a
     * file): the boot sector is not above it, so not a wrap */
    struct card c = { .sectors = CLAIMED, .part = PART, .image_at = 4194304u };
    struct card f = { .sectors = CLAIMED, .image_at = 4194304u };
    struct card_check_result r;

    CHECK_EQ(run(&c, &r), CC_GOOD);
    CHECK_EQ(run(&f, &r), CC_GOOD);
}

static void not_checked(void)
{
    struct card_check_result r;
    struct card a = { .sectors = CLAIMED, .part = PART, .unsigned0 = 1 };
    struct card b = { .sectors = 1000000u, .part = PART, .fat16 = 1 };
    struct card d = { .sectors = CLAIMED, .part = PART, .fail0 = 1 };

    CHECK_EQ(run(&a, &r), CC_NOT_CHECKED);
    CHECK_EQ(a.reads, 1);
    CHECK_EQ(run(&b, &r), CC_NOT_CHECKED);
    CHECK(r.fat_error < 0);
    CHECK_EQ(run(&d, &r), CC_NOT_CHECKED);
    CHECK_EQ(d.reads, 1);
}

int main(void)
{
    genuine();
    fakes();
    not_fooled();
    not_checked();
    return check_done("test_card_check");
}
