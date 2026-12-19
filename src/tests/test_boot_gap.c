/* boot_gap.c: BOOT.BIN's end read from its first three loads in RAM, and
 * the heap's part after it taken only when BOOT.BIN ends below it, inside
 * BOOT.BIN's megabyte. The words are BOOT.BIN's own start as built from
 * boot/start.S (tools/test_boot_gap.py uses the same ones; tools/boot_gap.py
 * checks every build's BOOT.BIN against its ELF). */
#include <string.h>
#include "host.h"
#include "board.h"
#include "boot_gap.h"

#define END 0x207449F4u                 /* its __bss_end */
#define GAP 0x20750000u
#define N 1100                          /* words: past the farthest literal (4 KB on) */

static const uint32_t start[13] = {
    0xE59FD020, 0xE59F1020, 0xE59F2020, 0xE3A03000, 0xE1510002, 0x34813004, 0x3AFFFFFC,
    0xEB0000F5, 0xE320F003, 0xEAFFFFFD, 0x20A00000, 0x2071A1E0, 0x207449F4,
};
static uint32_t boot[N];

static void reset(void)
{
    memset(boot, 0, sizeof boot);
    memcpy(boot, start, sizeof start);
}

static uint32_t with(int i, uint32_t v)
{
    reset();
    boot[i] = v;
    return boot_gap_boot_end(boot);
}

static void test_reads(void)
{
    reset();
    CHECK_EQ(boot_gap_boot_end(boot), END);
    /* literals further on, the farthest a load reaches: followed, not assumed */
    reset();
    boot[0] = 0xE59FDFFC;               /* 8 + 0xFFC: word 1025 */
    boot[1] = 0xE59F1FFC;               /* word 1026 */
    boot[2] = 0xE59F2FFC;               /* word 1027 */
    boot[1025] = RAM_TOP;
    boot[1026] = 0x2071A1E0;
    boot[1027] = END;
    CHECK_EQ(boot_gap_boot_end(boot), END);
}

static void test_refuses(void)
{
    CHECK_EQ(with(0, 0xE59FE020), 0);   /* the first load not sp */
    CHECK_EQ(with(1, 0xE59F3020), 0);   /* the second not r1 */
    CHECK_EQ(with(2, 0xE51F2020), 0);   /* counting down */
    CHECK_EQ(with(2, 0xE3A02000), 0);   /* no load */
    CHECK_EQ(with(2, 0xE59F2022), 0);   /* a literal not word-aligned */
    CHECK_EQ(with(10, 0x209F0000), 0);  /* the stack not at the top of RAM */
    CHECK_EQ(with(11, RAM_BOOT), 0);    /* .bss at BOOT.BIN's first byte */
    CHECK_EQ(with(11, 0x2071A1E2), 0);  /* .bss start not word-aligned */
    CHECK_EQ(with(12, 0x2071A1DC), 0);  /* ending before it starts */
    CHECK_EQ(with(12, RAM_FB + 4), 0);  /* into the frame buffer */
    CHECK_EQ(with(12, RAM_FB), RAM_FB); /* up to it: BOOT.BIN's */
    memset(boot, 0, sizeof boot);       /* nothing there at all */
    CHECK_EQ(boot_gap_boot_end(boot), 0);
}

static void test_usable(void)
{
    uint32_t end;
    const char *why;

    reset();
    CHECK_EQ(boot_gap_usable(boot, GAP, RAM_FB, &end, &why), 1);
    CHECK_EQ(end, END);
    CHECK_STR(why, "");

    /* BOOT.BIN up to the gap's first byte, and one word into it */
    with(12, GAP);
    CHECK_EQ(boot_gap_usable(boot, GAP, RAM_FB, &end, &why), 1);
    with(12, GAP + 4);
    CHECK_EQ(boot_gap_usable(boot, GAP, RAM_FB, &end, &why), 0);
    CHECK_EQ(end, GAP + 4);
    CHECK_STR(why, "BOOT.BIN in RAM ends past its start");

    /* not BOOT.BIN: left alone, whatever its size */
    with(0, 0);
    CHECK_EQ(boot_gap_usable(boot, GAP, RAM_FB, &end, &why), 0);
    CHECK_EQ(end, 0);
    CHECK_STR(why, "BOOT.BIN in RAM is not one it knows");

    /* a gap outside BOOT.BIN's (cached) megabyte: into the frame buffer's
     * uncached one, below it into APP.BIN's, or ending before it starts */
    reset();
    CHECK_EQ(boot_gap_usable(boot, GAP, RAM_FB + 4, &end, &why), 0);
    CHECK_STR(why, "its place is outside BOOT.BIN's megabyte");
    CHECK_EQ(boot_gap_usable(boot, RAM_BOOT - 0x10000, RAM_BOOT + 0x10000, &end, &why), 0);
    CHECK_EQ(boot_gap_usable(boot, GAP, GAP, &end, &why), 0);
}

int main(void)
{
    test_reads();
    test_refuses();
    test_usable();
    return check_done("boot_gap");
}
