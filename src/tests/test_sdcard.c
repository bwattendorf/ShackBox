/* sdcard.c's speed test (SET > SD Card) on a FAT16 card image in RAM: its
 * 64 KB part and its 8 KB cluster map taken from the heap for the test,
 * one block, and given back after it (none held before or after), the test done (written, read back, no
 * file left); without the room in the heap: E_NOMEM, nothing written,
 * nothing held, the radio going on; no card: E_NOCARD before any memory
 * is asked for. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/sd_text.c"
#include "../app/sdcard.c"

int sd_card_present(void) { return 1; }
int settings_held(void) { return 0; }
int settings_copy_save(void) { return 0; }
int settings_copy_load(void) { return 0; }
void watchdog_feed(void) {}

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f sdcard.img; mkfs.vfat -C -F 16 sdcard.img 16384 >/dev/null") ||
        !(fp = fopen("sdcard.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, SDP_OLD_HOME, 0x5B87, 0, &cluster), 0);
    CHECK_EQ(fat_find_in(0, SDP_OLD_HOME, 1, &cluster, &size), 0);
    ic705_dir = cluster;
    (void)zeros;
}

static uint32_t free_now(void)
{
    uint32_t at = 2, free = 0, clusters, bytes;

    fat_size(&clusters, &bytes);
    while (at < clusters + 2)
        CHECK_EQ(fat_count_free(&at, 4096, &free), 0);
    return free;
}

static struct sdcard_view speed_test(void)
{
    struct sdcard_view v;

    sdcard_ask(SD_SPEED);
    sdcard_poll();
    sdcard_get(&v);
    return v;
}

int main(void)
{
    struct sdcard_view v;
    size_t used0;
    uint32_t free0;

    make_card();
    used0 = host_heap_used;
    free0 = free_now();

    /* the test runs: its part from the heap, given back, no clusters kept */
    CHECK(part == 0);
    CHECK(lba == 0);
    v = speed_test();
    CHECK_EQ(v.done, SD_SPEED);
    CHECK_EQ(v.result, 0);
    CHECK(part == 0);
    CHECK(lba == 0);
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(host_heap_blocks, 0);
    CHECK_EQ(host_heap_full, 0);
    CHECK_EQ(free_now(), free0);

    /* again: the same (nothing left over from the first) */
    v = speed_test();
    CHECK_EQ(v.result, 0);
    CHECK_EQ(host_heap_used, used0);

    /* no room for the part: refused, nothing written or held, the
     * malloc-failed hook never reached */
    host_heap_largest = PART - 1;
    v = speed_test();
    CHECK_EQ(v.result, E_NOMEM);
    CHECK_STR(error_name(v.result), "no memory");
    CHECK(part == 0);
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(host_heap_full, 0);
    CHECK_EQ(free_now(), free0);
    /* room for the part but not its cluster map (heap_room asks 64 bytes
     * more, heap_4's header): refused the same */
    host_heap_largest = PART + LBA_BYTES + 63;
    v = speed_test();
    CHECK_EQ(v.result, E_NOMEM);
    CHECK(part == 0);
    CHECK(lba == 0);
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(host_heap_full, 0);
    /* room for both, as one block: it runs */
    host_heap_largest = PART + LBA_BYTES + 64;
    v = speed_test();
    CHECK_EQ(v.result, 0);
    CHECK(lba == 0);
    CHECK_EQ(host_heap_used, used0);
    host_heap_largest = (size_t)-1;

    /* room again: it runs */
    v = speed_test();
    CHECK_EQ(v.result, 0);
    CHECK_EQ(host_heap_used, used0);

    /* no card: refused before any memory is asked for */
    ic705_dir = 0;
    v = speed_test();
    CHECK_EQ(v.result, E_NOCARD);
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(host_heap_full, 0);

    return check_done("test_sdcard");
}
