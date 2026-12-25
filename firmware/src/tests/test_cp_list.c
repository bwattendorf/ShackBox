/* The CODE PLUG page's lists (app/cp_list.c), on the Rust golden card file
 * own.bin (made-up data: Q1/Q2 calls, 999xxxx IDs, positions at sea) on a
 * FAT16 card image, through the library's PC build: the zones then a
 * zone's channels, every channel paged, a site's channels, the callsign
 * search paged, the channels nearest a position, one channel whole; the
 * GUI task's questions never reading the card; one question at a time; a
 * question dropped when the page closes. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/cp_card.c"
#include "../app/cp_list.c"

static uint8_t image[16 << 20];
static uint8_t file[64 * 512] __attribute__((aligned(4)));
static uint32_t config_dir, sd_reads;
static uint16_t when = 0x5B87;
static void (*on_read)(void);           /* the GUI task's turn, in the middle of the card's */

int sd_read(uint32_t sector, uint32_t count, void *buffer)
{
    memcpy(buffer, image + (size_t)sector * 512, (size_t)count * 512);
    sd_reads += count;
    if (on_read)
        on_read();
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

    if (system("rm -f cp_list.img; mkfs.vfat -C -F 16 cp_list.img 16384 >/dev/null") ||
        !(fp = fopen("cp_list.img", "rb"))) {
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

/* @a asked, the remote task's turn, the answer taken: its state */
static int get(const struct cp_ask *a, struct cp_list *l)
{
    int s;

    memset(l, 0, sizeof *l);
    CHECK_EQ(cp_list_ask(a), 0);
    CHECK_EQ(cp_list_state(), CPL_BUSY);
    cp_list_poll();
    s = cp_list_state();
    if (s == CPL_DONE)
        CHECK_EQ(cp_list_take(l), 0);
    else
        cp_list_cancel();
    CHECK_EQ(cp_list_state(), CPL_IDLE);
    return s;
}

/* @w somewhere in @s */
static int has(const char *s, const char *w)
{
    for (int n = (int)strlen(w); *s; s++)
        if (!strncmp(s, w, (unsigned)n))
            return 1;
    return 0;
}

static void let_go(void)
{
    on_read = 0;
    cp_list_one_cancel();
}

static void ask_other(void)
{
    struct sbx_cp_channel o;

    let_go();
    CHECK_EQ(cp_list_one(2, &o), CPL_BUSY);
}

static int has_ch(const struct cp_list *l, int ch)
{
    for (int i = 0; i < l->n; i++)
        if (l->row[i].what == CPR_CHANNEL && l->row[i].ch == ch)
            return 1;
    return 0;
}

static void rows_text(void)
{
    struct sbx_cp_channel c;
    char t[CP_LIST_TEXT];

    memset(&c, 0, sizeof c);
    c.ch = 1;
    c.mode = RADIO_FM;
    c.rx_hz = 146940000;
    c.tx_hz = 146340000;
    strcpy(c.name, "Q1RPT FM");
    cp_list_channel_text(&c, t, sizeof t);
    CHECK_STR(t, "  1 Q1RPT FM         146.9400 FM     -0.600");
    c.tx_hz = 151940000;                /* +5 MHz */
    cp_list_channel_text(&c, t, sizeof t);
    CHECK_STR(t, "  1 Q1RPT FM         146.9400 FM     +5.000");
    c.tx_hz = c.rx_hz;                  /* simplex: nothing after the mode */
    cp_list_channel_text(&c, t, sizeof t);
    CHECK_STR(t, "  1 Q1RPT FM         146.9400 FM");
    c.tx_hz = 0;                        /* TX off */
    cp_list_channel_text(&c, t, sizeof t);
    CHECK_STR(t, "  1 Q1RPT FM         146.9400 FM     RX only");
    c.tx_hz = c.rx_hz;
    c.flags = SBX_CP_FLAG_TX_OFF;
    cp_list_channel_text(&c, t, sizeof t);
    CHECK_STR(t, "  1 Q1RPT FM         146.9400 FM     RX only");
    c.flags = 0;
    c.ch = 213;
    c.mode = RADIO_DMR;
    c.rx_hz = 442012500;
    c.tx_hz = 147000000;                /* past a shift: a split */
    strcpy(c.name, "A name of sixteen");
    cp_list_channel_text(&c, t, sizeof t);
    CHECK_STR(t, "213 A name of sixteen 442.0125 DMR    split 147.0000");
    CHECK_STR(cp_list_mode_name(RADIO_NXDN48), "NXDN-N");
    CHECK_STR(cp_list_mode_name(99), "?");
}

int main(void)
{
    struct cp_ask a;
    struct cp_list l;
    struct sbx_cp_channel c;
    uint32_t n;

    rows_text();
    make_card();

    /* no code plug: said, nothing read */
    host_rtos_ticks += CP_CARD_LOOK_MS + 1;
    cp_card_poll();
    memset(&a, 0, sizeof a);
    a.kind = CPL_ZONES;
    CHECK_EQ(get(&a, &l), CPL_NOPLUG);

    put(CP_GOLDEN_DIR "/own.bin");

    /* the GUI task's question reads nothing; one at a time */
    sd_reads = 0;
    CHECK_EQ(cp_list_ask(&a), 0);
    CHECK_EQ(cp_list_ask(&a), -1);
    CHECK_EQ(cp_list_take(&l), -1);
    CHECK_EQ(sd_reads, 0u);
    cp_list_poll();
    n = sd_reads;
    CHECK(n > 0 && n < 16);             /* a handful of blocks */
    CHECK_EQ(cp_list_state(), CPL_DONE);
    CHECK_EQ(cp_list_take_channel(&c), -1);     /* not a channel's answer */
    CHECK_EQ(cp_list_take(&l), 0);

    /* the zones: "all channels" first, then each with its count */
    CHECK_EQ(l.n, 4);
    CHECK_EQ(l.total, 4u);
    CHECK_EQ(l.more, 0);
    CHECK_EQ(l.row[0].what, CPR_ALL);
    CHECK_STR(l.row[0].text, "* (15)");
    CHECK_EQ(l.row[1].what, CPR_ZONE);
    CHECK_STR(l.row[1].text, "Test Site (4)");
    CHECK_STR(l.row[2].text, "Digital (4)");
    CHECK_STR(l.row[3].text, "Simplex (2)");
    CHECK_EQ(l.row[3].ch, 2);

    /* a zone's channels, in its order, a mode each */
    a.kind = CPL_ZONE;
    a.index = l.row[1].ch;
    CHECK_EQ(get(&a, &l), CPL_DONE);
    CHECK_STR(l.title, "Test Site");
    CHECK_EQ(l.n, 4);
    CHECK_EQ(l.total, 4u);
    CHECK_EQ(l.row[0].ch, 1);
    CHECK_EQ(l.row[3].ch, 4);
    CHECK_STR(l.row[0].text, "  1 Q1RPT FM         146.9400 FM     -0.600");
    CHECK(has(l.row[1].text, "442.0125 DMR    +5.000") != 0);
    a.index = 2;                        /* Simplex: 10 and 13 */
    CHECK_EQ(get(&a, &l), CPL_DONE);
    CHECK_EQ(l.n, 2);
    CHECK(has_ch(&l, 10) && has_ch(&l, 13));
    a.index = 9;                        /* no such zone */
    CHECK_EQ(get(&a, &l), CPL_FAULT);

    /* every channel, paged */
    a.kind = CPL_ALL;
    a.skip = 0;
    CHECK_EQ(get(&a, &l), CPL_DONE);
    CHECK_EQ(l.n, CP_LIST_ROWS);
    CHECK_EQ(l.total, 15u);
    CHECK_EQ(l.more, 1);
    CHECK_EQ(l.row[0].ch, 1);
    a.skip = CP_LIST_ROWS;
    CHECK_EQ(get(&a, &l), CPL_DONE);
    CHECK_EQ(l.n, 15 - CP_LIST_ROWS);
    CHECK_EQ(l.more, 0);
    CHECK(has_ch(&l, 11) && has_ch(&l, 12));
    for (int i = 0; i < l.n; i++)
        if (l.row[i].ch == 11)
            CHECK(has(l.row[i].text, "162.5500 WFM    RX only") != 0);

    /* a site: its modes */
    memset(&a, 0, sizeof a);
    a.kind = CPL_SITE;
    strcpy(a.text, "Q1RPT");
    CHECK_EQ(get(&a, &l), CPL_DONE);
    CHECK_STR(l.title, "Q1RPT");
    CHECK_EQ(l.n, 4);
    CHECK(has_ch(&l, 1) && has_ch(&l, 2) && has_ch(&l, 3) && has_ch(&l, 4));
    strcpy(a.text, "Q9ZZZ");
    CHECK_EQ(get(&a, &l), CPL_DONE);
    CHECK_EQ(l.n, 0);
    CHECK_EQ(l.more, 0);

    /* the callsign search: by prefix, paged */
    memset(&a, 0, sizeof a);
    a.kind = CPL_CALLS;
    strcpy(a.text, "Q1");
    CHECK_EQ(get(&a, &l), CPL_DONE);
    CHECK_EQ(l.n, 2);
    CHECK_EQ(l.more, 0);
    CHECK_EQ(l.row[0].what, CPR_PERSON);
    CHECK(has(l.row[0].text, "Q1AAA") != 0 && has(l.row[0].text, "Alpha Tester, Testville") != 0);
    CHECK(has(l.row[0].text, "9990001") != 0);
    CHECK(has(l.row[1].text, "Q1BBB") != 0);
    strcpy(a.text, "Q2C");
    CHECK_EQ(get(&a, &l), CPL_DONE);
    CHECK_EQ(l.n, 1);
    CHECK(has(l.row[0].text, "Q2CCC") != 0 && has(l.row[0].text, "P25 1234567") != 0);
    strcpy(a.text, "Q");
    a.skip = 2;
    CHECK_EQ(get(&a, &l), CPL_DONE);
    CHECK_EQ(l.n, 2);
    CHECK(has(l.row[0].text, "Q2CCC") != 0 && has(l.row[1].text, "Q2DDD") != 0);
    strcpy(a.text, "X");
    a.skip = 0;
    CHECK_EQ(get(&a, &l), CPL_DONE);
    CHECK_EQ(l.n, 0);

    /* the nearest channels to a made-up position: the site there first */
    memset(&a, 0, sizeof a);
    a.kind = CPL_NEAR;
    a.lat_e6 = 10500000;
    a.lon_e6 = -30250000;
    CHECK_EQ(get(&a, &l), CPL_DONE);
    CHECK_EQ(l.total, 7u);              /* the channels with a position */
    CHECK_EQ(l.n, 7);
    CHECK(has_ch(&l, 1) && has_ch(&l, 4) && has_ch(&l, 5) && has_ch(&l, 8));
    CHECK(strncmp(l.row[0].text, "   0 km ", 8) == 0);
    CHECK(l.row[0].ch >= 1 && l.row[0].ch <= 4);
    CHECK(has(l.row[6].text, "433.4750 M17") != 0);    /* Q4M17, the furthest */
    a.skip = 4;
    CHECK_EQ(get(&a, &l), CPL_DONE);
    CHECK_EQ(l.n, 3);
    CHECK_EQ(l.row[0].ch, 5);           /* Q2YSF, after Q1RPT's four */

    /* one channel whole */
    memset(&a, 0, sizeof a);
    a.kind = CPL_CHANNEL;
    a.index = 12;
    CHECK_EQ(cp_list_ask(&a), 0);
    cp_list_poll();
    CHECK_EQ(cp_list_state(), CPL_DONE);
    CHECK_EQ(cp_list_take(&l), -1);
    CHECK_EQ(cp_list_take_channel(&c), 0);
    CHECK_EQ(c.rx_hz, 150000000u);
    CHECK_EQ(c.mode, RADIO_FM);
    CHECK_STR(c.name, "Out of band");
    a.index = 99;
    CHECK_EQ(cp_list_ask(&a), 0);
    cp_list_poll();
    CHECK_EQ(cp_list_state(), CPL_FAULT);
    cp_list_cancel();

    /* one channel by its number, for the one to come back to after a start
     * (cp_tune.h): beside the page's questions, once each */
    {
        struct sbx_cp_channel o, keep;

        memset(&o, 0, sizeof o);
        CHECK_EQ(cp_list_one(12, &o), CPL_BUSY);
        a.kind = CPL_ZONES;
        CHECK_EQ(cp_list_ask(&a), 0);           /* the page asks meanwhile */
        CHECK_EQ(cp_list_one(12, &o), CPL_BUSY);
        CHECK_EQ(o.ch, 0);
        cp_list_poll();
        CHECK_EQ(cp_list_state(), CPL_DONE);
        CHECK_EQ(cp_list_take(&l), 0);
        CHECK_EQ(l.kind, CPL_ZONES);
        CHECK_EQ(cp_list_one(12, &o), CPL_DONE);
        CHECK_EQ(o.ch, 12);
        CHECK_EQ(memcmp(&o, &c, sizeof o), 0);  /* the channel as the list gives it */
        CHECK_EQ(cp_list_one(99, &o), CPL_BUSY);
        cp_list_poll();
        keep = o;
        CHECK_EQ(cp_list_one(99, &o), CPL_FAULT);       /* not in it */
        CHECK_EQ(memcmp(&o, &keep, sizeof o), 0);
        CHECK_EQ(cp_list_one(1, &o), CPL_BUSY);
        cp_list_one_cancel();
        cp_list_poll();
        on_read = let_go;               /* let go while the card is read */
        CHECK_EQ(cp_list_one(13, &o), CPL_BUSY);
        cp_list_poll();
        CHECK(!on_read);
        CHECK_EQ(cp_list_one(13, &o), CPL_BUSY);        /* asked anew, not that answer */
        cp_list_one_cancel();
        cp_list_poll();
        on_read = ask_other;            /* and another asked for then: never 13 as 2 */
        CHECK_EQ(cp_list_one(13, &o), CPL_BUSY);
        cp_list_poll();
        CHECK(!on_read);
        CHECK_EQ(cp_list_one(2, &o), CPL_BUSY);
        cp_list_poll();
        CHECK_EQ(cp_list_one(2, &o), CPL_DONE);
        CHECK_EQ(o.ch, 2);
        CHECK_EQ(cp_list_one(2, &o), CPL_BUSY); /* asked again: its own answer */
        cp_list_poll();
        CHECK_EQ(cp_list_one(3, &o), CPL_BUSY); /* another's answer never taken for it */
        cp_list_poll();
        CHECK_EQ(cp_list_one(3, &o), CPL_DONE);
        CHECK_EQ(o.ch, 3);
        CHECK_EQ(o.tx_rule, SBX_CP_RULE_ALWAYS);
        CHECK_EQ(cp_list_one(1, &o), CPL_BUSY);
        cp_list_poll();
        CHECK_EQ(cp_list_one(1, &o), CPL_DONE);
        CHECK_EQ(o.tx_rule, SBX_CP_RULE_FREE);
    }

    /* the page closed with a question under way: nothing comes; a new
     * question gets its own answer */
    memset(&a, 0, sizeof a);
    a.kind = CPL_ZONES;
    CHECK_EQ(cp_list_ask(&a), 0);
    cp_list_cancel();
    cp_list_poll();
    CHECK_EQ(cp_list_state(), CPL_IDLE);
    a.kind = CPL_ALL;
    CHECK_EQ(get(&a, &l), CPL_DONE);
    CHECK_EQ(l.kind, CPL_ALL);

    /* the code plug gone: said */
    CHECK_EQ(fat_delete(config_dir, CODEPLUG_FILE), 0);
    host_rtos_ticks += CP_CARD_LOOK_MS + 1;
    cp_card_poll();
    CHECK_EQ(get(&a, &l), CPL_NOPLUG);
    CHECK_EQ(cp_list_one(1, &c), CPL_BUSY);
    cp_list_poll();
    CHECK_EQ(cp_list_one(1, &c), CPL_NOPLUG);

    return check_done("cp_list");
}
