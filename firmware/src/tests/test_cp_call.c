/* Who is calling, from the code plug (app/cp_call.c), on the Rust golden
 * card files (made-up data) on a FAT16 card image, through the library's
 * PC build: the order (the code plug's own contact, then the station, by
 * DMR, NXDN or P25 ID; by callsign for D-STAR, YSF and M17), a talk
 * group's name, IDS.BIN as before without a code plug that has people,
 * the GUI task's questions never reading the card, and a question the
 * remote task has not answered in CP_CALL_WAIT_MS given up on. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/cp_card.c"
#include "../app/cp_call.c"

static uint8_t image[16 << 20];
static uint8_t file[64 * 512] __attribute__((aligned(4)));
static uint32_t config_dir, sd_reads;
static uint16_t when = 0x5B87;

int sd_read(uint32_t sector, uint32_t count, void *buffer)
{
    memcpy(buffer, image + (size_t)sector * 512, (size_t)count * 512);
    sd_reads += count;
    return 0;
}

int card_open(void)
{
    return 1;
}

static void make_card(void)
{
    uint32_t shack;
    FILE *fp;

    if (system("rm -f cp_call.img; mkfs.vfat -C -F 16 cp_call.img 16384 >/dev/null") ||
        !(fp = fopen("cp_call.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &ic705_dir), 0);
    CHECK_EQ(fat_mkdir(0, SDP_NEW_HOME, 0x5B87, 0, &shack), 0);
    CHECK_EQ(fat_mkdir(shack, SDP_D_CONFIG, 0x5B87, 0, &config_dir), 0);
}

/* @path (a golden) as CODEPLUG.BIN, then the remote task's turns until it is ready */
static void put(const char *path)
{
    FILE *fp = fopen(path, "rb");
    uint32_t n, g0 = cp_card_gen();

    CHECK(fp != 0);
    if (!fp)
        exit(1);
    n = (uint32_t)fread(file, 1, sizeof file, fp);
    fclose(fp);
    CHECK_EQ(fat_done(fat_write(config_dir, CODEPLUG_FILE, file, n, when++, 0)), 0);
    for (int i = 0; i < 4 && cp_card_gen() == g0; i++) {
        host_rtos_ticks += CP_CARD_LOOK_MS + 1;
        cp_card_poll();
    }
    CHECK_EQ(cp_card_state(), CPC_READY);
}

/* asked, answered at the remote task's next turn */
static int answer(int mode, uint32_t id, const char *call, struct cp_who *w)
{
    int r = cp_call_get(mode, id, call, w);

    if (r == CPW_WAIT) {
        cp_call_poll();
        r = cp_call_get(mode, id, call, w);
    }
    return r;
}

