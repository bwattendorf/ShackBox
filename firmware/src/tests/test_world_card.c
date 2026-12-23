/* world_card.c on a FAT16 card image in RAM: WORLD.MAP read with no heap
 * into the caller's own buffers, as the HamClock app reads it. A good map
 * from \SHACKBOX\MAPS or \IC-705 gives its land and colours; a missing,
 * cut, flipped, too long or unreadable one is refused with a note, never
 * read past the caller's buffer. The map is made up (sea, one block of
 * land), in world_map.h's layout. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "world_card.h"

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static uint32_t maps_dir;

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f wc.img; mkfs.vfat -C -F 16 wc.img 16384 >/dev/null") || !(fp = fopen("wc.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_write(0, "IC-705", zeros, 512 * v.spc, 0x5B87, 0), 0);
    for (uint32_t i = 0; i < v.root_sectors * 512; i += 32) {
        uint8_t *e = image + v.root_lba * 512 + i;

        if (!memcmp(e, "IC-705     ", 11)) {
            e[11] = 0x10;
            e[28] = e[29] = e[30] = e[31] = 0;
        }
    }
    cache_valid = 0;
    CHECK_EQ(fat_find_in(0, "IC-705", 1, &cluster, &size), 0);
    ic705_dir = cluster;
    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(sdp_new_dir(SDP_MAPS, &maps_dir), 0);
}

/* ------------------------------------------------------------ a map file */

static uint8_t map[80 * 1024] __attribute__((aligned(4)));
static uint32_t map_len;

/* sea (0) everywhere, land (1) at x 100..199 on rows 40..139 */
static void make_map(void)
{
    uint32_t c;

    memset(map, 0, sizeof map);
    memcpy(map, WMAP_MAGIC, 8);
    map[8] = WMAP_W & 255; map[9] = WMAP_W >> 8;
    map[10] = WMAP_H; map[11] = 0;
    map[12] = 2;
    map_len = WMAP_HEAD;
    map[map_len++] = 10; map[map_len++] = 30; map[map_len++] = 70;     /* sea */
    map[map_len++] = 60; map[map_len++] = 120; map[map_len++] = 40;    /* land */
    for (int y = 0; y < WMAP_H; y++) {
        int runs[3][2], n = 0;

        if (y >= 40 && y < 140) {
            runs[n][0] = 0; runs[n++][1] = 100;
            runs[n][0] = 1; runs[n++][1] = 100;
            runs[n][0] = 0; runs[n++][1] = 160;
        } else {
            runs[n][0] = 0; runs[n++][1] = 360;
        }
        for (int r = 0; r < n; r++)
            for (int left = runs[r][1]; left > 0;) {
                int k = left > 271 ? 271 : left;

                if (k < 16) {
                    map[map_len++] = (uint8_t)(runs[r][0] << 4 | (k - 1));
                } else {
                    map[map_len++] = (uint8_t)(runs[r][0] << 4 | 15);
                    map[map_len++] = (uint8_t)(k - 16);
                }
                left -= k;
            }
    }
    c = crc32(map, map_len);
    for (int i = 0; i < 4; i++)
        map[map_len++] = (uint8_t)(c >> 8 * i);
}

static void put_map(uint32_t dir, uint32_t n)
{
    CHECK_EQ(fat_write(dir, WMAP_FILE, map, n, 0x5D91, 0), 0);
}

static void drop_maps(void)
{
    fat_delete(maps_dir, WMAP_FILE);
    fat_delete(ic705_dir, WMAP_FILE);
}

/* the caller's buffers, with a guard after the file's room */
#define ROOM WCARD_ROOM
static uint8_t file[ROOM + 512] __attribute__((aligned(4)));
static uint8_t px[WMAP_BYTES];
static struct wmap_info info;

static int load(uint32_t *size)
{
    memset(file + ROOM, 0xA5, 512);
    memset(px, 0xEE, sizeof px);
    memset(&info, 0, sizeof info);
    return wcard_load(file, ROOM, px, &info, size);
}

static int guard_kept(void)
{
    for (int i = 0; i < 512; i++)
        if (file[ROOM + i] != 0xA5)
            return 0;
    return 1;
}

static int land_count(void)
{
    int n = 0;

    for (int y = 0; y < WMAP_H; y++)
        for (int x = 0; x < WMAP_W; x++)
            n += wmap_px(px, x, y) == 1;
    return n;
}

/* ------------------------------------------------------------ the tests */

