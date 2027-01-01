/* The repeater directory by GPS (rptdir.c, rptdir_file.c): the filters'
 * steps; a repeater to the radio's mode and frequency (as far as the radio
 * goes: no offset, no tone) and to a MEMORY channel; the row texts; a file
 * cut into lines whatever its pieces; and REPEATER.CSV read from a FAT16
 * card image in RAM a few sectors a turn, with a stand-in for the
 * library's directory (its own tests are shackbox-modes' crates/repeaters):
 * no card, no file, an empty one, a long one over many turns, a cancel,
 * no heap. Made-up repeaters and positions only. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/page_mem.c"
#include "radio.h"
#include "shackbox_rptdir.h"

/* ---- the library's directory, a stand-in: each line "khz,name" kept
 * (up to 16, in the order read; the real one keeps the nearest), a line
 * starting '#' or empty is the header or nothing, anything else an error */
static int fake_begun, fake_lines, fake_errors, fake_n;
static int32_t fake_lat, fake_lon;
static uint32_t fake_km, fake_band, fake_mode;
static int fake_course, fake_cone;
static struct sbx_rpt fake_r[16];

int sbx_rptdir_begin(int32_t lat_e7, int32_t lon_e7, uint32_t max_km, uint32_t band_mask, uint32_t mode_mask,
                     int course_deg, int cone_deg)
{
    if (lat_e7 > 900000000 || lat_e7 < -900000000)
        return -1;
    fake_begun++;
    fake_lat = lat_e7;
    fake_lon = lon_e7;
    fake_km = max_km;
    fake_band = band_mask;
    fake_mode = mode_mask;
    fake_course = course_deg;
    fake_cone = cone_deg;
    fake_lines = fake_errors = fake_n = 0;
    return 0;
}

void sbx_rptdir_line(const char *s, int n)
{
    uint32_t khz = 0;
    int i = 0, k = 0;

    fake_lines++;
    if (!n || s[0] == '#')
        return;
    while (i < n && s[i] >= '0' && s[i] <= '9')
        khz = khz * 10 + (uint32_t)(s[i++] - '0');
    if (!khz || i >= n || s[i] != ',') {
        fake_errors++;
        return;
    }
    if (fake_n >= 16)
        return;
    memset(&fake_r[fake_n], 0, sizeof fake_r[0]);
    fake_r[fake_n].out_khz = khz;
    fake_r[fake_n].dist_m = (uint32_t)fake_n * 1000;
    for (i++; i < n && k < 24; i++)
        fake_r[fake_n].name[k++] = s[i];
    fake_n++;
}

int sbx_rptdir_count(void)
{
    return fake_n;
}

int sbx_rptdir_get(int i, struct sbx_rpt *out)
{
    if (i < 0 || i >= fake_n)
        return -1;
    *out = fake_r[i];
    return 0;
}

void sbx_rptdir_stats(int *lines, int *errors)
{
    *lines = fake_lines;
    *errors = fake_errors;
}

#include "../app/rptdir.c"
#include "../app/rptdir_file.c"

/* ------------------------------------------------------------ the logic */

static int covers(uint32_t hz)
{
    return hz >= 30000 && hz <= 470000000;
}

static void test_filters(void)
{
    CHECK_EQ(rptdir_range_km(0), 25);
    CHECK_EQ(rptdir_range_km(3), 250);
    CHECK_EQ(rptdir_range_km(4), 0);            /* any */
    CHECK_EQ(rptdir_range_km(9), 25);
    CHECK_EQ(rptdir_band_mask(0), 0);
    CHECK_EQ(rptdir_band_mask(1), SBX_RPT_BAND_2M);
    CHECK_EQ(rptdir_band_mask(2), SBX_RPT_BAND_70CM);
    CHECK_STR(rptdir_band_name(1), "2 m");
    CHECK_STR(rptdir_band_name(-1), "All");
    CHECK_EQ(rptdir_moved(450000000, -750000000, 450000000, -750000000), 0);
    CHECK_EQ(rptdir_moved(450000000, -750000000, 450099999, -749900001), 0);
    CHECK_EQ(rptdir_moved(450000000, -750000000, 450100000, -750000000), 1);
    CHECK_EQ(rptdir_moved(450000000, -750000000, 450000000, -750100000), 1);
    CHECK_EQ(rptdir_moved(-900000000, -1800000000, 900000000, 1800000000), 1);
}

