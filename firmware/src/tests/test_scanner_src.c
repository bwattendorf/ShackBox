/* SCAN > SCANNER's SOURCE (#261; app/scanner_sets.c, scanner.c's bands and
 * groups, scanner_file.c's ADD): the built-in sets inside the receiver's
 * ranges and out of cellular for every region, and what each is made of; a
 * band typed and read back; a band of hundreds scanned through, a lockout
 * and a skip in it; the memories' groups; groups all on; SOURCE in the
 * settings; why a list with two weather channels hears little else; and a
 * channel added to SCANNER.CSV on a card image, never one twice, never one
 * the scanner would not read. Made-up channels beside the published ones. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/page_mem.c"
#include "radio.h"
#include "settings.h"
#include "../app/csv_edit.c"
#undef DATE
#include "../app/scanner.c"
#include "../app/scanner_sets.c"
#include "../app/scanner_log.c"
#undef LOG_TAG
#include "../app/scanner_file.c"

uint32_t ic705_dir;
int card_open(void) { return ic705_dir ? 0 : -1; }

/* radio_band.c's rule on an IC-705 (200-400 MHz open there, not here) */
int radio_can_tune(uint32_t hz) { return hz >= 30000 && hz < 470000000; }

static struct scanner_list list;
static struct scanner sc;
static uint32_t now, at_hz, open_hz[4];
static uint32_t ms_on[4], ms_else;
static int at_mode, tunes, bad_tunes;

static int is_open(uint32_t hz)
{
    for (int i = 0; i < 4; i++)
        if (hz && open_hz[i] == hz)
            return 1;
    return 0;
}

static void start(void)
{
    scanner_init(&sc, &list, &list.cfg);
    memset(open_hz, 0, sizeof open_hz);
    memset(ms_on, 0, sizeof ms_on);
    now = 1000;
    tunes = bad_tunes = 0;
    ms_else = at_hz = 0;
    scanner_start(&sc, now);
}

static void run(uint32_t ms)
{
    for (uint32_t end = now + ms; now < end; now += 10) {
        uint32_t hz;
        int mode, k;

        if (scanner_poll(&sc, now, at_hz, is_open(at_hz), &hz, &mode) & SCNR_EV_TUNE) {
            at_hz = hz;
            at_mode = mode;
            tunes++;
            bad_tunes += !scanner_rx_range(hz) || !scanner_mode_ok(mode);
        }
        for (k = 0; k < 4 && open_hz[k] != at_hz; k++)
            ;
        *(k < 4 ? &ms_on[k] : &ms_else) += 10;
    }
}

static int has(uint32_t hz)
{
    for (int i = 0; i < list.n; i++)
        if (hz_at(&list, i) == hz)
            return 1;
    return 0;
}

