/* eebackup.c with Open705's fat.c on a FAT16 card image in RAM and the host
 * EEPROM stand-in. Build from Open705's src/ (see README.md). */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "host.h"

/* what eebackup.c takes from FreeRTOS beyond the host's FreeRTOS.h: the
 * heap (heap_room.h), counted; none while heap_fail */
static int heap_used, heap_fail, heap_full;
static void *pvPortMalloc(size_t n)
{
    if (heap_fail) {
        heap_full++;                    /* the malloc-failed hook's case: the radio stops */
        return 0;
    }
    heap_used++;
    return malloc(n);
}
static void vPortFree(void *p)
{
    heap_used--;
    free(p);
}
typedef struct {
    size_t xAvailableHeapSpaceInBytes, xSizeOfLargestFreeBlockInBytes;
} HeapStats_t;
static size_t xPortGetFreeHeapSize(void)
{
    return heap_fail ? 0 : 512 * 1024;
}
static void vPortGetHeapStats(HeapStats_t *s)
{
    s->xAvailableHeapSpaceInBytes = s->xSizeOfLargestFreeBlockInBytes = xPortGetFreeHeapSize();
}

#include "../fs/fat.c"
#include "fat_fail.h"
#include "eebackup.c"

struct gps_state gps;

static void set_date(int y, int m, int d)
{
    gps.time_ok = 1, gps.year = y, gps.month = m, gps.day = d;
}

static int exists(const char *name)
{
    uint32_t cl, size;

    return !fat_find_in(ic705_dir, name, 0, &cl, &size);
}

static uint8_t image[16 << 20];

/* the FAT date of the directory entry named @name83 ("A261216 BIN"),
 * wherever it is on the card image; -1 if there is none */
static int entry_date(const char *name83)
{
    for (uint32_t i = 0; i + 32 <= sizeof image; i += 32)
        if (!memcmp(image + i, name83, 11) && !(image[i + 11] & 0x10))
            return image[i + 24] | image[i + 25] << 8;
    return -1;
}

/* as after a restart */
static void reboot(void)
{
    done = weekly_done = 0;
    host_text_clear();
}

static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static uint8_t ee[EEPROM_SIZE];
static uint8_t got[CHIP_SIZE] __attribute__((aligned(4)));

/* The EEPROM as the host's stand-in has it (host.c), and more for the
 * checks below: the reads counted; each moving the scheduler's clock on
 * @read_ms (6.5 ms a stripe on the radio); a byte changed after @flip_after
 * reads (a chip that changes between the two reads). Reads only. */
static const uint8_t *ee_image;
static int reads, read_ms, flip_after = -1;
static uint32_t flip_at;

int eeprom_read(uint32_t addr, uint8_t *buf, int n)
{
    if (!ee_image || addr + n > EEPROM_SIZE)
        return -1;
    if (reads++ == flip_after)
        ee[flip_at] ^= 0x01;
    host_rtos_ticks += read_ms;
    memcpy(buf, ee_image + addr, n);
    return 0;
}
#define host_eeprom(image) (ee_image = (image))

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f ee.img; mkfs.vfat -C -F 16 ee.img 16384 >/dev/null") ||
        !(fp = fopen("ee.img", "rb"))) {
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
}

/* the chip file on the card against the logical image, byte by byte,
 * with the mapping written out independently of eebackup.c's loop */
static void check_chip(int c)
{
    uint32_t cl, size, bad = 0;

    CHECK_EQ(fat_find_in(ic705_dir, names[c], 0, &cl, &size), 0);
    CHECK_EQ(size, CHIP_SIZE);
    CHECK_EQ(fat_load(cl, size, got, sizeof got), 0);
    for (uint32_t a = 0; a < EEPROM_SIZE; a++) {
        if ((int)(a >> 6 & 1) != c)
            continue;
        uint32_t at = (a >> 7) << 6 | (a & 63);
        if (got[at] != ee[a])
            bad++;
    }
    CHECK_EQ(bad, 0);
}