static void test_tune(void)
{
    struct sbx_rpt r;
    uint32_t hz = 7;
    int mode = -7;

    memset(&r, 0, sizeof r);
    r.out_khz = 146940;
    r.offset_khz = -600;
    r.tone_dhz = 1000;
    r.mode = SBX_RPT_FM;
    CHECK_EQ(rptdir_tune(&r, covers, &hz, &mode), 0);
    CHECK_EQ(hz, 146940000);
    CHECK_EQ(mode, RADIO_FM);
    r.mode = SBX_RPT_DV;
    CHECK_EQ(rptdir_tune(&r, covers, &hz, &mode), 0);
    CHECK_EQ(mode, RADIO_DV);
    r.out_khz = 1282500;                        /* 23 cm: not this radio's */
    hz = 7;
    CHECK_EQ(rptdir_tune(&r, covers, &hz, &mode), -1);
    CHECK_EQ(hz, 7);
    r.out_khz = 0;
    CHECK_EQ(rptdir_tune(&r, 0, &hz, &mode), -1);
    r.out_khz = 4294968;                        /* past 32 bits in Hz */
    CHECK_EQ(rptdir_tune(&r, 0, &hz, &mode), -1);
    CHECK_EQ(rptdir_radio_mode(SBX_RPT_NFM), RADIO_FM);
    CHECK_EQ(rptdir_radio_mode(SBX_RPT_DMR), RADIO_DMR);
    CHECK_EQ(rptdir_radio_mode(SBX_RPT_YSF), RADIO_YSF);
    CHECK_EQ(rptdir_radio_mode(SBX_RPT_P25), RADIO_P25);
    CHECK_EQ(rptdir_radio_mode(SBX_RPT_NXDN), RADIO_NXDN48);
    CHECK_EQ(rptdir_radio_mode(SBX_RPT_M17), RADIO_M17);
    CHECK_EQ(rptdir_radio_mode(SBX_RPT_OTHER), RADIO_FM);
    CHECK_EQ(rptdir_radio_mode(99), RADIO_FM);
    CHECK_STR(rptdir_mode_name(SBX_RPT_YSF), "YSF");
    CHECK_STR(rptdir_mode_name(SBX_RPT_OTHER), "?");
    CHECK_STR(rptdir_mode_name(-1), "?");
}