static void test_sets(void)
{
    for (int plan = 0; plan < 3; plan++)
        for (int set = 0; set < SCNR_SET_N; set++) {
            int n = scanner_set_list(&list, set, plan, radio_can_tune);

            CHECK_EQ(n > 0, scanner_set_name(set, plan) != 0);
            CHECK_EQ(n, list.n);
            CHECK(list.n_groups <= SCNR_GROUPS);
            for (int i = 0; i < n; i++) {
                uint32_t hz = hz_at(&list, i);
                int mode = mode_at(&list, i), twice = 0;

                CHECK(scanner_rx_range(hz) && radio_can_tune(hz));
                CHECK_EQ(mode, set == SCNR_SET_AIR ? RADIO_AM : RADIO_FM);
                for (int k = 0; k < i; k++)
                    twice += hz_at(&list, k) == hz;
                CHECK_EQ(twice, 0);
            }
        }
    /* by region */
    CHECK(scanner_set_name(SCNR_SET_WX, SCNR_PLAN_AMERICAS) != 0);
    CHECK(!scanner_set_name(SCNR_SET_WX, SCNR_PLAN_EUROPE));
    CHECK(!scanner_set_name(SCNR_SET_FRS, SCNR_PLAN_JAPAN));
    CHECK(!scanner_set_name(SCNR_SET_PMR, SCNR_PLAN_AMERICAS));
    CHECK(!scanner_set_name(99, 0) && !scanner_set_name(-1, 0) && !scanner_set_name(0, 9));
    /* the plans' own channels are there */
    CHECK_EQ(scanner_set_list(&list, SCNR_SET_WX, SCNR_PLAN_AMERICAS, radio_can_tune), 7);
    CHECK(has(162400000) && has(162550000));
    scanner_set_list(&list, SCNR_SET_2M, SCNR_PLAN_AMERICAS, radio_can_tune);
    CHECK(has(146520000) && has(146940000) && has(147390000) && has(145490000) && !has(144390000));
    scanner_set_list(&list, SCNR_SET_2M, SCNR_PLAN_EUROPE, radio_can_tune);
    CHECK(has(145500000) && has(145600000) && has(145787500) && !has(146520000));
    scanner_set_list(&list, SCNR_SET_70CM, SCNR_PLAN_AMERICAS, radio_can_tune);
    CHECK(has(446000000) && has(442000000) && has(449975000) && !has(450000000));
    scanner_set_list(&list, SCNR_SET_70CM, SCNR_PLAN_EUROPE, radio_can_tune);
    CHECK(has(433500000) && has(434600000) && has(439425000));
    scanner_set_list(&list, SCNR_SET_MARINE, SCNR_PLAN_EUROPE, radio_can_tune);
    CHECK(has(156800000) && has(156450000) && has(157425000) && has(160625000) && has(161950000));
    CHECK(!has(156525000) && !has(161975000) && !has(162025000));       /* DSC, AIS: data */
    for (int i = 0; i < list.n_groups; i++)
        CHECK(list.group[i][0] != 0);
    for (int i = 0; i < written(&list); i++)            /* the channel numbers, by the ITU's two rows */
        if (list.ch[i].hz == 156800000)
            CHECK_STR(list.ch[i].name, "CH 16");
        else if (list.ch[i].hz == 156675000)
            CHECK_STR(list.ch[i].name, "CH 73");
        else if (list.ch[i].hz == 157425000)
            CHECK_STR(list.ch[i].name, "CH 88");
    scanner_set_list(&list, SCNR_SET_AIR, SCNR_PLAN_JAPAN, radio_can_tune);
    CHECK(has(118000000) && has(121500000) && has(136975000) && list.n == 760);
    scanner_set_list(&list, SCNR_SET_FRS, SCNR_PLAN_AMERICAS, radio_can_tune);
    CHECK_EQ(list.n, 7 + 7 + 8 + 8 + 5);
    CHECK(has(462562500) && has(467712500) && has(462725000) && has(151940000) && has(154600000));
    CHECK_STR(list.ch[13].name, "FRS 14");
    CHECK_EQ(scanner_set_list(&list, SCNR_SET_PMR, SCNR_PLAN_EUROPE, radio_can_tune), 16);
    CHECK(has(446006250) && has(446193750));
}