static void test_good(void)
{
    uint32_t size = 0;

    make_map();
    drop_maps();
    put_map(maps_dir, map_len);
    CHECK_EQ(load(&size), WCARD_OK);
    CHECK_EQ(size, map_len);
    CHECK_EQ(info.colours, 2);
    CHECK_EQ(info.rgb[1][1], 120);
    CHECK_EQ(land_count(), 100 * 100);          /* exactly the block */
    CHECK_EQ(wmap_px(px, 150, 90), 1);          /* land inside it ... */
    CHECK_EQ(wmap_px(px, 99, 90), 0);           /* ... sea just outside */
    CHECK_EQ(wmap_px(px, 200, 90), 0);
    CHECK_EQ(wmap_px(px, 150, 39), 0);
    CHECK_STR(wcard_note(WCARD_OK), "");
    CHECK(guard_kept());

    /* the old place, \IC-705, as world_file.c reads it */
    drop_maps();
    put_map(ic705_dir, map_len);
    CHECK_EQ(load(&size), WCARD_OK);
    CHECK_EQ(land_count(), 100 * 100);
}

static void test_missing(void)
{
    uint32_t size = 99;

    drop_maps();
    CHECK_EQ(load(&size), WCARD_NOFILE);
    CHECK_EQ(size, 0u);
    CHECK(wcard_note(WCARD_NOFILE)[0] != 0);
    CHECK_STR(wcard_note(WCARD_NOFILE), "WORLD map file missing");
}

static void test_bad(void)
{
    uint32_t size;
    int r;

    /* cut short: by the CRC, by half, to the header alone */
    make_map();
    drop_maps();
    put_map(maps_dir, map_len - 1);
    r = load(&size);
    CHECK(r < 0);
    CHECK(wcard_note(r)[0] != 0);
    drop_maps();
    put_map(maps_dir, map_len / 2);
    CHECK(load(&size) < 0);
    drop_maps();
    put_map(maps_dir, 10);
    CHECK_EQ(load(&size), WMAP_E_SHORT);

    /* one byte flipped in the runs: the CRC refuses it */
    make_map();
    map[WMAP_HEAD + 6 + 40] ^= 0x10;
    drop_maps();
    put_map(maps_dir, map_len);
    r = load(&size);
    CHECK_EQ(r, WMAP_E_CRC);
    CHECK_STR(wcard_note(r), wmap_error(WMAP_E_CRC));

    /* not a map file at all */
    make_map();
    map[0] = 'X';
    drop_maps();
    put_map(maps_dir, map_len);
    CHECK_EQ(load(&size), WMAP_E_MAGIC);
    CHECK(guard_kept());
}

static void test_too_big(void)
{
    uint32_t size = 0;

    /* one byte past the caller's room: refused unread, the guard kept */
    make_map();
    drop_maps();
    put_map(maps_dir, ROOM + 1);
    CHECK_EQ(load(&size), WCARD_BIG);
    CHECK_EQ(size, ROOM + 1u);
    CHECK(guard_kept());
    CHECK(wcard_note(WCARD_BIG)[0] != 0);
    /* past WMAP_MAX, even with room for it */
    drop_maps();
    put_map(maps_dir, WMAP_MAX + 1);
    memset(map, 0, 16);
    CHECK_EQ(wcard_load(map, sizeof map, px, &info, &size), WCARD_BIG);
    /* a room that is not whole sectors can not take a file that fits it
       byte for byte but not sector for sector */
    make_map();
    drop_maps();
    put_map(maps_dir, map_len);
    CHECK_EQ(wcard_load(file, map_len, px, &info, &size), WCARD_BIG);
    CHECK(guard_kept());
}

static void test_read_error(void)
{
    uint32_t dir, cluster, size;

    make_map();
    drop_maps();
    put_map(maps_dir, map_len);
    CHECK_EQ(fat_find_in(maps_dir, WMAP_FILE, 0, &cluster, &size), 0);
    cache_valid = 0;
    host_card_fail_read(cluster_lba(cluster), 1);
    CHECK_EQ(load(&size), WCARD_READ);
    CHECK(host_card_read_failed());
    CHECK(wcard_note(WCARD_READ)[0] != 0);
    host_card_fail_read(0, 0);
    (void)dir;
    CHECK_EQ(load(&size), WCARD_OK);            /* the next try reads it */
}

static void test_no_card(void)
{
    uint32_t keep = ic705_dir, size;

    ic705_dir = 0;
    CHECK_EQ(load(&size), WCARD_NOCARD);
    CHECK(wcard_note(WCARD_NOCARD)[0] != 0);
    ic705_dir = keep;
}

int main(void)
{
    make_card();
    test_good();
    test_missing();
    test_bad();
    test_too_big();
    test_read_error();
    test_no_card();
    return check_done("test_world_card");
}