static void test_texts(void)
{
    char t[24];

    rptdir_freq_text(t, sizeof t, 146940);
    CHECK_STR(t, "146.940");
    rptdir_freq_text(t, sizeof t, 51005);
    CHECK_STR(t, "51.005");
    rptdir_offset_text(t, sizeof t, -600);
    CHECK_STR(t, "-0.600");
    rptdir_offset_text(t, sizeof t, 5000);
    CHECK_STR(t, "+5.000");
    rptdir_offset_text(t, sizeof t, 0);
    CHECK_STR(t, "");
    rptdir_tone_text(t, sizeof t, 1000, 0);
    CHECK_STR(t, "100.0");
    rptdir_tone_text(t, sizeof t, 885, 0);
    CHECK_STR(t, "88.5");
    rptdir_tone_text(t, sizeof t, 0, 23);
    CHECK_STR(t, "D023");
    rptdir_tone_text(t, sizeof t, 0, 0);
    CHECK_STR(t, "");
    rptdir_dist_text(t, sizeof t, 850);
    CHECK_STR(t, "850 m");
    rptdir_dist_text(t, sizeof t, 2449);
    CHECK_STR(t, "2.4 km");
    rptdir_dist_text(t, sizeof t, 99999);
    CHECK_STR(t, "99.9 km");
    rptdir_dist_text(t, sizeof t, 120400);
    CHECK_STR(t, "120 km");
    CHECK_STR(rptdir_compass(0), "N");
    CHECK_STR(rptdir_compass(22), "N");
    CHECK_STR(rptdir_compass(23), "NE");
    CHECK_STR(rptdir_compass(180), "S");
    CHECK_STR(rptdir_compass(337), "NW");
    CHECK_STR(rptdir_compass(338), "N");
    CHECK_STR(rptdir_compass(-90), "W");
    CHECK_STR(rptdir_compass(720), "N");

    {
        struct sbx_rpt r;
        char row[64];

        memset(&r, 0, sizeof r);
        r.out_khz = 146940;
        r.offset_khz = -600;
        r.tone_dhz = 1000;
        r.dist_m = 2449;
        r.bearing = 45;
        memcpy(r.call, "K1ABC", 6);
        memcpy(r.name, "Hill", 5);
        rptdir_row(row, sizeof row, &r);
        CHECK_STR(row, "146.940 -0.600 100.0 FM   2.4 km  NE K1ABC Hill");
        r.call[0] = 0;
        r.offset_khz = 0;
        r.tone_dhz = 0;
        r.mode = SBX_RPT_DMR;
        r.dist_m = 120400;
        r.bearing = 270;
        rptdir_row(row, sizeof row, &r);
        CHECK_STR(row, "146.940              DMR  120 km  W  Hill");
        r.name[0] = 0;
        rptdir_row(row, sizeof row, &r);
        CHECK_STR(row, "146.940              DMR  120 km  W");
        memcpy(r.name, "A name long enough to fill", 25);
        rptdir_row(row, 20, &r);              /* cut, still ended */
        CHECK_STR(row, "146.940");
    }
}

static void test_mem(void)
{
    struct sbx_rpt r;
    struct mem_ch c;

    memset(&r, 0, sizeof r);
    r.out_khz = 442100;
    r.mode = SBX_RPT_DMR;
    memcpy(r.call, "K1ABC", 6);
    memcpy(r.name, "Hill, North", 12);
    CHECK_EQ(rptdir_mem_of(&r, &c), 0);
    CHECK_EQ(c.hz, 442100000);
    CHECK_EQ(c.mode, RADIO_DMR);
    CHECK_STR(c.name, "K1ABC Hill  Nort");    /* the comma gone, cut to MEM_NAME */
    r.name[0] = 0;
    CHECK_EQ(rptdir_mem_of(&r, &c), 0);
    CHECK_STR(c.name, "K1ABC");
    r.call[0] = 0;
    memcpy(r.name, "Town", 5);
    CHECK_EQ(rptdir_mem_of(&r, &c), 0);
    CHECK_STR(c.name, "Town");
    r.out_khz = 0;
    CHECK_EQ(rptdir_mem_of(&r, &c), -1);
    CHECK_EQ(c.hz, 0);

    /* no position in the list: no distance and no direction */
    memset(&r, 0, sizeof r);
    r.out_khz = 146940;
    r.dist_m = SBX_RPT_NO_DIST;
    strcpy(r.name, "Hill");
    {
        char t[96];

        rptdir_row(t, sizeof t, &r);
        CHECK(strlen(t) > 4 && !strcmp(t + strlen(t) - 4, "Hill"));
        for (const char *p = t; *p; p++)
            CHECK(*p != 'k' && *p != 'N');
    }
    /* the 12.5 kHz channels the list's kHz cut */
    CHECK_EQ(rptdir_hz(145787), 145787500);
    CHECK_EQ(rptdir_hz(438662), 438662500);
    CHECK_EQ(rptdir_hz(146940), 146940000);
    CHECK_EQ(rptdir_hz(145800), 145800000);
}

static char got[8][RPTDIR_LINE + 1];
static int got_n[8], n_got;

