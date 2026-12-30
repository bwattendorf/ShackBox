/* CODEPLUG.BIN on the card (app/cp_card.c), on a FAT16 card image in RAM
 * with 512-byte clusters (so a file spans many) and the library's PC
 * build (its reader, shackbox_codeplug.h): the Rust golden card file
 * (crates/codeplug/tests/golden/own.bin, made-up data) copied to
 * \SHACKBOX\CONFIG and read back through the card, block by block, as the
 * radio reads it; each refusal as docs/CODEPLUG.md words it; the CRC
 * checked once a file, a part a turn; lookups far into the file from the
 * chain's kept places, not its start. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#define CP_CARD_MARKS 4                 /* few kept places: a 17-cluster file has a step of 5 */
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/cp_card.c"

static uint8_t image[16 << 20];
static uint8_t golden[64 * 512] __attribute__((aligned(4)));
static uint8_t file[64 * 512] __attribute__((aligned(4)));
static uint32_t golden_n;
static uint32_t config_dir;
static uint16_t when = 0x5B87;          /* a FAT date: each write a new one */

/* the card, read as host.c does, counted; a sector may be made to fail */
static uint32_t sd_reads, fail_sector = 0xFFFFFFFF;

int sd_read(uint32_t sector, uint32_t count, void *buffer)
{
    for (uint32_t i = 0; i < count; i++)
        if (sector + i == fail_sector)
            return E_CARD;
    memcpy(buffer, image + (size_t)sector * 512, (size_t)count * 512);
    sd_reads += count;
    return 0;
}

int card_open(void)
{
    return 1;
}

static void folder(uint32_t in, const char *name, uint32_t *cluster)
{
    CHECK_EQ(fat_mkdir(in, name, 0x5B87, 0, cluster), 0);
}