static void test_parse(void)
{
    static const char *const bad[] = {
        "", "144", "144-", "-146", "146-144", "144-144", "x-146", "144-146x", "144-146/", "144-146/0", "190-410",
        "199-250", "250-260", "399-401", "820-850", "870-890", "0-7", "144-471", "144-146/5/5", "118-199/5", "1.2.3-4",
        "144-9999999999",
    };
    struct scanner_src s = { 0 }, was;
    char t[48];

    CHECK_EQ(scanner_band_parse("144-146/12.5", &s), 0);
    CHECK_EQ(s.lo, 144000000);
    CHECK_EQ(s.hi, 146000000);
    CHECK_EQ(s.step3, 37500);
    scanner_band_text(t, sizeof t, &s);
    CHECK_STR(t, "144.000-146.000/12.5");
    was = s;
    CHECK_EQ(scanner_band_parse(t, &s), 0);             /* as shown, typed again: the same */
    CHECK(!memcmp(&s, &was, sizeof s));
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(scanner_band_parse(bad[i], &s), -1);
        CHECK(!memcmp(&s, &was, sizeof s));
    }
    CHECK_EQ(scanner_band_parse(" 118.0 - 137 ", &s), 0);       /* no step: the airband's */
    CHECK_EQ(s.step3, 75000);
    CHECK_EQ(scanner_band_mode(s.lo, RADIO_FM), RADIO_AM);
    CHECK_EQ(scanner_band_mode(144000000, RADIO_USB), RADIO_FM);
    CHECK_EQ(scanner_band_mode(144000000, RADIO_DV), RADIO_DV);
    CHECK_EQ(scanner_band_parse("118-137/8.33", &s), 0);
    s.mode = RADIO_AM;
    CHECK_EQ(scanner_band_list(&list, &s), 2281);
    CHECK_EQ(hz_at(&list, 3), 118025000);               /* three 8.33 kHz are 25 kHz, and stay so */
    CHECK_EQ(hz_at(&list, 2280), 137000000);
    scanner_band_text(t, sizeof t, &s);
    CHECK_EQ(scanner_band_parse(t, &was), 0);
    CHECK_EQ(was.step3, 25000);
    CHECK_EQ(scanner_band_parse("446.00625-446.19375/12.5", &s), 0);
    s.mode = RADIO_FM;
    CHECK_EQ(scanner_band_list(&list, &s), 16);
    scanner_band_text(t, sizeof t, &s);
    CHECK_STR(t, "446.00625-446.19375/12.5");
    /* a damaged file's band: nothing to scan, never out of range */
    s.hi = 850000000;
    CHECK_EQ(scanner_band_list(&list, &s), 0);
    memset(&s, 0xFF, sizeof s);
    CHECK_EQ(scanner_band_list(&list, &s), 0);
    memset(&s, 0, sizeof s);
    CHECK_EQ(scanner_band_list(&list, &s), 0);
}

static void test_band_scan(void)
{
    struct scanner_src s = { .mode = RADIO_FM };
    const struct scanner_ch *c;

    CHECK_EQ(scanner_band_parse("144-147.995/5", &s), 0);
    CHECK_EQ(scanner_band_list(&list, &s), 800);
    start();
    run(800 * 300);                                     /* one way through, and more */
    CHECK(tunes >= 800);
    CHECK_EQ(bad_tunes, 0);
    open_hz[0] = 146940000;
    for (int i = 0; i < 2400 && sc.state != SCNR_RECEIVING; i++)
        run(100);
    CHECK_EQ(sc.state, SCNR_RECEIVING);
    c = scanner_cur(&sc);
    CHECK(c && c->hz == 146940000 && c->mode == RADIO_FM);
    CHECK_STR(c ? c->name : "", "146.9400");
    CHECK_EQ(scanner_cur_code(&sc), 0);
    CHECK_EQ(scanner_heard_code(&sc, now, SCNR_CODE_ON | 5), 0);        /* past ch[]: no code, none read */
    scanner_lockout(&sc, now);
    CHECK_EQ(scanner_locked(&sc), 1);
    ms_on[0] = 0;
    run(800 * 300 * 2);
    CHECK_EQ(ms_on[0], 0);                              /* never again */
    scanner_unlock_all(&sc);
    CHECK_EQ(scanner_locked(&sc), 0);
    run(800 * 300);
    CHECK(ms_on[0] > 0);
    scanner_group_set(&sc, 0, 0, now);
    run(50);
    CHECK_EQ(sc.state, SCNR_EMPTY);
    CHECK_EQ(scanner_groups_off(&sc), 1);
    scanner_groups_on(&sc);
    CHECK_EQ(scanner_groups_off(&sc), 0);
    run(50);
    CHECK(scanner_cur(&sc) != 0);
}

/* names and bands in one list (MARINE): the two parts one after the other */
static void test_mixed(void)
{
    int named;

    scanner_set_list(&list, SCNR_SET_MARINE, SCNR_PLAN_AMERICAS, radio_can_tune);
    named = written(&list);
    CHECK(named > 50 && named < list.n);
    CHECK_EQ(scanner_ch_add(&list, 156525000, RADIO_FM, "X", "SHIP"), -1);      /* none after a band */
    start();
    sc.cur = named;                                     /* the first of the band's */
    sc.state = SCNR_LISTENING;
    CHECK_STR(scanner_cur(&sc)->name, "160.6250");
    scanner_lockout(&sc, now);
    CHECK(locked_at(&list, named));
    CHECK_EQ(scanner_locked(&sc), 1);
    CHECK(!locked_at(&list, named - 1) && !locked_at(&list, named + 1));
    scanner_group_set(&sc, 0, 0, now);                  /* SHIP off: COAST alone */
    tunes = 0;
    open_hz[0] = 156800000;
    run(60000);
    CHECK_EQ(ms_on[0], 0);
    CHECK(tunes > 50);
}