static void keep(const char *s, int n)
{
    if (n_got < 8) {
        memcpy(got[n_got], s, (unsigned)n);
        got[n_got][n] = 0;
        got_n[n_got] = n;
    }
    n_got++;
}

static void test_lines(void)
{
    static const char text[] = "a,b\r\n\nccc\r\nlast";
    struct rptdir_lines l;
    static char longl[600];

    /* every split of the text gives the same lines */
    for (int cut = 0; cut <= (int)sizeof text - 1; cut++) {
        n_got = 0;
        rptdir_lines_init(&l);
        rptdir_lines_feed(&l, text, cut, keep);
        rptdir_lines_feed(&l, text + cut, (int)sizeof text - 1 - cut, keep);
        rptdir_lines_end(&l, keep);
        CHECK_EQ(n_got, 4);
        CHECK_STR(got[0], "a,b");
        CHECK_STR(got[1], "");
        CHECK_STR(got[2], "ccc");
        CHECK_STR(got[3], "last");
        CHECK_EQ(l.lines, 4);
    }
    /* one at a time; a line ending the text gives no empty one after it */
    n_got = 0;
    rptdir_lines_init(&l);
    for (int i = 0; i < 5; i++)
        rptdir_lines_feed(&l, &"x\ny\n"[i], i < 4 ? 1 : 0, keep);
    rptdir_lines_end(&l, keep);
    CHECK_EQ(n_got, 2);
    CHECK_STR(got[1], "y");
    /* a long line given cut to RPTDIR_LINE, the next one whole */
    memset(longl, 'z', sizeof longl);
    longl[sizeof longl - 3] = '\n';
    longl[sizeof longl - 2] = 'q';
    longl[sizeof longl - 1] = '\n';
    n_got = 0;
    rptdir_lines_init(&l);
    rptdir_lines_feed(&l, longl, sizeof longl, keep);
    rptdir_lines_end(&l, keep);
    CHECK_EQ(n_got, 2);
    CHECK_EQ(got_n[0], RPTDIR_LINE);
    CHECK_STR(got[1], "q");
}