int main(void)
{
    uint32_t cl, size;

    srand(705);
    for (uint32_t i = 0; i < EEPROM_SIZE; i++)
        ee[i] = (uint8_t)rand();

    /* no card open: nothing done, and it tries again later */
    ic705_dir = 0;
    CHECK(eebackup_poll() != 0);
    CHECK_EQ(done, 0);

    /* the EEPROM does not answer: no files */
    make_card();
    host_eeprom(0);
    host_text_clear();
    CHECK(eebackup_poll() != 0);
    CHECK(host_text_has("did not answer"));
    CHECK(fat_find_in(ic705_dir, names[0], 0, &cl, &size) != 0);
    CHECK(fat_find_in(ic705_dir, names[1], 0, &cl, &size) != 0);

    /* a fresh card: both chips and the note written */
    make_card();
    host_eeprom(ee);
    done = 0;
    CHECK_EQ(eebackup_poll(), 0);
    check_chip(0);
    check_chip(1);
    CHECK_EQ(fat_find_in(ic705_dir, "EEPROM.TXT", 0, &cl, &size), 0);
    {
        /* the whole note, and nothing after it */
        static const char last[] = "Keep copies off the radio. Read only; never written to the chips.\r\n";
        uint8_t text[512] __attribute__((aligned(4)));
        uint32_t len = sizeof last - 1;

        CHECK(size > len && size <= sizeof text);
        if (size > len && size <= sizeof text) {
            CHECK_EQ(fat_load(cl, size, text, sizeof text), 0);
            CHECK(!memcmp(text, "IC-705 EEPROM backup (ShackBox)\r\n", 33));
            CHECK(!memcmp(text + size - len, last, len));
            for (uint32_t i = 0; i < size; i++)
                CHECK(text[i] != 0);
        }
    }

    /* once a boot: a second call does nothing */
    host_text_clear();
    CHECK_EQ(eebackup_poll(), 0);
    CHECK(!host_text_has("saved"));

    /* next boot, the EEPROM changed (settings saved by the stock firmware):
     * the first copy is kept, never replaced */
    ee[100] ^= 0xFF;
    done = 0;
    host_text_clear();
    CHECK_EQ(eebackup_poll(), 0);
    CHECK(!host_text_has("saved"));
    ee[100] ^= 0xFF;
    check_chip(0);

    /* one file lost: only that one written again */
    CHECK_EQ(fat_delete(ic705_dir, names[1]), 0);
    done = 0;
    host_text_clear();
    CHECK_EQ(eebackup_poll(), 0);
    CHECK(host_text_has("EEPR706.BIN saved"));
    CHECK(!host_text_has("EEPR705.BIN saved"));
    check_chip(1);

    /* weekly: no GPS time, nothing dated */
    reboot();
    gps.time_ok = 0;
    ee[5000] ^= 0x55;                   /* chip 0 changed (5000 >> 6 & 1 = 0) */
    CHECK_EQ(eebackup_poll(), 0);
    CHECK(!exists("A261216.BIN"));

    /* GPS date known, chip 0 changed: a dated copy of chip 0 only */
    reboot();
    set_date(2026, 12, 16);
    CHECK_EQ(eebackup_poll(), 0);
    CHECK(exists("A261216.BIN"));
    CHECK(!exists("B261216.BIN"));
    /* the date as gps.c has it (year 2000 + ): "info" and the file's own
     * FAT date say 2026-12-16 */
    host_text_clear();
    eebackup_info();
    CHECK(host_text_has("GPS date 2026-12-16"));
    CHECK(!host_text_has("202026"));
    CHECK_EQ(entry_date("A261216 BIN"), (2026 - 1980) << 9 | 12 << 5 | 16);
    {
        uint32_t cl, size, bad = 0;

        CHECK_EQ(fat_find_in(ic705_dir, "A261216.BIN", 0, &cl, &size), 0);
        CHECK_EQ(fat_load(cl, size, got, sizeof got), 0);
        for (uint32_t a = 0; a < EEPROM_SIZE; a++)
            if (!(a >> 6 & 1) && got[(a >> 7) << 6 | (a & 63)] != ee[a])
                bad++;
        CHECK_EQ(bad, 0);
    }
    /* the first copy untouched: it still has the old byte */
    ee[5000] ^= 0x55;
    check_chip(0);
    ee[5000] ^= 0x55;

    /* that check found both chips saved (A copied, B unchanged): its date
     * kept on the card */
    CHECK(exists("EECHECK.TXT"));
    CHECK_EQ(entry_date("EECHECK TXT"), (2026 - 1980) << 9 | 12 << 5 | 16);

    /* changed again 3 days later: the last check less than a week ago, so
     * the chips are not read at all */
    reboot();
    ee[6000] ^= 0x11;                   /* 6000 >> 6 & 1 = 1: chip 1 */
    ee[5001] ^= 0x22;                   /* chip 0 */
    set_date(2026, 12, 19);
    reads = 0;
    CHECK_EQ(eebackup_poll(), 0);
    CHECK_EQ(reads, 0);
    CHECK(host_text_has("weekly check not due (last 2026-12-16)"));
    CHECK(!exists("A261219.BIN"));
    CHECK(!exists("B261219.BIN"));
    host_text_clear();
    eebackup_info();
    CHECK(host_text_has("weekly check not due (GPS date 2026-12-19, last 2026-12-16)"));

    /* EECHECK.TXT lost: a check as before it; within the week of chip 0's
     * dated copy, no new copy of it */
    CHECK_EQ(fat_delete(ic705_dir, "EECHECK.TXT"), 0);
    reboot();
    CHECK_EQ(eebackup_poll(), 0);
    CHECK(!exists("A261219.BIN"));
    /* chip 1 has no dated copy yet, so it may be saved any day */
    CHECK(exists("B261219.BIN"));
    /* chip 0 not compared with anything: no date kept */
    CHECK(!exists("EECHECK.TXT"));

    /* 7 days after chip 0's copy, across the year end handled by days() */
    reboot();
    set_date(2026, 12, 23);
    CHECK_EQ(eebackup_poll(), 0);
    CHECK(exists("A261223.BIN"));

    /* unchanged a week later: nothing new */
    reboot();
    set_date(2026, 12, 31);
    CHECK_EQ(eebackup_poll(), 0);
    CHECK(!exists("A261231.BIN"));
    CHECK(!exists("B261231.BIN"));

    /* year boundary: 2027-01-02 is 2 days after the 12-31 check: not due */
    reboot();
    ee[5002] ^= 0x33;
    set_date(2027, 1, 2);
    reads = 0;
    CHECK_EQ(eebackup_poll(), 0);
    CHECK_EQ(reads, 0);
    CHECK(!exists("A270102.BIN"));
    /* 2027-01-07 is 7 days after it (15 after 12-23): change chip 0 */
    reboot();
    set_date(2027, 1, 7);
    CHECK_EQ(eebackup_poll(), 0);
    CHECK(exists("A270107.BIN"));

    /* once a boot: the date moving on in the same boot does nothing more */
    ee[5003] ^= 0x44;
    set_date(2027, 1, 20);
    CHECK_EQ(eebackup_poll(), 0);
    CHECK(!exists("A270120.BIN"));

    /* EECHECK.TXT not a date, or a date after today's (a wrong GPS date
     * once): the check is made, and the date written again */
    {
        static const char *const junk[] = { "hello\r\n", "270130\r\n" };   /* the second: 2 days after 01-28 */

        for (int i = 0; i < 2; i++) {
            char text[8] __attribute__((aligned(4)));

            memcpy(text, junk[i], 8);
            CHECK_EQ(fat_write(ic705_dir, "EECHECK.TXT", (const uint8_t *)text, 8, 0x5B87, 0), 0);
            reboot();
            set_date(2027, 1, 21 + 7 * i);
            reads = 0;
            CHECK_EQ(eebackup_poll(), 0);
            CHECK(reads > 0);
            CHECK_EQ(entry_date("EECHECK TXT"), (2027 - 1980) << 9 | 1 << 5 | (21 + 7 * i));
        }
    }

    /* a fresh card with the GPS date: the first copies (each chip read
     * twice) and nothing read again for the weekly check; its date kept */
    make_card();
    reboot();
    set_date(2027, 2, 1);
    reads = 0;
    CHECK_EQ(eebackup_poll(), 0);
    CHECK_EQ(reads, 4 * CHIP_SIZE / STRIPE);
    check_chip(0);
    check_chip(1);
    CHECK(exists("EEPROM.TXT"));
    CHECK(!exists("A270201.BIN"));
    CHECK(!exists("B270201.BIN"));
    CHECK_EQ(entry_date("EECHECK TXT"), (2027 - 1980) << 9 | 2 << 5 | 1);
    host_text_clear();
    eebackup_info();
    CHECK(host_text_has("A first copy just made, B first copy just made"));
    /* the next boots of that week: not read */
    reboot();
    set_date(2027, 2, 7);
    reads = 0;
    CHECK_EQ(eebackup_poll(), 0);
    CHECK_EQ(reads, 0);
    /* a week on: each chip read once and compared; EECHECK.TXT written
     * over it with a card error as its old cluster is given back: written,
     * so not "not written", the W line instead */
    reboot();
    set_date(2027, 2, 8);
    reads = 0;
    CHECK(fail_freeing(ic705_dir, "EECHECK.TXT"));
    host_text_clear();
    CHECK_EQ(eebackup_poll(), 0);
    CHECK(host_card_failed());
    CHECK(!host_text_has("not written"));
    CHECK(host_text_has("old space not freed; run a disk check"));
    host_card_fail_after(0, 0);
    CHECK_EQ(reads, 2 * CHIP_SIZE / STRIPE);
    CHECK_EQ(entry_date("EECHECK TXT"), (2027 - 1980) << 9 | 2 << 5 | 8);
    CHECK_EQ(heap_used, 0);

    /* the GPS date only after the first copies are made, the same boot:
     * not read again either */
    make_card();
    reboot();
    gps.time_ok = 0;
    reads = 0;
    CHECK_EQ(eebackup_poll(), 0);
    CHECK_EQ(reads, 4 * CHIP_SIZE / STRIPE);
    CHECK(!exists("EECHECK.TXT"));
    set_date(2027, 3, 1);
    CHECK_EQ(eebackup_poll(), 0);
    CHECK_EQ(reads, 4 * CHIP_SIZE / STRIPE);
    CHECK_EQ(entry_date("EECHECK TXT"), (2027 - 1980) << 9 | 3 << 5 | 1);
    /* one first copy made again (the other kept): only the kept one read */
    CHECK_EQ(fat_delete(ic705_dir, names[1]), 0);
    CHECK_EQ(fat_delete(ic705_dir, "EECHECK.TXT"), 0);
    reboot();
    reads = 0;
    CHECK_EQ(eebackup_poll(), 0);
    CHECK_EQ(reads, 3 * CHIP_SIZE / STRIPE);
    CHECK(exists("EECHECK.TXT"));
    CHECK_EQ(heap_used, 0);

    /* the first copies are still there and still the originals' size */
    CHECK(exists("EEPR705.BIN"));
    CHECK(exists("EEPR706.BIN"));
    CHECK_EQ(heap_used, 0);             /* the buffer given back each time */

    /* while the radio starts: nothing read, nothing decided */
    make_card();
    reboot();
    gps.time_ok = 0;
    eebackup_hold = 1;
    reads = 0;
    CHECK_EQ(eebackup_poll(), 1);
    CHECK_EQ(reads, 0);
    CHECK_EQ(done, 0);
    /* ... but not for ever: EEBACKUP_HOLD_MS after the start it goes on */
    host_rtos_ticks = EEBACKUP_HOLD_MS;
    CHECK_EQ(eebackup_poll(), 0);
    CHECK(exists("EEPR705.BIN"));
    eebackup_hold = 0;

    /* on the radio: a slice at a time, the rest of the time to the others */
    make_card();
    reboot();
    read_ms = 7;
    reads = 0;
    {
        int calls = 0, r, most = 0, idle = 0;

        do {
            int before = reads;

            r = eebackup_poll();
            calls++;
            if (reads - before > most)
                most = reads - before;
            if (reads == before)
                idle++;
            host_rtos_ticks++;          /* the remote task's vTaskDelay(1) */
        } while (r == 1 && calls < 100000);
        CHECK_EQ(r, 0);
        /* each slice: reads up to EEBACKUP_SLICE_MS, then stops */
        CHECK(most >= 1 && most * read_ms <= EEBACKUP_SLICE_MS + read_ms);
        CHECK(idle > 0);                /* calls in the gap read nothing */
        CHECK_EQ(reads, 4 * CHIP_SIZE / STRIPE);    /* two chips, twice */
        CHECK(calls > reads / 2);
    }
    check_chip(0);
    check_chip(1);
    CHECK_EQ(heap_used, 0);
    read_ms = 0;

    /* "info" while at work and after */
    make_card();
    reboot();
    read_ms = 7;
    CHECK_EQ(eebackup_poll(), 1);
    host_text_clear();
    eebackup_info();
    CHECK(host_text_has("reading EEPR705.BIN, pass 1"));
    while (eebackup_poll() == 1)
        host_rtos_ticks++;
    read_ms = 0;
    host_text_clear();
    eebackup_info();
    CHECK(host_text_has("EEPR705.BIN saved, EEPR706.BIN saved"));
    CHECK(host_text_has("took"));

    /* the chip changes between the two reads: nothing saved */
    make_card();
    reboot();
    reads = 0;
    flip_after = CHIP_SIZE / STRIPE + 10;   /* in the second read of chip 0 */
    flip_at = 64 * 2 * 20;              /* chip 0, a stripe the second read has not reached */
    CHECK(eebackup_poll() != 0);
    CHECK(host_text_has("differ"));
    CHECK(!exists("EEPR705.BIN"));
    CHECK(!exists("EEPR706.BIN"));
    CHECK(!exists("EEPROM.TXT"));
    CHECK_EQ(heap_used, 0);
    ee[flip_at] ^= 0x01;
    flip_after = -1;

    /* no room in the heap: nothing read or written, said once, tried
     * again a second later; then done */
    make_card();
    reboot();
    heap_fail = 1;
    reads = 0;
    CHECK_EQ(eebackup_poll(), 1);
    CHECK(host_text_has("no room"));
    host_text_clear();
    CHECK_EQ(eebackup_poll(), 1);
    CHECK(!host_text_has("no room"));
    CHECK_EQ(reads, 0);
    CHECK_EQ(heap_full, 0);             /* heap_room() asked first: never the hook */
    CHECK(!exists("EEPR705.BIN"));
    heap_fail = 0;
    CHECK_EQ(eebackup_poll(), 1);       /* within the second: not yet */
    CHECK_EQ(reads, 0);
    host_rtos_ticks += 1000;
    CHECK_EQ(eebackup_poll(), 0);
    check_chip(0);
    check_chip(1);
    CHECK_EQ(heap_used, 0);

    /* EEPROM.TXT only with both chips read this time: one copy made
     * again (the other kept) does not write it */
    CHECK_EQ(fat_delete(ic705_dir, "EEPROM.TXT"), 0);
    CHECK_EQ(fat_delete(ic705_dir, names[0]), 0);
    reboot();
    CHECK_EQ(eebackup_poll(), 0);
    CHECK(host_text_has("EEPR705.BIN saved"));
    CHECK(host_text_has("EEPR706.BIN kept"));
    CHECK(!exists("EEPROM.TXT"));
    check_chip(0);
    return check_done("eebackup");
}