static struct mem_ch mems[6];
static int get_mem(int ch, struct mem_ch *out)
{
    *out = mems[ch];
    return mems[ch].hz != 0;
}

static void test_mem_groups(void)
{
    memset(mems, 0, sizeof mems);
    mems[0] = (struct mem_ch){ 162550000u, RADIO_FM, "Weather" };
    mems[1] = (struct mem_ch){ 146520000u, RADIO_FM, "Calling" };
    mems[2] = (struct mem_ch){ 446000000u, RADIO_FM, "Simplex" };
    mems[3] = (struct mem_ch){ 121500000u, RADIO_AM, "Air" };
    mems[4] = (struct mem_ch){ 162400000u, RADIO_FM, "Weather 2" };
    mems[5] = (struct mem_ch){ 155100000u, RADIO_FM, "Made up" };
    CHECK_EQ(scanner_list_from_mem(&list, get_mem, 6), 6);
    scanner_group_by_band(&list);
    CHECK_EQ(list.n_groups, 5);
    CHECK_STR(list.group[list.ch[0].group], "WX");
    CHECK_STR(list.group[list.ch[1].group], "2 M");
    CHECK_STR(list.group[list.ch[2].group], "70 CM");
    CHECK_STR(list.group[list.ch[3].group], "AIR");
    CHECK_EQ(list.ch[4].group, list.ch[0].group);
    CHECK_STR(list.group[list.ch[5].group], "VHF");
}

/* why a scanner "only scans weather": weather transmitters never stop.
 * Each is held BUSY_S (60 s), then skipped SKIP_S (60 s): with two in
 * reach the first is due again as the second is left, and everything else
 * gets a look between them. WX off, the others have it all. */
static void test_weather_hogs(void)
{
    uint32_t wx, rest;

    scanner_list_from_mem(&list, get_mem, 6);
    scanner_group_by_band(&list);
    start();
    open_hz[0] = 162550000;
    open_hz[1] = 162400000;
    run(600000);
    wx = ms_on[0] + ms_on[1];
    rest = ms_else;
    printf("two weather channels in six: %u s of 600 on weather, %u s on the other four\n", wx / 1000, rest / 1000);
    CHECK(wx > 9 * rest);
    scanner_group_set(&sc, list.ch[0].group, 0, now);
    memset(ms_on, 0, sizeof ms_on);
    run(600000);
    CHECK_EQ(ms_on[0] + ms_on[1], 0);
}

static void test_settings(void)
{
    static struct settings set, was;
    struct scanner_saved sv, back;

    memset(&set, 0, sizeof set);
    scanner_saved_load(&sv, &set);                      /* every file before it */
    CHECK_EQ(sv.src.kind, SCNR_SRC_FILE);
    CHECK_EQ(sv.src.lo, 0);
    sv.src = (struct scanner_src){ SCNR_SRC_BAND, RADIO_DV, 144000000, 146000000, 37500 };
    sv.lock_sig = 77;
    scanner_saved_store(&set, &sv);
    scanner_saved_load(&back, &set);
    CHECK(!memcmp(&back.src, &sv.src, sizeof sv.src));
    CHECK_EQ(back.lock_sig, 77);
    was = set;                                          /* nothing but scan_*: */
    memset(&was.scan_lock_sig, 0, offsetof(struct settings, scan_lock) + 25 - offsetof(struct settings, scan_lock_sig));
    memset(&was.scan_src, 0, sizeof was - offsetof(struct settings, scan_src));
    for (unsigned i = 0; i < sizeof was; i++)
        if (((uint8_t *)&was)[i]) {
            CHECK_EQ(i, 0);
            break;
        }
}

/* ------------------------------------------------------------ ADD */

static uint8_t image[16 << 20];
static uint8_t text[32 * 1024] __attribute__((aligned(4)));