int main(void)
{
    struct cp_who w;
    char name[17];
    uint32_t n;

    make_card();

    /* no code plug: IDS.BIN as before, nothing asked */
    host_rtos_ticks += CP_CARD_LOOK_MS + 1;
    cp_card_poll();
    CHECK_EQ(cp_card_state(), CPC_NONE);
    CHECK_EQ(cp_call_get(RADIO_DMR, 9990001, 0, &w), CPW_IDS);
    CHECK_EQ(cp_call_get(RADIO_DV, 0, "Q1AAA", &w), CPW_IDS);
    CHECK_EQ(cp_call_tg(RADIO_DMR, 9, name), 0);

    put(CP_GOLDEN_DIR "/own.bin");
    CHECK(cp_card_count(SBX_CP_S_PEOPLE) > 0);

    /* the GUI task's question reads nothing: it waits for the remote task */
    sd_reads = 0;
    CHECK_EQ(cp_call_get(RADIO_DMR, 9990001, 0, &w), CPW_WAIT);
    CHECK_EQ(cp_call_get(RADIO_DMR, 9990001, 0, &w), CPW_WAIT);
    CHECK_EQ(sd_reads, 0u);
    cp_call_poll();
    n = sd_reads;
    CHECK(n > 0 && n < 16);             /* a handful of blocks */

    /* DMR 9990001: the code plug's private contact "Q1AAA" first, the
     * station's name and place with it */
    CHECK_EQ(cp_call_get(RADIO_DMR, 9990001, 0, &w), CPW_YES);
    CHECK_STR(w.call, "Q1AAA");
    CHECK_STR(w.name, "Alpha Tester");
    CHECK_STR(w.place, "Testville, TS, Testland");
    sd_reads = 0;
    CHECK_EQ(cp_call_get(RADIO_DMR, 9990001, 0, &w), CPW_YES);   /* kept: not read again */
    cp_call_poll();
    CHECK_EQ(sd_reads, 0u);

    /* the station alone (its other DMR ID, no contact) */
    CHECK_EQ(answer(RADIO_DMR, 9990004, 0, &w), CPW_YES);
    CHECK_STR(w.call, "Q1AAA");
    /* NXDN (either rate) and P25 by their IDs */
    CHECK_EQ(answer(RADIO_NXDN96, 12345, 0, &w), CPW_YES);
    CHECK_STR(w.call, "Q1BBB");
    CHECK_STR(w.name, "Bravo Tester");
    CHECK_EQ(answer(RADIO_NXDN48, 12345, 0, &w), CPW_YES);
    CHECK_STR(w.call, "Q1BBB");
    CHECK_EQ(answer(RADIO_P25, 1234567, 0, &w), CPW_YES);
    CHECK_STR(w.call, "Q2CCC");
    CHECK_STR(w.place, "Otherton, OT, Testland");
    /* the ID kinds are apart: a DMR ID is not an NXDN one */
    CHECK_EQ(answer(RADIO_DMR, 12345, 0, &w), CPW_NO);
    /* not in it: the call's own words (the code plug has people: not IDS.BIN) */
    CHECK_EQ(answer(RADIO_DMR, 1, 0, &w), CPW_NO);

    /* by callsign, as sent (lower case, blanks after), then without a suffix */
    CHECK_EQ(answer(RADIO_DV, 0, "q2ccc   ", &w), CPW_YES);
    CHECK_STR(w.call, "Q2CCC");
    CHECK_STR(w.name, "Charlie Tester");
    CHECK_EQ(answer(RADIO_YSF, 0, "Q1BBB-7", &w), CPW_YES);
    CHECK_STR(w.call, "Q1BBB");
    CHECK_EQ(answer(RADIO_M17, 0, "Q2CCC/P", &w), CPW_YES);
    CHECK_STR(w.call, "Q2CCC");
    CHECK_EQ(answer(RADIO_DV, 0, "Q9ZZZ", &w), CPW_NO);
    CHECK_EQ(cp_call_get(RADIO_DV, 0, "", &w), CPW_NO);

    /* a heard talk group's name, from the code plug's destinations */
    CHECK_EQ(cp_call_tg(RADIO_DMR, 9, name), 0);        /* asked */
    cp_call_poll();
    CHECK_EQ(cp_call_tg(RADIO_DMR, 9, name), 1);
    CHECK_STR(name, "Local 9");
    cp_call_tg(RADIO_P25, 10200, name);
    cp_call_tg(RADIO_NXDN48, 65000, name);
    cp_call_poll();
    CHECK_EQ(cp_call_tg(RADIO_P25, 10200, name), 1);
    CHECK_STR(name, "P25 Tac 2");
    CHECK_EQ(cp_call_tg(RADIO_NXDN48, 65000, name), 1);
    CHECK_STR(name, "NX Test");
    cp_call_tg(RADIO_DMR, 9990001, name);              /* a private contact is not a group */
    cp_call_poll();
    CHECK_EQ(cp_call_tg(RADIO_DMR, 9990001, name), 0);

    /* not answered in CP_CALL_WAIT_MS (the remote task busy): given up on,
     * then the answer when it comes */
    CHECK_EQ(cp_call_get(RADIO_DMR, 9990002, 0, &w), CPW_WAIT);
    host_rtos_ticks += CP_CALL_WAIT_MS + 1;
    CHECK_EQ(cp_call_get(RADIO_DMR, 9990002, 0, &w), CPW_NO);
    cp_call_poll();
    CHECK_EQ(cp_call_get(RADIO_DMR, 9990002, 0, &w), CPW_YES);
    CHECK_STR(w.call, "Q1AAA");

    /* more questions than slots: the oldest goes, asked again later */
    for (uint32_t i = 0; i < CP_CALL_N + 2; i++)
        cp_call_get(RADIO_DMR, 100 + i, 0, &w);
    cp_call_poll();
    CHECK_EQ(cp_call_get(RADIO_DMR, 9990001, 0, &w), CPW_WAIT);

    /* a code plug with no people (a CHIRP import's): IDS.BIN as before
     * for the stations; what the last one answered is not kept */
    CHECK_EQ(answer(RADIO_P25, 1234567, 0, &w), CPW_YES);
    put(CP_GOLDEN_DIR "/chirp.bin");
    CHECK_EQ(cp_card_count(SBX_CP_S_PEOPLE), 0u);
    CHECK_EQ(cp_call_get(RADIO_P25, 1234567, 0, &w), CPW_WAIT);
    cp_call_poll();
    CHECK_EQ(cp_call_get(RADIO_P25, 1234567, 0, &w), CPW_IDS);
    CHECK_EQ(answer(RADIO_DMR, 9990001, 0, &w), CPW_IDS);
    CHECK_EQ(answer(RADIO_DV, 0, "Q2CCC", &w), CPW_IDS);

    /* the code plug back: asked again, found again */
    put(CP_GOLDEN_DIR "/own.bin");
    CHECK_EQ(answer(RADIO_P25, 1234567, 0, &w), CPW_YES);
    CHECK_STR(w.call, "Q2CCC");

    return check_done("cp_call");
}