static void make_card(void)
{
    uint32_t shack;
    FILE *fp;

    if (system("rm -f cp_card.img; mkfs.vfat -C -F 16 -s 1 cp_card.img 16384 >/dev/null") ||
        !(fp = fopen("cp_card.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(v.spc, 1u);                /* 512-byte clusters */
    folder(0, "IC-705", &ic705_dir);
    folder(0, SDP_NEW_HOME, &shack);
    folder(shack, SDP_D_CONFIG, &config_dir);
    CHECK_EQ(sdp_new_dir(SDP_CONFIG, &shack), 0);
    CHECK_EQ(shack, config_dir);
}

static void put(const uint8_t *data, uint32_t n)
{
    memcpy(file, data, n);
    CHECK_EQ(fat_done(fat_write(config_dir, CODEPLUG_FILE, file, n, when++, 0)), 0);
}

/* the remote task's turns, the clock moved past the look's wait each */
static int turns(int n)
{
    for (int i = 0; i < n; i++) {
        host_rtos_ticks += CP_CARD_LOOK_MS + 1;
        cp_card_poll();
    }
    return cp_card_state();
}

/* a header's CRC made right again after a change (as the builder's) */
static void fix_crc(uint8_t *b, uint32_t n)
{
    uint32_t c;

    memset(b + 12, 0, 4);
    c = crc32(b, n);
    memcpy(b + 12, &c, 4);
}

int main(void)
{
    FILE *fp = fopen(CP_GOLDEN, "rb");
    uint8_t bad[sizeof golden] __attribute__((aligned(4)));
    struct sbx_cp_channel c;
    struct sbx_cp_person p;
    uint32_t before;
    size_t heap0;

    if (!fp) {
        CHECK(!"the golden card file " CP_GOLDEN);
        return 1;
    }
    golden_n = (uint32_t)fread(golden, 1, sizeof golden, fp);
    fclose(fp);
    CHECK(golden_n == 17 * 512);
    CHECK(sbx_cp_size() <= CP_CARD_MEM);        /* the work area fits */
    make_card();
    heap0 = host_heap_used;

    /* no file: nothing, and the reader none (no heap taken) */
    CHECK_EQ(turns(1), CPC_NONE);
    CHECK(!cp_card_reader());
    CHECK_STR(cp_card_why_text(), "");
    CHECK_EQ(host_heap_used, heap0);

    /* the golden: opened, then checked a part a turn (17 blocks: one turn
     * of CP_CARD_CHECK_BLOCKS), then ready */
    put(golden, golden_n);
    CHECK_EQ(turns(1), CPC_CHECKING);
    CHECK(!cp_card_reader());           /* not used before the check */
    CHECK(cp_card_percent() < 100);
    CHECK_EQ(turns(1), CPC_READY);
    CHECK_EQ(cp_card_percent(), 100);
    CHECK(cp_card_reader() != 0);
    CHECK_EQ(host_heap_used, heap0);    /* nothing from the heap: the reader's buffers are its own */
    CHECK_EQ(cp_card_count(SBX_CP_S_CHANNELS), 15u);
    CHECK(cp_card_count(SBX_CP_S_PEOPLE) > 0);

    /* read through the card as from the file: the C interface's test's answers */
    CHECK_EQ(sbx_cp_channel(cp_card_reader(), 4, &c), 1);
    CHECK_STR(c.name, "Q1RPT REF");
    CHECK(c.rx_hz == 145130000u && c.tx_hz == 144530000u);
    CHECK_EQ(sbx_cp_person_by_id(cp_card_reader(), SBX_CP_ID_NXDN, 12345, &p), 1);
    CHECK_STR(p.call, "Q1BBB");
    CHECK_EQ(sbx_cp_person_by_call(cp_card_reader(), "Q2CCC", &p), 1);
    CHECK_EQ(p.p25, 1234567u);

    /* a block far into the file, then one near its start, then far again:
     * each found from the kept place before it, never by walking the
     * chain from its start (17 clusters, a place every 5: at most 4 FAT
     * entries walked, all in one FAT sector) */
    {
        uint8_t b[512];

        cache_valid = 0;
        sd_reads = 0;
        CHECK_EQ(cp_read(0, 16, b), 1);
        CHECK(!memcmp(b, golden + 16 * 512, 512));
        CHECK(sd_reads <= 2);           /* the FAT sector and the block */
        CHECK_EQ(cp_read(0, 1, b), 1);
        CHECK(!memcmp(b, golden + 512, 512));
        CHECK_EQ(cp_read(0, 12, b), 1);
        CHECK(!memcmp(b, golden + 12 * 512, 512));
        CHECK(sd_reads <= 4);           /* the FAT sector stays cached */
        CHECK_EQ(cp_read(0, 17, b), 0); /* past the end */
    }

    /* the same file looked at again: not checked again (nothing read but
     * the folders' sectors) */
    sd_reads = 0;
    CHECK_EQ(turns(3), CPC_READY);
    CHECK(sd_reads < 3 * 6);

    /* damaged (one bit, the CRC as the header says): refused, as worded */
    memcpy(bad, golden, golden_n);
    bad[golden_n - 3] ^= 1;
    put(bad, golden_n);
    CHECK_EQ(turns(1), CPC_CHECKING);
    CHECK_EQ(turns(1), CPC_BAD);
    CHECK_EQ(cp_card_why(), SBX_CP_BAD_CRC);
    CHECK_STR(cp_card_why_text(), "code plug damaged (CRC)");
    CHECK(!cp_card_reader());
    sd_reads = 0;
    CHECK_EQ(turns(2), CPC_BAD);        /* that file is not checked again */
    CHECK(sd_reads < 2 * 6);

    /* not a code plug */
    memcpy(bad, golden, golden_n);
    bad[0] = 'X';
    put(bad, golden_n);
    CHECK_EQ(turns(1), CPC_BAD);
    CHECK_STR(cp_card_why_text(), "not a code plug file");

    /* from a newer builder (its CRC right: the version alone refuses it) */
    memcpy(bad, golden, golden_n);
    bad[4] = 2;
    fix_crc(bad, golden_n);
    put(bad, golden_n);
    CHECK_EQ(turns(1), CPC_BAD);
    CHECK_STR(cp_card_why_text(), "code plug from a newer builder");

    /* cut short: the header's blocks are not the file's */
    put(golden, golden_n - 512);
    CHECK_EQ(turns(1), CPC_BAD);
    CHECK_STR(cp_card_why_text(), "code plug damaged (sizes)");

    /* a block the card cannot read: refused, and tried again later (the
     * file not taken as bad for good) */
    put(golden, golden_n);
    {
        uint32_t cl, sz, st;

        CHECK_EQ(fat_find_stamp(config_dir, CODEPLUG_FILE, 0, &cl, &sz, &st), 0);
        fail_sector = cluster_lba(cl);  /* its first block */
    }
    CHECK_EQ(turns(1), CPC_BAD);
    CHECK_STR(cp_card_why_text(), "card read error");
    fail_sector = 0xFFFFFFFF;
    CHECK_EQ(turns(2), CPC_READY);

    /* the same bytes written again (a new last write): checked again */
    put(golden, golden_n);
    CHECK_EQ(turns(1), CPC_CHECKING);
    CHECK_EQ(turns(1), CPC_READY);

    /* put just wrote one (remote/transfer.c): the old let go of at once,
     * the new looked at the next poll, no wait; the same place, length and
     * time are not taken for the same file */
    host_rtos_ticks += 1;
    cp_card_poll();
    CHECK_EQ(cp_card_state(), CPC_READY);
    memcpy(bad, golden, golden_n);
    bad[golden_n - 3] ^= 1;
    fix_crc(bad, golden_n);
    when--;
    put(bad, golden_n);
    cp_card_rescan();
    CHECK(!cp_card_reader());
    CHECK_EQ(cp_card_count(SBX_CP_S_CHANNELS), 0u);
    cp_card_poll();
    CHECK_EQ(cp_card_state(), CPC_CHECKING);
    cp_card_poll();
    CHECK_EQ(cp_card_state(), CPC_READY);
    CHECK_EQ(crc, cp_le32(bad + 12));

    /* gone: nothing; the reader none */
    CHECK_EQ(fat_delete(config_dir, CODEPLUG_FILE), 0);
    before = sd_reads;
    CHECK_EQ(turns(1), CPC_NONE);
    CHECK(!cp_card_reader());
    CHECK(sd_reads > before);
    CHECK_EQ(host_heap_used, heap0);    /* still nothing from the heap */

    /* looked at no more often than CP_CARD_LOOK_MS */
    sd_reads = 0;
    host_rtos_ticks += 1;
    cp_card_poll();
    CHECK_EQ(sd_reads, 0u);

    return check_done("cp_card");
}