static void make_card(void)
{
    uint32_t cluster;
    FILE *fp;

    if (system("rm -f scanner_src.img; mkfs.vfat -C -F 16 scanner_src.img 16384 >/dev/null") ||
        !(fp = fopen("scanner_src.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &cluster), 0);
    ic705_dir = cluster;
}

static int add_one(uint32_t hz, int mode, const char *name, const char *group)
{
    int a;

    CHECK_EQ(scanner_file_add("SCANNER", hz, mode, name, group), 0);
    CHECK_EQ(scanner_file_added(), SCNR_A_BUSY);
    CHECK_EQ(scanner_file_add("SCANNER", hz, mode, name, group), -1);      /* one at a time */
    scanner_file_poll(now);
    a = scanner_file_added();
    CHECK_EQ(scanner_file_added(), SCNR_A_IDLE);        /* said once */
    return a;
}

static const struct scanner_list *reread(void)
{
    static struct scanner_mem m;

    memset(&m, 0, sizeof m);
    CHECK_EQ(load(&m), SCNR_R_FILE);
    list = m.list;
    return &list;
}

static void test_add(void)
{
    size_t used0 = host_heap_used;
    int n;

    ic705_dir = 0;
    CHECK_EQ(add_one(146520000, RADIO_FM, "A", "G"), SCNR_A_FAILED);
    make_card();
    CHECK_EQ(add_one(146520000, RADIO_FM, "Calling \"2 m\", FM", "2 M"), SCNR_A_DONE);      /* the file made */
    reread();
    CHECK_EQ(list.n, 1);
    CHECK_EQ(list.bad, 0);
    CHECK_EQ(list.ch[0].hz, 146520000);
    CHECK_STR(list.ch[0].name, "Calling \"2 m\", F");
    CHECK_STR(list.group[0], "2 M");
    CHECK_EQ(add_one(146520000, RADIO_DMR, "again", "X"), SCNR_A_THERE);        /* never twice */
    CHECK_EQ(add_one(460100000, RADIO_NXDN48, "Made up", "X"), SCNR_A_DONE);
    CHECK_EQ(add_one(162550000, RADIO_USB, "no such mode", "X"), SCNR_A_FAILED);
    CHECK_EQ(add_one(850000000, RADIO_FM, "cellular", "X"), SCNR_A_FULL);       /* the reader's rule: not written */
    reread();
    CHECK_EQ(list.n, 2);
    CHECK_EQ(list.ch[1].mode, RADIO_NXDN48);
    CHECK_EQ(list.bad, 0);

    /* eight groups already: the ninth's channel goes in the last */
    n = 0;
    for (int i = 0; i < 8; i++)
        n += format((char *)text + n, 64, "155.%d00,FM,C%d,G%d\n", i + 1, i, i);
    CHECK_EQ(fat_done(fat_write(ic705_dir, SCAN_FILE, text, (uint32_t)n, 0x5B87, 0)), 0);
    CHECK_EQ(add_one(146520000, RADIO_FM, "nine", "NINTH"), SCNR_A_DONE);
    reread();
    CHECK_EQ(list.n, 9);
    CHECK_EQ(list.n_groups, 8);
    CHECK_STR(list.group[list.ch[8].group], "G7");

    /* a full list: nothing written */
    n = 0;
    for (int i = 0; i < SCNR_MAX_CH; i++)
        n += format((char *)text + n, 64, "155.%03d,FM,C%d,G\n", i, i);
    CHECK_EQ(fat_done(fat_write(ic705_dir, SCAN_FILE, text, (uint32_t)n, 0x5B87, 0)), 0);
    CHECK_EQ(add_one(146520000, RADIO_FM, "one more", "G"), SCNR_A_FULL);
    reread();
    CHECK_EQ(list.n, SCNR_MAX_CH);
    CHECK_EQ(list.bad, 0);
    CHECK_EQ(host_heap_used, used0);
}

int main(void)
{
    test_sets();
    test_parse();
    test_band_scan();
    test_mixed();
    test_mem_groups();
    test_weather_hogs();
    test_settings();
    test_add();
    return check_done("test_scanner_src");
}
