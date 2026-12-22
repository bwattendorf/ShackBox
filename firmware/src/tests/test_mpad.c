/* mpad.c: the memo pad's list, MPAD.CSV's text both ways, and the file on
 * a FAT16 card image in RAM (as test_memory.c) */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "fat_fail.h"
#include "../app/memory.c"
#include "../app/mpad.c"

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static struct mpad_memo got[MPAD_N];

static int has(const char *hay, const char *needle)
{
    for (; *hay; hay++)
        if (!strncmp(hay, needle, strlen(needle)))
            return 1;
    return 0;
}

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f mpad.img; mkfs.vfat -C -F 16 mpad.img 16384 >/dev/null") ||
        !(fp = fopen("mpad.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK(v.spc * 512 <= sizeof zeros);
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

/* newest first; the oldest out when full */
static void test_push(void)
{
    struct mpad_memo l[MPAD_N], m;
    int n = 0;

    memset(l, 0, sizeof l);
    for (int i = 0; i < MPAD_N + 3; i++) {
        m = (struct mpad_memo){ 7000000u + (uint32_t)i * 1000u, RADIO_CW };
        n = mpad_push(l, n, &m);
    }
    CHECK_EQ(n, MPAD_N);
    CHECK_EQ(l[0].hz, 7012000u);        /* the last written */
    CHECK_EQ(l[MPAD_N - 1].hz, 7003000u);       /* the first three gone */
    m = (struct mpad_memo){ 146520000u, RADIO_FM };
    CHECK_EQ(mpad_push(l, 0, &m), 1);
    CHECK_EQ(l[0].hz, 146520000u);
}

/* the pad itself: WRITE, the same twice, CLEAR */
static void test_pad(void)
{
    struct mpad_memo m;
    uint32_t seq;

    mpad_clear();
    CHECK_EQ(mpad_count(), 0);
    CHECK_EQ(mpad_get(0, &m), 0);
    seq = mpad_seq();
    CHECK_EQ(mpad_write(14074000u, RADIO_USB), 1);
    CHECK(mpad_seq() != seq);
    CHECK_EQ(mpad_write(14074000u, RADIO_USB), 0);      /* the newest already */
    CHECK_EQ(mpad_write(14074000u, RADIO_CW), 1);       /* another mode: a new one */
    CHECK_EQ(mpad_write(0, RADIO_USB), 0);
    CHECK_EQ(mpad_count(), 2);
    CHECK_EQ(mpad_get(0, &m), 1);
    CHECK_EQ(m.mode, RADIO_CW);
    CHECK_EQ(mpad_get(1, &m), 1);
    CHECK_EQ(m.mode, RADIO_USB);
    CHECK_EQ(mpad_get(2, &m), 0);
    CHECK_EQ(mpad_get(-1, &m), 0);
    mpad_clear();
    CHECK_EQ(mpad_count(), 0);
}

static void test_parse(void)
{
    int bad = -1;
    int n = mpad_parse("# a comment\r\n"
                       "FREQUENCY,MODE\r\n"
                       "7.074000,USB\r\n"
                       "  146.52 , fm \n"                 /* spaces, case, LF only */
                       "145230000,FM\r\n"                 /* Hz */
                       "\r\n"
                       "146.52,XX\r\n"                    /* bad: mode */
                       "abc,FM\r\n"                       /* bad: frequency */
                       "146.52\r\n"                       /* bad: no mode */
                       "146.52,FM,name\r\n",              /* bad: a third field */
                       got, &bad);

    CHECK_EQ(n, 3);
    CHECK_EQ(bad, 4);
    CHECK_EQ(got[0].hz, 7074000u);
    CHECK_EQ(got[0].mode, RADIO_USB);
    CHECK_EQ(got[1].hz, 146520000u);
    CHECK_EQ(got[1].mode, RADIO_FM);
    CHECK_EQ(got[2].hz, 145230000u);
    CHECK_EQ(got[3].hz, 0u);
    CHECK_EQ(mpad_parse("", got, &bad), 0);
    CHECK_EQ(bad, 0);
    /* more than MPAD_N lines: the newest MPAD_N, the rest dropped */
    {
        static char t[(MPAD_N + 5) * 24];
        int k = 0;

        for (int i = 0; i < MPAD_N + 5; i++)
            k += format(t + k, sizeof t - k, "%d,CW\r\n", 7000000 + i);
        CHECK_EQ(mpad_parse(t, got, 0), MPAD_N);
        CHECK_EQ(got[0].hz, 7000000u);
        CHECK_EQ(got[MPAD_N - 1].hz, 7000000u + MPAD_N - 1);
    }
}

static void test_round_trip(void)
{
    struct mpad_memo a[MPAD_N];
    static char t[MPAD_N * 40 + 512];
    int n;

    memset(a, 0, sizeof a);
    a[0] = (struct mpad_memo){ 7074000, RADIO_USB };
    a[1] = (struct mpad_memo){ 1000000000, RADIO_AM };
    a[2] = (struct mpad_memo){ 146520000, RADIO_FM };
    n = mpad_format(t, sizeof t, a, 3);
    CHECK(n > 0);
    CHECK(has(t, "FREQUENCY,MODE\r\n7.074000,USB\r\n1000.000000,AM\r\n146.520000,FM\r\n"));
    CHECK_EQ(mpad_parse(t, got, 0), 3);
    CHECK(!memcmp(a, got, sizeof a));
    /* all ten, the longest mode's name: fits the file's buffer */
    for (int i = 0; i < MPAD_N; i++)
        a[i] = (struct mpad_memo){ 470000000 + (uint32_t)i, RADIO_NXDN48 };
    CHECK(mpad_format(mpad_text, sizeof mpad_text, a, MPAD_N) > 0);
    CHECK_EQ(mpad_format(t, 120, a, MPAD_N), -1);       /* too small: -1, not a cut file */
}

/* a change goes to the card a while after it, and comes back at a start */
static void test_card(void)
{
    struct mpad_memo out;
    uint32_t cluster, size;

    make_card();
    mpad_clear();
    mpad_card_read = mpad_unsaved = 0;
    mpad_load();                        /* no file yet */
    CHECK_EQ(fat_find_in(ic705_dir, MPAD_FILE, 0, &cluster, &size), E_NOFILE);
    mpad_write(162550000u, RADIO_FM);
    mpad_write(3573000u, RADIO_USB);
    mpad_poll();                        /* too soon */
    CHECK(fat_find_in(ic705_dir, MPAD_FILE, 0, &cluster, &size) != 0);
    host_rtos_ticks += MPAD_SAVE_DELAY;
    mpad_poll();
    CHECK_EQ(fat_find_in(ic705_dir, MPAD_FILE, 0, &cluster, &size), 0);

    memset(memos, 0, sizeof memos);     /* as after a restart */
    memos_n = 0;
    mpad_card_read = 0;
    mpad_load();
    CHECK_EQ(mpad_count(), 2);
    CHECK_EQ(mpad_get(0, &out), 1);
    CHECK_EQ(out.hz, 3573000u);         /* the newest still first */
    CHECK_EQ(mpad_get(1, &out), 1);
    CHECK_EQ(out.hz, 162550000u);

    mpad_clear();                       /* cleared: the file holds none */
    mpad_flush();
    memos_n = 5;
    mpad_load();
    CHECK_EQ(mpad_count(), 0);

    /* a card error as the old file's clusters are given back: the file
     * is written, so not "again in a while" */
    mpad_write(7074000u, RADIO_USB);
    CHECK(fail_freeing(ic705_dir, MPAD_FILE));
    host_text_clear();
    host_rtos_ticks += MPAD_SAVE_DELAY;
    mpad_poll();
    CHECK(host_card_failed());
    CHECK(host_text_has("old space not freed; run a disk check"));
    CHECK(!host_text_has(MPAD_FILE));
    CHECK_EQ(mpad_unsaved, 0);
    memos_n = 0;
    mpad_load();
    CHECK_EQ(mpad_count(), 1);
    CHECK_EQ(mpad_get(0, &out), 1);
    CHECK_EQ(out.hz, 7074000u);
    host_card_fail_after(0, 0);
}

int main(void)
{
    test_push();
    test_pad();
    test_parse();
    test_round_trip();
    test_card();
    return check_done("test_mpad");
}
