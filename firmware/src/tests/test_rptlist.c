/* The repeater in use into REPEATER.CSV and back (#263; app/rptlist.c),
 * on a FAT16 card image in RAM: no list yet; a list whose columns are in
 * the owner's own order, its comments and other columns kept; one already
 * there found with the best match first and changed in its place, never
 * doubled; a column missing said, nothing written; the line read again as
 * the directory reads it gives the radio the same shift and tone; lists
 * that are too long; the list before it kept; and the power cut after
 * every write. Made-up repeaters only. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/page_mem.c"
#include "radio.h"
#include "../app/csv_edit.c"
#undef DATE
#include "../app/rptlist.c"

uint32_t ic705_dir;
char *strstr(const char *h, const char *n);     /* the host's own */

static uint8_t image[16 << 20], kept[16 << 20];
static uint8_t back[256 * 1024] __attribute__((aligned(4)));
static uint8_t big[200 * 1024] __attribute__((aligned(4)));
static uint32_t dir;

static void make_card(void)
{
    uint32_t cluster;
    FILE *fp;

    if (system("rm -f rptlist.img; mkfs.vfat -C -F 16 rptlist.img 16384 >/dev/null") ||
        !(fp = fopen("rptlist.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &cluster), 0);
    ic705_dir = cluster;
    CHECK_EQ(sdp_file_dir(SDF_REPEATER, &dir), 0);
}

static void put_file(const char *t)
{
    static uint8_t a[4096] __attribute__((aligned(4)));

    strcpy((char *)a, t);
    CHECK_EQ(fat_done(fat_write(dir, REPEATER_FILE, a, (uint32_t)strlen(t), 0x5B87, 0)), 0);
}

static const char *read_back(const char *name)
{
    uint32_t cluster, size;

    back[0] = 0;
    if (fat_find_in(dir, name, 0, &cluster, &size))
        return 0;
    CHECK(size < sizeof back - 512);
    if (size)
        CHECK_EQ(fat_load(cluster, size, back, sizeof back), 0);
    back[size] = 0;
    return (char *)back;
}

static int run(void)
{
    for (int i = 0; i < 4000 && rptlist_state() == RPTL_BUSY; i++)
        rptlist_poll();
    return rptlist_state();
}

static int look(const struct rpt_save *s)
{
    CHECK_EQ(rptlist_look(s), 0);
    CHECK_EQ(rptlist_look(s), -1);              /* one at a time */
    return run();
}

static int write_it(const struct rpt_save *s, uint32_t line)
{
    CHECK_EQ(rptlist_write(s, line), 0);
    return run();
}

/* a made-up repeater as the radio has it: 146.940 -0.600, 100.0 Hz */
static struct rpt_save hill(void)
{
    struct rpt_save s = { .c = { .hz = 146940000, .mode = RADIO_FM, .dup = MEM_DUP_MINUS, .offset = 600000,
                                 .tmode = TONE_TONE }, .name = "Hill" };

    for (int i = 0; i < TONE_CTCSS_N; i++)
        if (tone_ctcss_dhz[i] == 1000)
            s.c.ctcss = (uint8_t)i;
    return s;
}

static const char *const mine =
    "# my own list\r\n"
    "\r\n"
    "Call,Output,Lat,Lon,Notes,PL,Mode,Input,DCS,Name\r\n"
    "K1ABC,146.940,45.0500,-75.0100,\"old, tall\",123.0,FM,146.340,,Town\r\n"
    "K1ABD,442.100,45.1000,-74.9000,x,,DMR,447.100,,Lake\r\n"
    "K1ABE,146.940,45.9000,-75.9000,far,100.0,FM,146.340,,Hill\r\n";

static void test_new_list(void)
{
    struct rpt_save s = hill();
    size_t used0 = host_heap_used;

    ic705_dir = 0;
    CHECK_EQ(look(&s), RPTL_NOCARD);
    make_card();
    CHECK_EQ(look(&s), RPTL_LOOKED);
    CHECK_EQ(rptlist_found()->line, 0);
    CHECK_EQ(write_it(&s, 0), RPTL_SAVED);
    CHECK_STR(read_back(REPEATER_FILE), "Frequency,Offset,Tone,DCS,Mode,Call,Name,Lat,Lon\r\n"
                                        "146.940,-0.600,100.0,,FM,,\"Hill\",,\r\n");
    CHECK(!read_back(REPEATER_OLD));
    /* the next: a code, a position, a shift up, 12.5 kHz steps, a name with a comma and quotes */
    s = (struct rpt_save){ .c = { .hz = 438662500, .mode = RADIO_FM, .dup = MEM_DUP_PLUS, .offset = 7600000,
                                  .tmode = TONE_DTCS, .dcs = 0023, .narrow = 1 },
                           .name = "Lake, \"new\"", .pos = 1, .lat_e7 = -451234567, .lon_e7 = 1234567 };
    CHECK_EQ(write_it(&s, 0), RPTL_SAVED);
    CHECK(strstr(read_back(REPEATER_FILE), "\r\n438.6625,+7.600,,023,NFM,,\"Lake, \"\"new\"\"\",-45.12345,0.12345\r\n") != 0);
    CHECK(strstr(read_back(REPEATER_OLD), "Hill") != 0);
    /* a split, kept as its shift; a D-STAR one, no tone */
    s = (struct rpt_save){ .c = { .hz = 145670000, .mode = RADIO_DV, .dup = MEM_DUP_SPLIT, .offset = 145070000 } };
    CHECK_EQ(write_it(&s, 0), RPTL_SAVED);
    CHECK(strstr(read_back(REPEATER_FILE), "\r\n145.670,-0.600,,,DSTAR,,,,\r\n") != 0);
    rptlist_done();
    CHECK_EQ(rptlist_state(), RPTL_IDLE);
    CHECK_EQ(host_heap_used, used0);
}

static void test_own_columns(void)
{
    struct rpt_save s = hill();
    const struct rpt_found *f = rptlist_found();
    char want[1024];

    make_card();
    put_file(mine);
    CHECK_EQ(look(&s), RPTL_LOOKED);            /* of two on 146.940 the one with this tone */
    CHECK_EQ(f->line, 6);
    CHECK_EQ(f->same, 1);
    CHECK_STR(f->name, "Hill");
    CHECK_STR(f->call, "K1ABE");
    CHECK_STR(f->text, "146.940 -0.600 100.0 FM");
    s.c.tmode = TONE_OFF;
    CHECK_EQ(look(&s), RPTL_LOOKED);            /* neither's tone: the first, and not the same */
    CHECK_EQ(f->line, 4);
    CHECK_EQ(f->same, 0);
    s = hill();
    s.c.hz = 146955000;
    CHECK_EQ(look(&s), RPTL_LOOKED);
    CHECK_EQ(f->line, 0);

    /* changed in its place: its call, notes and position stay */
    s = hill();
    s.c.offset = 1000000;
    s.name[0] = 0;
    CHECK_EQ(write_it(&s, 4), RPTL_SAVED);
    strcpy(want, mine);
    {
        char *p = strstr(want, "123.0,FM,146.340");

        memcpy(p, "100.0,FM,145.940", 16);
    }
    CHECK_STR(read_back(REPEATER_FILE), want);
    CHECK_STR(read_back(REPEATER_OLD), mine);

    /* a new one: its columns where the list has them */
    s = hill();
    s.c.hz = 147000000;
    s.c.dup = MEM_DUP_SIMPLEX;
    CHECK_EQ(write_it(&s, 0), RPTL_SAVED);
    CHECK(strstr(read_back(REPEATER_FILE), "\r\n,147.000,,,,100.0,FM,,,\"Hill\"\r\n") != 0);

    /* the line is not the one looked at any more: nothing written */
    CHECK_EQ(write_it(&s, 5), RPTL_ERROR);
    CHECK_EQ(write_it(&s, 99), RPTL_ERROR);
    CHECK(strstr(read_back(REPEATER_FILE), "K1ABD,442.100") != 0);
}

static void test_columns_missing(void)
{
    struct rpt_save s = hill();

    make_card();
    put_file("Freq,Lat,Lon,Name\n");
    CHECK_EQ(look(&s), RPTL_LOOKED);
    CHECK_EQ(write_it(&s, 0), RPTL_COLUMN);     /* its shift would be lost: said */
    CHECK_STR(rptlist_column(), "OFFSET");
    CHECK_STR(read_back(REPEATER_FILE), "Freq,Lat,Lon,Name\n");
    s.c.dup = MEM_DUP_SIMPLEX;
    CHECK_EQ(write_it(&s, 0), RPTL_COLUMN);
    CHECK_STR(rptlist_column(), "TONE");
    s.c.tmode = TONE_OFF;
    CHECK_EQ(write_it(&s, 0), RPTL_SAVED);      /* plain FM, simplex: nothing to lose */
    put_file("147.000,,\n");                    /* no header: no list the directory reads */
    CHECK_EQ(look(&s), RPTL_COLUMN);
    CHECK_STR(rptlist_column(), "LON");
    /* comments alone: the header after them */
    put_file("# nothing yet");
    s = hill();
    CHECK_EQ(write_it(&s, 0), RPTL_SAVED);
    CHECK_STR(read_back(REPEATER_FILE), "# nothing yet\r\nFrequency,Offset,Tone,DCS,Mode,Call,Name,Lat,Lon\r\n"
                                        "146.940,-0.600,100.0,,FM,,\"Hill\",,\r\n");
    /* a line longer than the directory reads is not cut short by us */
    {
        char t[600];
        int n = format(t, sizeof t, "Frequency,Lat,Lon,Offset,Tone,Mode,DCS,Name,Notes\n146.940,1,1,-0.600,100.0,FM,,Hill,");

        memset(t + n, 'x', 300);
        strcpy(t + n + 300, "\n");
        put_file(t);
        CHECK_EQ(look(&s), RPTL_LOOKED);
        CHECK_EQ(rptlist_found()->line, 2);
        CHECK_EQ(write_it(&s, 2), RPTL_BIG);
        CHECK_STR(read_back(REPEATER_FILE), t);
    }
}

/* the list's line to the radio, as RPT DIR gives it (the library's numbers) */
static void test_to_radio(void)
{
    struct sbx_rpt r = { .out_khz = 146940, .offset_khz = -600, .tone_dhz = 1000, .mode = SBX_RPT_FM, .name = "Hill" };
    struct rpt_save h = hill();
    struct mem_ch c;

    CHECK_EQ(rpt_mem_of(&r, &c), 0);
    CHECK(!memcmp(&c, &(struct mem_ch){ .hz = 146940000, .mode = RADIO_FM, .name = "Hill", .dup = h.c.dup,
                                        .tmode = h.c.tmode, .ctcss = h.c.ctcss, .offset = h.c.offset }, sizeof c));
    r.tone_dhz = 1001;                          /* no such tone here: left out, and said */
    CHECK_EQ(rpt_mem_of(&r, &c), 1);
    CHECK_EQ(c.tmode, TONE_OFF);
    CHECK_EQ(c.dup, MEM_DUP_MINUS);
    r.tone_dhz = 0;
    r.dcs = 23;
    r.offset_khz = 5000;
    r.mode = SBX_RPT_NFM;
    CHECK_EQ(rpt_mem_of(&r, &c), 0);
    CHECK_EQ(c.tmode, TONE_DTCS);
    CHECK_EQ(c.dcs, 0023);
    CHECK_EQ(c.dup, MEM_DUP_PLUS);
    CHECK_EQ(c.offset, 5000000);
    CHECK_EQ(c.narrow, 1);
    r.dcs = 99;
    CHECK_EQ(rpt_mem_of(&r, &c), 1);
    r.mode = SBX_RPT_DMR;                       /* its tone is none of FM's */
    CHECK_EQ(rpt_mem_of(&r, &c), 0);
    CHECK_EQ(c.tmode, TONE_OFF);
    CHECK_EQ(c.mode, RADIO_DMR);
    r.out_khz = 145787;                         /* 12.5 kHz channels: the list's three places cut them */
    CHECK_EQ(rpt_mem_of(&r, &c), 0);
    CHECK_EQ(c.hz, 145787500);
    r.out_khz = 0;
    CHECK_EQ(rpt_mem_of(&r, &c), -1);
    CHECK(rpt_mode_ok(RADIO_FM) && rpt_mode_ok(RADIO_DV) && !rpt_mode_ok(RADIO_USB) && !rpt_mode_ok(RADIO_AM));
}

static void test_big(void)
{
    struct rpt_save s = hill();
    int n = format((char *)big, sizeof big, "Frequency,Offset,Tone,DCS,Mode,Call,Name,Lat,Lon\n");

    for (int i = 0; i < 3000; i++)
        n += format((char *)big + n, (int)sizeof big - n, "442.%03d,+5.000,,,FM,,Made up %d,45.1,-75.1\n", i % 900, i);
    n += format((char *)big + n, (int)sizeof big - n, "146.940,-0.600,88.5,,FM,K1ABC,Hill,45.1,-75.1\n");
    make_card();
    CHECK_EQ(fat_done(fat_write(dir, REPEATER_FILE, big, (uint32_t)n, 0x5B87, 0)), 0);
    CHECK_EQ(look(&s), RPTL_LOOKED);
    CHECK_EQ(rptlist_found()->line, 3002);
    CHECK_EQ(write_it(&s, 3002), RPTL_SAVED);
    read_back(REPEATER_FILE);
    CHECK(!memcmp(back, big, (size_t)n - 47));  /* all before it byte for byte */
    CHECK(strstr((char *)back, "\n146.940,-0.600,100.0,,FM,K1ABC,\"Hill\",45.1,-75.1\r\n") != 0);
}

static void test_cut(void)
{
    struct rpt_save s = hill();
    static char was[2048], will[2048];
    int news = 0;
    long writes;

    make_card();
    put_file("older\n");
    CHECK_EQ(fat_rename(dir, REPEATER_FILE, REPEATER_OLD), 0);
    put_file(mine);
    strcpy(was, mine);
    memcpy(kept, image, sizeof image);
    host_card_writes();
    CHECK_EQ(write_it(&s, 4), RPTL_SAVED);
    writes = host_card_writes();
    strcpy(will, read_back(REPEATER_FILE));
    CHECK(writes > 8);
    for (long w = 0; w <= writes; w++) {
        memcpy(image, kept, sizeof image);
        host_card(image, sizeof image);
        CHECK_EQ(fat_mount(), 0);
        host_card_cut_after(w);
        write_it(&s, 4);
        host_card(image, sizeof image);
        CHECK_EQ(fat_mount(), 0);
        CHECK_EQ(look(&s), RPTL_LOOKED);        /* the next start's first reading */
        read_back(REPEATER_FILE);
        news += !strcmp((char *)back, will);
        CHECK(!strcmp((char *)back, was) || !strcmp((char *)back, will));
    }
    CHECK(news >= 1 && news < writes);
}

int main(void)
{
    test_new_list();
    test_own_columns();
    test_columns_missing();
    test_to_radio();
    test_big();
    test_cut();
    return check_done("test_rptlist");
}