/* ------------------------------------------------------------ the card */

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f rptdir.img; mkfs.vfat -C -F 16 rptdir.img 16384 >/dev/null") ||
        !(fp = fopen("rptdir.img", "rb"))) {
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

static uint8_t text[64 * 1024] __attribute__((aligned(4)));

static void put_file(int n)
{
    CHECK_EQ(fat_done(fat_write(ic705_dir, REPEATER_FILE, text, (uint32_t)n, 0x5B87, 0)), 0);
}

static const struct rptdir_ask here = { 450000000, -750000000, 50, SBX_RPT_BAND_2M, 30, RPTDIR_CONE };

/* asked and run to the end: the state, *@turns the remote task's turns */
static int run(int *turns)
{
    int n = 0;

    CHECK_EQ(rptdir_file_ask(&here), 0);
    while (rptdir_file_state() == RD_BUSY && n < 1000) {
        rptdir_file_poll();
        n++;
    }
    if (turns)
        *turns = n;
    return rptdir_file_state();
}

static void test_card(void)
{
    struct rptdir_answer a;
    size_t used0 = host_heap_used;
    int turns, n = 0;

    /* no card */
    ic705_dir = 0;
    CHECK_EQ(run(0), RD_NOCARD);
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(rptdir_file_take(&a), -1);

    make_card();
    CHECK_EQ(run(0), RD_NOFILE);
    CHECK_EQ(host_heap_used, used0);
    put_file(0);
    CHECK_EQ(run(0), RD_EMPTY);

    /* three repeaters, a header, a bad line, no newline at the end */
    n = format((char *)text, sizeof text, "#out,name\r\n146940,Hill\r\nbad line\r\n442100,Town\r\n145230,Lake");
    put_file(n);
    CHECK_EQ(run(&turns), RD_DONE);
    CHECK_EQ(turns, 2);                         /* found, then read */
    CHECK_EQ(fake_lat, here.lat_e7);            /* what was asked, to the library */
    CHECK_EQ(fake_lon, here.lon_e7);
    CHECK_EQ(fake_km, 50);
    CHECK_EQ(fake_band, SBX_RPT_BAND_2M);
    CHECK_EQ(fake_mode, 0);
    CHECK_EQ(fake_course, 30);
    CHECK_EQ(fake_cone, RPTDIR_CONE);
    CHECK(host_heap_used > used0);              /* the answer waits in the job's memory */
    CHECK_EQ(rptdir_file_take(&a), 0);
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(rptdir_file_state(), RD_IDLE);
    CHECK_EQ(a.n, 3);
    CHECK_EQ(a.r[0].out_khz, 146940);
    CHECK_STR(a.r[1].name, "Town");
    CHECK_STR(a.r[2].name, "Lake");
    CHECK_EQ(a.lines, 5);
    CHECK_EQ(a.errors, 1);
    CHECK_EQ(a.bytes, (uint32_t)n);
    CHECK_EQ(rptdir_file_take(&a), -1);

    /* a long list: over many turns, a few sectors each; 16 kept */
    n = 0;
    for (int i = 0; n < (int)sizeof text - 64; i++)
        n += format((char *)text + n, (int)sizeof text - n, "%u,Repeater number %d\n", 144000u + (unsigned)i % 4000, i);
    put_file(n);
    CHECK_EQ(run(&turns), RD_DONE);
    CHECK_EQ(turns, 1 + (n + RPTDIR_SECTORS * 512 - 1) / (RPTDIR_SECTORS * 512));
    CHECK_EQ(rptdir_file_take(&a), 0);
    CHECK_EQ(a.n, RPTDIR_N);
    CHECK_EQ(a.errors, 0);
    CHECK_STR(a.r[15].name, "Repeater number 15");

    /* asked again while busy: refused; cancelled: stopped at the next
     * turn, its memory given back */
    CHECK_EQ(rptdir_file_ask(&here), 0);
    rptdir_file_poll();
    rptdir_file_poll();
    CHECK_EQ(rptdir_file_state(), RD_BUSY);
    CHECK_EQ(rptdir_file_ask(&here), -1);
    rptdir_file_cancel();
    CHECK_EQ(rptdir_file_state(), RD_BUSY);
    rptdir_file_poll();
    CHECK_EQ(rptdir_file_state(), RD_IDLE);
    CHECK_EQ(host_heap_used, used0);

    /* an answer never taken: given back at a cancel, or replaced at the next ask */
    CHECK_EQ(run(0), RD_DONE);
    rptdir_file_cancel();
    CHECK_EQ(rptdir_file_state(), RD_IDLE);
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(run(0), RD_DONE);
    CHECK_EQ(run(0), RD_DONE);
    rptdir_file_cancel();
    CHECK_EQ(host_heap_used, used0);

    /* a position the library refuses */
    {
        struct rptdir_ask bad = here;

        bad.lat_e7 = 950000000;
        CHECK_EQ(rptdir_file_ask(&bad), 0);
        while (rptdir_file_state() == RD_BUSY)
            rptdir_file_poll();
        CHECK_EQ(rptdir_file_state(), RD_NOPOS);
        CHECK_EQ(host_heap_used, used0);
    }

    /* no heap for the job: said, nothing kept */
    host_heap_largest = 1024;
    CHECK_EQ(rptdir_file_ask(&here), 0);
    CHECK_EQ(rptdir_file_state(), RD_NOMEM);
    host_heap_largest = (size_t)-1;
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(run(0), RD_DONE);
    rptdir_file_cancel();

    /* the job's memory: a few KB, only while asked */
    CHECK(sizeof(struct job) < 16 * 1024);
}

int main(void)
{
    test_filters();
    test_tune();
    test_texts();
    test_mem();
    test_lines();
    test_card();
    return check_done("test_rptdir");
}
