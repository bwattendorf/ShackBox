/* scanner.c (SCAN > SCANNER): the list file read with bad rows among the
 * good, the memory channels as a list, and the scan against a made-up
 * radio (it gets to a frequency 30 ms after it is asked, its squelch
 * open where a test says): groups, lockout, priority timing, hold, the
 * resume delay, a busy carrier skipped, a channel skipped (encrypted);
 * the heard log's line, and the log turned over on a FAT16 card image
 * (scanner_log.c). The frequencies are made up. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "radio.h"
#include "settings.h"
#include "../fs/fat.c"
#include "../app/scanner.c"
#include "../app/dv_look.h"
#include "../app/scanner_log.c"

#define LAG_MS  30
#define STEP_MS 5

static struct scanner_list list;
static struct scanner sc;

static struct {
    uint32_t now;
    uint32_t hz, want, asked_at;
    uint32_t open_hz[4];
    int n_open;
    uint32_t visit_hz[4000];
    uint32_t visit_ms[4000];
    int n_visit;
    int heard, ended;
    int ended_ch[64];
    uint32_t ended_ms[64];
} r;

static int can_tune(uint32_t hz)
{
    return (hz >= 30000000u && hz <= 200000000u) || (hz >= 400000000u && hz <= 470000000u);
}

static int is_open(uint32_t hz)
{
    for (int i = 0; i < r.n_open; i++)
        if (r.open_hz[i] == hz)
            return 1;
    return 0;
}

static void radio_reset(void)
{
    memset(&r, 0, sizeof r);
    r.now = 1000;
}

static void set_open(uint32_t a, uint32_t b)
{
    r.n_open = 0;
    if (a)
        r.open_hz[r.n_open++] = a;
    if (b)
        r.open_hz[r.n_open++] = b;
}

/* @ms of the radio's time, a poll every STEP_MS */
static void run(uint32_t ms)
{
    for (uint32_t end = r.now + ms; r.now < end; r.now += STEP_MS) {
        uint32_t hz = 0;
        int mode = -1, ev;

        if (r.want && r.now - r.asked_at >= LAG_MS) {
            r.hz = r.want;
            r.want = 0;
        }
        ev = scanner_poll(&sc, r.now, r.hz, r.hz && !r.want && is_open(r.hz), &hz, &mode);
        if (ev & SCNR_EV_TUNE) {
            r.want = hz;
            r.asked_at = r.now;
            if (r.n_visit < 4000) {
                r.visit_hz[r.n_visit] = hz;
                r.visit_ms[r.n_visit++] = r.now;
            }
        }
        if (ev & SCNR_EV_HEARD)
            r.heard++;
        if (ev & SCNR_EV_ENDED && r.ended < 64) {
            r.ended_ch[r.ended] = sc.ended_ch;
            r.ended_ms[r.ended++] = sc.ended_ms;
        }
    }
}

static int visits(uint32_t hz)
{
    int n = 0;

    for (int i = 0; i < r.n_visit; i++)
        n += r.visit_hz[i] == hz;
    return n;
}

static void load(const char *text)
{
    struct scanner_rd rd;

    scanner_rd_init(&rd, &list, can_tune);
    scanner_rd_feed(&rd, text, (int)strlen(text));
    scanner_rd_end(&rd);
}

/* ------------------------------------------------------------ the file */

static void test_parse(void)
{
    struct scanner_rd rd;
    const char *text =
        "\xEF\xBB\xBF# made-up channels\r\n"
        "Frequency,Mode,Name,Group,Priority,Lockout\r\n"
        "155.100000,FM,Fire Dispatch,fire,1,0\r\n"
        "  155.2 , fm , Fire Tac 2 , FIRE  \r\n"                        /* blanks, no flags */
        "460100000,P25,\"Police, North\",Police,N,Y\r\n"                /* Hz; quoted comma; locked */
        "460.2,DMR,\"Say \"\"hi\"\"\",POLICE,no,no\n"                   /* LF only, quotes */
        "\r\n"
        "162.55,FM,Weather,,0,0\r\n"                                    /* no group: OTHER */
        "155.3,USB,Wrong mode,FIRE\r\n"                                 /* line 9: mode */
        "155.4x,FM,Bad freq,FIRE\r\n"                                   /* line 10: frequency */
        "900.0,FM,Too high,FIRE\r\n"                                    /* line 11: range */
        "155.5,FM,Bad flag,FIRE,maybe\r\n"                              /* line 12: flag */
        "155.6,NXDN-N,A very long name indeed,EMS,1\r\n"               /* cut at 16 */
        "453.1,AM,Ops,EMS\r\n"
        "151.1,D-STAR,D,G1\r\n151.2,YSF,Y,G2\r\n151.3,NXDN,N,G3\r\n151.4,FM,F,G4\r\n"
        "151.5,FM,Nine,G5\r\n"                                          /* line 19: a ninth group */
        "151.6,FM,Last,G4";                                              /* no line end */
    char big[400];

    load(text);
    CHECK_EQ(list.n, 12);
    CHECK_EQ(list.rows, 17);
    CHECK_EQ(list.bad, 4 + 1);
    CHECK_EQ(list.n_first, SCNR_FIRST);
    CHECK_EQ(list.first[0].line, 9);
    CHECK_EQ(list.first[0].why, SCNR_W_MODE);
    CHECK_EQ(list.first[1].line, 10);
    CHECK_EQ(list.first[1].why, SCNR_W_FREQ);
    CHECK_EQ(list.first[2].line, 11);
    CHECK_EQ(list.first[2].why, SCNR_W_RANGE);
    CHECK_EQ(list.ch[0].hz, 155100000u);
    CHECK_EQ(list.ch[0].mode, RADIO_FM);
    CHECK_STR(list.ch[0].name, "Fire Dispatch");
    CHECK_STR(list.group[list.ch[0].group], "FIRE");
    CHECK_EQ(list.ch[0].flags, SCNR_PRI);
    CHECK_STR(list.ch[1].name, "Fire Tac 2");
    CHECK_EQ(list.ch[1].group, list.ch[0].group);              /* "FIRE" and "fire" one group */
    CHECK_EQ(list.ch[1].flags, 0);
    CHECK_EQ(list.ch[2].hz, 460100000u);
    CHECK_EQ(list.ch[2].mode, RADIO_P25);
    CHECK_STR(list.ch[2].name, "Police, North");
    CHECK_EQ(list.ch[2].flags, SCNR_LOCK);
    CHECK_STR(list.ch[3].name, "Say \"hi\"");
    CHECK_EQ(list.ch[3].mode, RADIO_DMR);
    CHECK_STR(list.group[list.ch[4].group], "OTHER");
    CHECK_STR(list.ch[5].name, "A very long name");
    CHECK_EQ(list.ch[5].mode, RADIO_NXDN48);
    CHECK_EQ(list.ch[6].mode, RADIO_AM);
    CHECK_EQ(list.ch[7].mode, RADIO_DV);
    CHECK_EQ(list.ch[8].mode, RADIO_YSF);
    CHECK_EQ(list.ch[9].mode, RADIO_NXDN96);
    CHECK_EQ(list.n_groups, SCNR_GROUPS);
    CHECK_STR(list.ch[11].name, "Last");                       /* the last line, no line end */
    CHECK_STR(scanner_why_name(SCNR_W_GROUP), "too many groups");

    /* fed a byte at a time: the same */
    scanner_rd_init(&rd, &list, can_tune);
    for (const char *p = text; *p; p++)
        scanner_rd_feed(&rd, p, 1);
    scanner_rd_end(&rd);
    CHECK_EQ(list.n, 12);
    CHECK_EQ(list.bad, 5);

    /* a line too long is skipped whole, the next read */
    memset(big, 'x', sizeof big);
    memcpy(big, "155.1,FM,", 9);
    big[sizeof big - 1] = 0;
    scanner_rd_init(&rd, &list, can_tune);
    scanner_rd_feed(&rd, big, (int)strlen(big));
    scanner_rd_feed(&rd, "\n155.2,FM,ok\n", 13);
    scanner_rd_end(&rd);
    CHECK_EQ(list.n, 1);
    CHECK_EQ(list.ch[0].hz, 155200000u);
    CHECK_EQ(list.first[0].why, SCNR_W_LONG);
    CHECK_EQ(list.first[0].line, 1);

    /* full: rows past SCNR_MAX_CH counted, not kept */
    scanner_rd_init(&rd, &list, can_tune);
    for (int i = 0; i < SCNR_MAX_CH + 3; i++) {
        char t[40];
        int n = format(t, sizeof t, "%u,FM,c%d,G\n", 150000000u + (unsigned)i * 12500u, i);

        scanner_rd_feed(&rd, t, n);
    }
    scanner_rd_end(&rd);
    CHECK_EQ(list.n, SCNR_MAX_CH);
    CHECK_EQ(list.bad, 3);
    CHECK_EQ(list.first[0].why, SCNR_W_FULL);

    /* nothing but comments and a header: an empty list */
    load("# nothing\nFREQUENCY,MODE\n");
    CHECK_EQ(list.n, 0);
    CHECK_EQ(list.rows, 0);

    /* frequencies */
    {
        uint32_t hz = 0;

        CHECK(scanner_parse_hz("155.475", &hz) && hz == 155475000u);
        CHECK(scanner_parse_hz("155.4750000", &hz) && hz == 155475000u);
        CHECK(!scanner_parse_hz("155.4750001", &hz));
        CHECK(!scanner_parse_hz("", &hz));
        CHECK(!scanner_parse_hz(".", &hz));
        CHECK(!scanner_parse_hz("99999.0", &hz));
        CHECK(!scanner_parse_hz("1.2.3", &hz));
        CHECK_EQ(scanner_parse_mode("lsb"), -1);
        CHECK_EQ(scanner_parse_mode("dstar"), RADIO_DV);
    }
}

static struct mem_ch mems[10];

static int get_mem(int ch, struct mem_ch *out)
{
    if (ch < 0 || ch >= 10)
        return 0;
    *out = mems[ch];
    return mems[ch].hz != 0;
}

static void test_from_mem(void)
{
    memset(mems, 0, sizeof mems);
    mems[1] = (struct mem_ch){ 146520000u, RADIO_FM, "Calling" };
    mems[3] = (struct mem_ch){ 7074000u, RADIO_USB, "FT8" };         /* not a scanner's mode */
    mems[4] = (struct mem_ch){ 446000000u, RADIO_DMR, "DMR simplex" };
    CHECK_EQ(scanner_list_from_mem(&list, get_mem, 10), 2);
    CHECK_EQ(list.n_groups, 1);
    CHECK_STR(list.group[0], "MEMORY");
    CHECK_STR(list.ch[0].name, "Calling");
    CHECK_EQ(list.ch[1].mode, RADIO_DMR);
}

/* ------------------------------------------------------------ the scan */

static const char *five =
    "155.10,FM,A,FIRE\n"
    "155.20,FM,B,FIRE\n"
    "460.10,P25,C,POLICE\n"
    "460.20,FM,D,POLICE,0,1\n"                                         /* locked out in the file */
    "162.55,FM,W,WEATHER\n";

static void begin(const char *text)
{
    struct scanner_cfg cfg;

    load(text);
    scanner_cfg_default(&cfg);
    scanner_init(&sc, &list, &cfg);
    radio_reset();
    CHECK_EQ(scanner_start(&sc, r.now), 0);
}

static void test_rotation_groups(void)
{
    begin(five);
    run(10000);
    CHECK(visits(155100000u) >= 5);
    CHECK(visits(155200000u) >= 5);
    CHECK(visits(460100000u) >= 5);
    CHECK(visits(162550000u) >= 5);
    CHECK_EQ(visits(460200000u), 0);                           /* locked out: never */
    CHECK_EQ(r.heard, 0);
    /* in the list's order */
    CHECK_EQ(r.visit_hz[0], 155100000u);
    CHECK_EQ(r.visit_hz[1], 155200000u);
    CHECK_EQ(r.visit_hz[2], 460100000u);
    CHECK_EQ(r.visit_hz[3], 162550000u);
    CHECK_EQ(r.visit_hz[4], 155100000u);

    /* FIRE off: not visited any more */
    scanner_group_set(&sc, list.ch[0].group, 0, r.now);
    r.n_visit = 0;
    run(5000);
    CHECK_EQ(visits(155100000u) + visits(155200000u), 0);
    CHECK(visits(460100000u) >= 5);
    /* every group off: waits, running, nothing tuned; one on again: on */
    for (int g = 0; g < list.n_groups; g++)
        scanner_group_set(&sc, g, 0, r.now);
    r.n_visit = 0;
    run(2000);
    CHECK(scanner_running(&sc));
    CHECK(scanner_cur(&sc) == 0);
    CHECK(r.n_visit <= 1);                                    /* at most the one asked before */
    scanner_group_set(&sc, list.ch[4].group, 1, r.now);
    r.n_visit = 0;
    run(2000);
    CHECK(visits(162550000u) >= 3);
    CHECK_EQ(visits(155100000u) + visits(460100000u), 0);
    /* the group of the channel now turned off: it moves at once */
    begin(five);
    set_open(155200000u, 0);
    run(1000);
    CHECK(scanner_cur(&sc) && scanner_cur(&sc)->hz == 155200000u);
    CHECK_EQ(r.heard, 1);
    scanner_group_set(&sc, list.ch[1].group, 0, r.now);
    run(100);
    CHECK(scanner_cur(&sc) && scanner_cur(&sc)->hz == 460100000u);
    CHECK_EQ(r.ended, 1);
}

static void test_resume_hold(void)
{
    uint32_t t0;
    int i;

    begin(five);
    set_open(460100000u, 0);
    run(1000);
    CHECK_EQ(r.heard, 1);
    CHECK(scanner_cur(&sc) && scanner_cur(&sc)->hz == 460100000u);
    run(5000);                                                 /* stays while it is open */
    CHECK(scanner_cur(&sc)->hz == 460100000u);
    CHECK_EQ(r.heard, 1);
    /* shut: on after the resume delay, not before */
    set_open(0, 0);
    t0 = r.now;
    i = r.n_visit;
    run(SCNR_RESUME_MS - 50);
    CHECK_EQ(r.n_visit, i);
    run(100);
    CHECK_EQ(r.n_visit, i + 1);
    CHECK(r.visit_ms[i] - t0 >= SCNR_RESUME_MS - STEP_MS);
    CHECK_EQ(r.ended, 1);
    CHECK(r.ended_ms[0] >= 5000 && r.ended_ms[0] <= 6000);   /* the time it was open */
    /* a gap shorter than the delay: the same reception */
    begin(five);
    set_open(155100000u, 0);
    run(1000);
    set_open(0, 0);
    run(SCNR_RESUME_MS / 2);
    set_open(155100000u, 0);
    run(1000);
    CHECK_EQ(r.heard, 1);
    CHECK_EQ(r.ended, 0);

    /* hold: stays on a quiet channel */
    begin(five);
    run(200);
    scanner_hold(&sc, 1);
    i = r.n_visit;
    run(10000);
    CHECK_EQ(r.n_visit, i);
    scanner_hold(&sc, 0);
    run(1000);
    CHECK(r.n_visit > i);
}

static void test_lockout(void)
{
    begin(five);
    set_open(155200000u, 0);
    run(1000);
    CHECK(scanner_cur(&sc)->hz == 155200000u);
    scanner_lockout(&sc, r.now);
    CHECK_EQ(scanner_locked(&sc), 2);
    run(50);
    CHECK_EQ(r.ended, 1);                                      /* the reception there ended */
    r.n_visit = 0;
    run(5000);
    CHECK_EQ(visits(155200000u), 0);
    CHECK_EQ(r.heard, 1);
    scanner_unlock_all(&sc);
    CHECK_EQ(scanner_locked(&sc), 0);
    set_open(0, 0);
    r.n_visit = 0;
    run(4200);                                                 /* C is P25: 0.85 s of it */
    CHECK(visits(155200000u) >= 2);
    CHECK(visits(460200000u) >= 2);                           /* the file's lockout cleared too */
}

static void test_busy_skip(void)
{
    struct scanner_cfg cfg;

    load(five);
    scanner_cfg_default(&cfg);
    cfg.busy_ms = 10000;
    cfg.skip_ms = 20000;
    scanner_init(&sc, &list, &cfg);
    radio_reset();
    scanner_start(&sc, r.now);
    set_open(155100000u, 0);                                   /* a carrier that never goes */
    run(9000);
    CHECK(scanner_cur(&sc)->hz == 155100000u);
    run(2000);
    CHECK(scanner_cur(&sc)->hz != 155100000u);                 /* left at 10 s */
    CHECK_EQ(r.ended, 1);
    CHECK(r.ended_ms[0] >= 10000 && r.ended_ms[0] <= 10100);
    r.n_visit = 0;
    run(15000);
    CHECK_EQ(visits(155100000u), 0);                           /* skipped ... */
    run(8000);
    CHECK(visits(155100000u) >= 1);                            /* ... until the skip ends */
    /* held: never left */
    begin(five);
    scanner_hold(&sc, 0);
    set_open(155100000u, 0);
    run(1000);
    scanner_hold(&sc, 1);
    run(SCNR_BUSY_MS + 5000);
    CHECK(scanner_cur(&sc)->hz == 155100000u);
    CHECK_EQ(r.ended, 0);
}

/* a busy carrier is left even while the priority channel is looked at
 * (the looks do not start its time again) */
static void test_busy_skip_pri(const char *with_pri)
{
    struct scanner_cfg cfg;

    load(with_pri);
    scanner_cfg_default(&cfg);
    cfg.busy_ms = 10000;
    scanner_init(&sc, &list, &cfg);
    radio_reset();
    scanner_start(&sc, r.now);
    CHECK(scanner_pri(&sc, r.now) >= 0);
    set_open(155100000u, 0);
    run(9000);
    CHECK(scanner_cur(&sc) != 0);
    CHECK_EQ(r.ended, 0);
    run(4000);
    CHECK_EQ(r.ended, 1);
    CHECK(r.ended_ms[0] >= 10000 && r.ended_ms[0] <= 11000);
}

static void test_skip(void)
{
    begin(five);
    set_open(460100000u, 0);
    run(1000);
    CHECK(scanner_cur(&sc)->hz == 460100000u);
    scanner_skip(&sc, r.now, 30000);                           /* the decoder said encrypted */
    r.n_visit = 0;
    run(25000);
    CHECK_EQ(visits(460100000u), 0);
    CHECK_EQ(r.ended, 1);
    run(10000);
    CHECK(visits(460100000u) >= 1);
}

static const char *pri_list =
    "155.10,FM,A,FIRE\n"
    "155.20,FM,B,FIRE\n"
    "460.10,P25,C,POLICE,1\n"                                         /* the priority channel */
    "460.20,FM,D,POLICE\n"
    "162.55,FM,W,WEATHER\n"
    "162.40,FM,X,WEATHER\n"
    "151.10,FM,E,EMS\n151.20,FM,F,EMS\n151.30,FM,G,EMS\n151.40,FM,H,EMS\n"
    "151.50,FM,I,EMS\n151.60,FM,J,EMS\n";
#define PRI_N 12                        /* channels in it: a round is longer than SCNR_PRI_MS */

/* the longest gap between looks at @hz in the visits */
static uint32_t max_gap(uint32_t hz)
{
    uint32_t last = 0, gap = 0;

    for (int i = 0; i < r.n_visit; i++)
        if (r.visit_hz[i] == hz) {
            if (last && r.visit_ms[i] - last > gap)
                gap = r.visit_ms[i] - last;
            last = r.visit_ms[i];
        }
    return gap;
}

static void test_priority(void)
{
    uint32_t pri = 460100000u, per = SCNR_SETTLE_MS + SCNR_DWELL_MS + LAG_MS + 2 * STEP_MS;
    uint32_t per_dv = per + dv_look_dwell(RADIO_P25, SCNR_DWELL_MS) - SCNR_DWELL_MS;   /* the priority channel: P25 */

    CHECK(per * PRI_N > SCNR_PRI_MS + 2 * per);                /* a round takes longer than the period */
    begin(pri_list);
    CHECK_EQ(list.n, PRI_N);
    CHECK_EQ(scanner_pri(&sc, r.now), 2);
    run(20000);
    CHECK(visits(pri) > (int)(20000 / (PRI_N * per)) + 2);            /* more often than its turn */
    CHECK(max_gap(pri) <= SCNR_PRI_MS + per + per_dv);
    /* while receiving another channel: still looked at, and back again,
     * one reception all the while */
    begin(pri_list);
    set_open(162550000u, 0);
    for (int i = 0; i < 100 && !r.heard; i++)
        run(50);
    CHECK(scanner_cur(&sc)->hz == 162550000u);
    r.n_visit = 0;
    run(10000);
    CHECK(visits(pri) >= (int)(10000 / (SCNR_PRI_MS + per)) - 1);
    CHECK(max_gap(pri) <= SCNR_PRI_MS + per + per_dv);
    CHECK_EQ(visits(pri) + visits(162550000u), r.n_visit);     /* nothing else */
    CHECK_EQ(r.heard, 1);
    CHECK_EQ(r.ended, 0);
    /* the priority channel comes up: it takes over */
    set_open(162550000u, pri);
    run(SCNR_PRI_MS + per + per_dv);
    CHECK(scanner_cur(&sc)->hz == pri);
    CHECK_EQ(r.heard, 2);
    CHECK_EQ(r.ended, 1);
    CHECK_EQ(r.ended_ch[0], 4);
    r.n_visit = 0;
    run(10000);                                                /* and stays: it is the priority */
    CHECK_EQ(r.n_visit, 0);
    /* the priority locked out: no looks */
    scanner_lockout(&sc, r.now);
    set_open(0, 0);
    CHECK_EQ(scanner_pri(&sc, r.now), -1);
    r.n_visit = 0;
    run(10000);
    CHECK_EQ(visits(pri), 0);
    /* its group off: no looks either */
    begin(pri_list);
    scanner_group_set(&sc, list.ch[2].group, 0, r.now);
    run(10000);
    CHECK_EQ(visits(pri), 0);
    /* held on a quiet channel: the priority is still looked at */
    begin(pri_list);
    run(100);
    scanner_hold(&sc, 1);
    r.n_visit = 0;
    run(10000);
    CHECK(visits(pri) >= 3);
    CHECK_EQ(visits(155200000u) + visits(162550000u), 0);
}

/* ------------------------------------------------------------ the log */

static void test_log_line(void)
{
    struct scanner_heard h;
    char t[SCNR_LOG_LINE];
    int n;

    memset(&h, 0, sizeof h);
    h.date = (uint16_t)(((2026 - 1980) << 9) | (12 << 5) | 16);
    h.sod = 14 * 3600 + 46 * 60 + 55;
    h.up_s = 1234;
    h.hz = 460100000u;
    h.len_s = 12;
    strcpy(h.name, "Say \"hi\", N");
    strcpy(h.group, "POLICE");
    h.ids = 1;
    h.src = 1234567;
    h.dst = 100;
    h.to_group = 1;
    n = scanner_log_line(t, &h, "P25");
    CHECK_STR(t, "2026-12-16T14:46:55Z,1234,460.100000,P25,POLICE,\"Say \"\"hi\"\", N\",12,1234567,100,1,0,,\r\n");
    CHECK_EQ(n, (int)strlen(t));
    memset(&h, 0, sizeof h);
    h.hz = 162550000u;
    h.crypt = 1;
    strcpy(h.group, "WX");
    n = scanner_log_line(t, &h, "FM");
    CHECK_STR(t, ",0,162.550000,FM,WX,\"\",0,,,,1,,\r\n");
    /* the code heard and what the signal was, at the end */
    memset(&h, 0, sizeof h);
    h.hz = 460100000u;
    h.mode = RADIO_P25;
    h.code = (uint16_t)(SCNR_CODE_ON | 0x293);
    h.kind = SCNR_K_VOICE;
    strcpy(h.group, "PD");
    scanner_log_line(t, &h, "P25");
    CHECK_STR(t, ",0,460.100000,P25,PD,\"\",0,,,,0,NAC 293,voice\r\n");
    h.mode = RADIO_DMR;
    h.code = (uint16_t)(SCNR_CODE_ON | 2 << 4 | 7);
    h.kind = SCNR_K_DATA;
    scanner_log_line(t, &h, "DMR");
    CHECK_STR(t, ",0,460.100000,DMR,PD,\"\",0,,,,0,CC 7 TS 2,data\r\n");
    /* the longest name of quotes fits */
    memset(&h, 0, sizeof h);
    memset(h.name, '"', SCNR_NAME);
    memset(h.group, 'G', SCNR_GNAME);
    h.date = 1;
    h.ids = 1;
    h.src = h.dst = 0xFFFFFFFFu;
    h.up_s = h.len_s = 0xFFFFFFFFu;
    h.hz = 0xFFFFFFFFu;
    h.mode = RADIO_DMR;
    h.code = (uint16_t)(SCNR_CODE_ON | 2 << 4 | 15);
    h.kind = SCNR_K_NOSYNC;
    h.crypt = 1;
    n = scanner_log_line(t, &h, "NXDN-N");
    CHECK(n < SCNR_LOG_LINE);
    CHECK(n > 2 && t[n - 2] == '\r' && t[n - 1] == '\n');
}

static uint8_t image[16 << 20];

static void make_card(void)
{
    FILE *fp;

    if (system("rm -f scanner.img; mkfs.vfat -C -F 16 scanner.img 16384 >/dev/null") ||
        !(fp = fopen("scanner.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
}

static int file_size(const char *name, uint32_t *size)
{
    uint32_t cluster;

    return fat_find_in(0, name, 0, &cluster, size) == 0;
}

static void file_text(const char *name, char *out, uint32_t room)
{
    uint32_t cluster, size;

    out[0] = 0;
    if (fat_find_in(0, name, 0, &cluster, &size) || size + 1 > room)
        return;
    fat_load(cluster, size, (uint8_t *)out, room);
    out[size] = 0;
}

static void test_log_card(void)
{
    static char text[8192];
    const char line[] = "2026-12-16T14:46:55Z,1,155.100000,FM,FIRE,\"A\",3,,,,0\r\n";
    uint32_t size = 0, old = 0, n = sizeof line - 1, head = sizeof SCNR_LOG_HEAD - 1;

    make_card();
    CHECK(!file_size(SCAN_LOG, &size));
    CHECK_EQ(scanner_log_write(0, line, n, 1024, 0x5B87, 0), 0);
    CHECK(file_size(SCAN_LOG, &size));
    CHECK_EQ(size, head + n);
    file_text(SCAN_LOG, text, sizeof text);
    CHECK(!strncmp(text, SCNR_LOG_HEAD, head));                /* the header first */
    CHECK(!strcmp(text + head, line));
    /* to the bound: then turned over, the header again */
    while (size + n <= 1024) {
        CHECK_EQ(scanner_log_write(0, line, n, 1024, 0x5B87, 0), 0);
        CHECK(file_size(SCAN_LOG, &size));
    }
    CHECK(!file_size(SCAN_LOG_OLD, &old));
    CHECK_EQ(scanner_log_write(0, line, n, 1024, 0x5B87, 0), 0);
    CHECK(file_size(SCAN_LOG_OLD, &old));
    CHECK(old <= 1024);
    CHECK(file_size(SCAN_LOG, &size));
    CHECK_EQ(size, head + n);
    file_text(SCAN_LOG, text, sizeof text);
    CHECK(!strncmp(text, SCNR_LOG_HEAD, head));
    /* many more: never past twice the bound, two files only */
    for (int i = 0; i < 200; i++) {
        CHECK_EQ(scanner_log_write(0, line, n, 1024, 0x5B87, 0), 0);
        CHECK(file_size(SCAN_LOG, &size) && size <= 1024);
        CHECK(file_size(SCAN_LOG_OLD, &old) && old <= 1024);
    }
    file_text(SCAN_LOG_OLD, text, sizeof text);
    CHECK(!strncmp(text, SCNR_LOG_HEAD, head));
}

/* ------------------------------------------------------------ kept between starts */

static const char *five_more =                                       /* five, a channel added */
    "155.10,FM,A,FIRE\n"
    "155.20,FM,B,FIRE\n"
    "460.10,P25,C,POLICE\n"
    "460.20,FM,D,POLICE,0,1\n"
    "162.55,FM,W,WEATHER\n"
    "155.30,FM,E,FIRE\n";

static const char *five_unlocked =                                   /* five, D's LOCKOUT taken off */
    "155.10,FM,A,FIRE\n"
    "155.20,FM,B,FIRE\n"
    "460.10,P25,C,POLICE\n"
    "460.20,FM,D,POLICE,0,0\n"
    "162.55,FM,W,WEATHER\n";

static const char *five_renamed =                                    /* five, POLICE now PD */
    "155.10,FM,A,FIRE\n"
    "155.20,FM,B,FIRE\n"
    "460.10,P25,C,PD\n"
    "460.20,FM,D,PD,0,1\n"
    "162.55,FM,W,WEATHER\n";

/* @text read again, as at the next start, and @sv (the settings') put on
 * it before the scan begins: scanner_saved_apply's answer */
static int again(const char *text, const struct scanner_saved *sv)
{
    struct scanner_cfg cfg;
    int took;

    load(text);
    scanner_cfg_default(&cfg);
    scanner_init(&sc, &list, &cfg);
    took = scanner_saved_apply(&sc, sv);
    radio_reset();
    scanner_start(&sc, r.now);
    return took;
}

/* the groups turned off and the lockouts made on the radio, kept in the
 * settings (scanner_saved) and put back at the next start, but only on
 * the list they were made on: a changed list drops the lockouts (the
 * file's own stand), changed group names the groups */
static void test_saved(void)
{
    struct scanner_saved zero, sv, sv1;
    uint16_t sig, gsig;

    /* the signatures: never 0 (0 is "nothing saved"); the same list the
     * same; a channel added, or a LOCKOUT column changed, another; the
     * group names alone in the groups' */
    load(five);
    sig = scanner_list_sig(&list);
    gsig = scanner_group_sig(&list);
    CHECK(sig != 0);
    CHECK(gsig != 0);
    load(five);
    CHECK_EQ(scanner_list_sig(&list), sig);
    load(five_more);
    CHECK(scanner_list_sig(&list) != sig);
    CHECK_EQ(scanner_group_sig(&list), gsig);
    load(five_unlocked);
    CHECK(scanner_list_sig(&list) != sig);
    CHECK_EQ(scanner_group_sig(&list), gsig);
    load(five_renamed);
    CHECK(scanner_group_sig(&list) != gsig);
    load("");
    CHECK(scanner_list_sig(&list) != 0);
    CHECK(scanner_group_sig(&list) != 0);

    /* nothing saved (settings from before, a reset): as the file says */
    memset(&zero, 0, sizeof zero);
    CHECK_EQ(again(five, &zero), 0);
    CHECK_EQ(scanner_locked(&sc), 1);
    for (int g = 0; g < SCNR_GROUPS; g++)
        CHECK_EQ(sc.on[g], 1);

    /* POLICE off and B locked out on the radio: back at the next start,
     * with D's (the file's) lockout */
    begin(five);
    scanner_group_set(&sc, list.ch[2].group, 0, r.now);
    set_open(155200000u, 0);
    run(1000);
    CHECK(scanner_cur(&sc) && scanner_cur(&sc)->hz == 155200000u);
    scanner_lockout(&sc, r.now);
    scanner_saved_get(&sc, &sv);
    CHECK_EQ(sv.lock_sig, sig);
    CHECK_EQ(sv.group_sig, gsig);
    sv1 = sv;
    CHECK_EQ(again(five, &sv), SCNR_SAVED_GROUPS | SCNR_SAVED_LOCKS);
    CHECK_EQ(sc.on[list.ch[0].group], 1);
    CHECK_EQ(sc.on[list.ch[2].group], 0);
    CHECK_EQ(sc.on[list.ch[4].group], 1);
    CHECK_EQ(scanner_locked(&sc), 2);
    CHECK(list.ch[1].flags & SCNR_LOCK);
    CHECK(list.ch[3].flags & SCNR_LOCK);
    CHECK(!(list.ch[0].flags & SCNR_LOCK));
    set_open(0, 0);
    run(5000);
    CHECK_EQ(visits(155200000u), 0);
    CHECK_EQ(visits(460100000u), 0);
    CHECK(visits(155100000u) >= 2);
    CHECK(visits(162550000u) >= 2);

    /* UNLOCK kept too: the file's lockout stays cleared on this list */
    scanner_unlock_all(&sc);
    scanner_group_set(&sc, list.ch[2].group, 1, r.now);
    scanner_saved_get(&sc, &sv);
    CHECK_EQ(again(five, &sv), SCNR_SAVED_GROUPS | SCNR_SAVED_LOCKS);
    CHECK_EQ(scanner_locked(&sc), 0);
    for (int g = 0; g < SCNR_GROUPS; g++)
        CHECK_EQ(sc.on[g], 1);

    /* a channel added to the file: the radio's lockouts dropped (the
     * file's own stand), the groups (the same names) kept */
    CHECK_EQ(again(five_more, &sv1), SCNR_SAVED_GROUPS);
    CHECK_EQ(scanner_locked(&sc), 1);
    CHECK(list.ch[3].flags & SCNR_LOCK);
    CHECK_EQ(sc.on[list.ch[2].group], 0);
    /* D's LOCKOUT taken off in the file: as the file now says */
    CHECK_EQ(again(five_unlocked, &sv1), SCNR_SAVED_GROUPS);
    CHECK_EQ(scanner_locked(&sc), 0);
    /* a group renamed: every group on (the list the same: its lockouts) */
    CHECK_EQ(again(five_renamed, &sv1), SCNR_SAVED_LOCKS);
    for (int g = 0; g < SCNR_GROUPS; g++)
        CHECK_EQ(sc.on[g], 1);
    CHECK_EQ(scanner_locked(&sc), 2);

    /* bits past the list (damaged, or another list's) are not used */
    sv = sv1;
    memset(sv.lock, 0xFF, sizeof sv.lock);
    sv.groups_off = 0xFF;
    CHECK_EQ(again(five, &sv), SCNR_SAVED_GROUPS | SCNR_SAVED_LOCKS);
    CHECK_EQ(scanner_locked(&sc), 5);
    for (int g = 0; g < SCNR_GROUPS; g++)
        CHECK_EQ(sc.on[g], g >= list.n_groups);
    CHECK(scanner_cur(&sc) == 0);
    scanner_saved_get(&sc, &sv);
    CHECK_EQ(sv.groups_off, (1 << list.n_groups) - 1);
    for (int i = 0; i < SCNR_LOCK_BYTES; i++)
        CHECK_EQ(sv.lock[i], i ? 0 : 0x1F);
    /* an empty list: nothing to put back, nothing broken */
    load("");
    sv.lock_sig = scanner_list_sig(&list);
    sv.group_sig = scanner_group_sig(&list);
    CHECK_EQ(again("", &sv), SCNR_SAVED_GROUPS | SCNR_SAVED_LOCKS);
    CHECK_EQ(scanner_locked(&sc), 0);
    CHECK(!scanner_running(&sc));

    /* the memory channels (no file) as a list: the same */
    memset(mems, 0, sizeof mems);
    mems[1] = (struct mem_ch){ 146520000u, RADIO_FM, "Calling" };
    mems[4] = (struct mem_ch){ 446000000u, RADIO_DMR, "DMR simplex" };
    scanner_list_from_mem(&list, get_mem, 10);
    {
        struct scanner_cfg cfg;

        scanner_cfg_default(&cfg);
        scanner_init(&sc, &list, &cfg);
        radio_reset();
        scanner_start(&sc, r.now);
        run(100);
        scanner_lockout(&sc, r.now);
        CHECK_EQ(scanner_locked(&sc), 1);
        scanner_saved_get(&sc, &sv);
        scanner_list_from_mem(&list, get_mem, 10);
        scanner_init(&sc, &list, &cfg);
        CHECK_EQ(scanner_saved_apply(&sc, &sv), SCNR_SAVED_GROUPS | SCNR_SAVED_LOCKS);
        CHECK_EQ(scanner_locked(&sc), 1);
    }
}

/* the settings' bytes (settings.h scan_*) and scanner_saved, both ways:
 * the scanner's groups and lockouts through SETTINGS.BIN and back */
static void test_saved_settings(void)
{
    struct settings set;
    struct scanner_saved sv, back;

    CHECK_EQ((int)sizeof set.scan_lock, SCNR_LOCK_BYTES);
    begin(five);
    scanner_group_set(&sc, list.ch[4].group, 0, r.now);
    set_open(155100000u, 0);
    run(1000);
    scanner_lockout(&sc, r.now);
    scanner_saved_get(&sc, &sv);
    memset(&set, 0xA5, sizeof set);
    scanner_saved_store(&set, &sv);
    CHECK_EQ(set.scan_lock_sig, sv.lock_sig);
    CHECK_EQ(set.scan_group_sig, sv.group_sig);
    CHECK_EQ(set.scan_groups_off, sv.groups_off);
    CHECK_EQ(set.scan_lock[0], 0x09);   /* A, D */
    CHECK_EQ(set.replay_len, 0xA5);     /* nothing else touched */
    CHECK_EQ(set.emg_key, 0xA5);    /* byte 382 */
    memset(&back, 0x5A, sizeof back);
    scanner_saved_load(&back, &set);
    CHECK(!memcmp(&back, &sv, sizeof sv));
    CHECK_EQ(again(five, &back), SCNR_SAVED_GROUPS | SCNR_SAVED_LOCKS);
    CHECK_EQ(scanner_locked(&sc), 2);
    CHECK_EQ(sc.on[list.ch[4].group], 0);
    /* the settings of a reset (all 0): nothing put back */
    memset(&set, 0, sizeof set);
    scanner_saved_load(&back, &set);
    CHECK_EQ(again(five, &back), 0);
    CHECK_EQ(scanner_locked(&sc), 1);
}

/* ------------------------------------------------------------ the cellular block */

/* 824-849 and 869-894 MHz: never in a list, never tuned, whatever the
 * receiver covers (no can_tune here: a receiver that tunes anything) */
static void test_cellular(void)
{
    struct scanner_rd rd;
    const char *text =
        "823.9875,FM,Below,G\n"                                        /* not cellular */
        "824.0,FM,Edge,G\n"                                            /* line 2 */
        "836.5,FM,Mid,G\n"                                             /* line 3 */
        "849.0,FM,Top,G\n"                                             /* line 4 */
        "851.0125,P25,Gap,G\n"                                         /* between: not cellular */
        "869000000,FM,Hz,G\n"                                          /* line 6 */
        "894.0,DMR,Top2,G,1\n"                                         /* line 7, a priority */
        "894.0125,FM,Above,G\n";
    /* each edge of the two blocks, and 1 Hz either side of it: inside
     * (the edge itself is in the block) or out */
    static const struct { uint32_t hz; int in; } edges[] = {
        { 824000000u - 1, 0 }, { 824000000u, 1 }, { 824000000u + 1, 1 },
        { 849000000u - 1, 1 }, { 849000000u, 1 }, { 849000000u + 1, 0 },
        { 869000000u - 1, 0 }, { 869000000u, 1 }, { 869000000u + 1, 1 },
        { 894000000u - 1, 1 }, { 894000000u, 1 }, { 894000000u + 1, 0 },
    };
    uint32_t cell = 0;
    char line[48];

    CHECK(!scanner_hz_blocked(0));
    CHECK(!scanner_hz_blocked(0xFFFFFFFFu));
    CHECK(!scanner_hz_blocked(859000000u));                            /* between the two */
    for (unsigned e = 0; e < sizeof edges / sizeof edges[0]; e++) {
        CHECK_EQ(scanner_hz_blocked(edges[e].hz), edges[e].in);
        /* the file (in Hz, and in MHz with 6 decimals) */
        snprintf(line, sizeof line, "%u,FM,E,G\n%u.%06u,FM,F,G\n", (unsigned)edges[e].hz,
                 (unsigned)(edges[e].hz / 1000000u), (unsigned)(edges[e].hz % 1000000u));
        scanner_rd_init(&rd, &list, 0);
        scanner_rd_feed(&rd, line, (int)strlen(line));
        scanner_rd_end(&rd);
        CHECK_EQ(list.n, edges[e].in ? 0 : 2);
        CHECK_EQ(list.bad, edges[e].in ? 2 : 0);
        CHECK_EQ(list.first[0].why, edges[e].in ? SCNR_W_CELL : 0);
        /* the memory channels */
        memset(mems, 0, sizeof mems);
        mems[0] = (struct mem_ch){ edges[e].hz, RADIO_FM, "Edge" };
        CHECK_EQ(scanner_list_from_mem(&list, get_mem, 10), edges[e].in ? 0 : 1);
    }
    scanner_rd_init(&rd, &list, 0);
    scanner_rd_feed(&rd, text, (int)strlen(text));
    scanner_rd_end(&rd);
    CHECK_EQ(list.n, 3);
    CHECK_EQ(list.bad, 5);
    CHECK_EQ(list.first[0].line, 2);
    CHECK_EQ(list.first[0].why, SCNR_W_CELL);
    CHECK_EQ(list.first[1].why, SCNR_W_CELL);
    CHECK_STR(scanner_why_name(SCNR_W_CELL), "cellular");
    for (int i = 0; i < list.n; i++)
        cell += scanner_hz_blocked(list.ch[i].hz);
    CHECK_EQ(cell, 0);
    /* with the receiver's own check too: cellular, not "range" */
    load("880.0,FM,X,G\n");
    CHECK_EQ(list.first[0].why, SCNR_W_CELL);

    /* the memory channels: one there is left out */
    memset(mems, 0, sizeof mems);
    mems[0] = (struct mem_ch){ 146520000u, RADIO_FM, "Calling" };
    mems[1] = (struct mem_ch){ 880000000u, RADIO_FM, "Cell" };
    mems[2] = (struct mem_ch){ 846000000u, RADIO_DMR, "Cell2" };
    CHECK_EQ(scanner_list_from_mem(&list, get_mem, 10), 1);
    CHECK_EQ(list.ch[0].hz, 146520000u);

    /* a list that has one anyway (put there behind the reader's back, as
     * a build that reached it might): never tuned, as a channel or as
     * the priority */
    begin(five);
    list.ch[1].hz = 880000000u;
    list.ch[1].flags = SCNR_PRI;
    set_open(880000000u, 0);
    CHECK_EQ(scanner_pri(&sc, r.now), -1);
    run(10000);
    CHECK_EQ(visits(880000000u), 0);
    CHECK(visits(155100000u) >= 5);
    CHECK_EQ(r.heard, 0);
    /* ... nor when the scan is already about to tune it (the last check) */
    sc.cur = 1;
    sc.state = SCNR_TUNING;
    r.n_visit = 0;
    run(3000);
    CHECK_EQ(visits(880000000u), 0);
    CHECK(r.n_visit > 0);
    CHECK(scanner_cur(&sc) && !scanner_hz_blocked(scanner_cur(&sc)->hz));
    /* every channel cellular: nothing tuned at all */
    begin(five);
    for (int i = 0; i < list.n; i++)
        list.ch[i].hz = 870000000u + (uint32_t)i * 25000u;
    r.n_visit = 0;
    run(5000);
    CHECK_EQ(r.n_visit, 0);
    CHECK(scanner_cur(&sc) == 0);
}

/* ------------------------------------------------------------ the times from the file */

static void test_set_times(void)
{
    struct scanner_cfg def;
    uint32_t t0;
    int i;

    scanner_cfg_default(&def);
    CHECK_EQ(def.dwell_ms, SCNR_DWELL_MS);
    load(five);                                                /* no SET: the defaults */
    CHECK(!memcmp(&list.cfg, &def, sizeof def));
    load("SET,DWELL_MS,400\n"
         "set , resume_s , 5\n"
         "SET,PRIORITY_S,7\n"
         "SET,BUSY_S,0\n"
         "SET,SKIP_S,120\n"
         "155.10,FM,A,FIRE\n155.20,FM,B,FIRE\n");
    CHECK_EQ(list.n, 2);
    CHECK_EQ(list.bad, 0);
    CHECK_EQ(list.rows, 2);                                    /* SET lines are not channels */
    CHECK_EQ(list.cfg.dwell_ms, 400);
    CHECK_EQ(list.cfg.resume_ms, 5000);
    CHECK_EQ(list.cfg.pri_ms, 7000);
    CHECK_EQ(list.cfg.busy_ms, 0);
    CHECK_EQ(list.cfg.skip_ms, 120000);
    /* bad ones: counted, the default kept */
    load("SET,DWELL_MS,10\n"                                   /* below 50 */
         "SET,RESUME_S,61\n"
         "SET,PRIORITY_S,0\n"
         "SET,BUSY_S,5\n"                                      /* 0 or 10.. */
         "SET,SKIP_S,x\n"
         "SET,COLOUR,3\n"
         "SET,RESUME_S\n"
         "SET,RESUME_S,3,4\n"
         "155.10,FM,A,FIRE\n");
    CHECK_EQ(list.n, 1);
    CHECK_EQ(list.bad, 8);
    CHECK_EQ(list.first[0].line, 1);
    CHECK_EQ(list.first[0].why, SCNR_W_SET);
    CHECK(!memcmp(&list.cfg, &def, sizeof def));
    /* the memory list: the defaults */
    memset(mems, 0, sizeof mems);
    mems[0] = (struct mem_ch){ 146520000u, RADIO_FM, "Calling" };
    scanner_list_from_mem(&list, get_mem, 10);
    CHECK(!memcmp(&list.cfg, &def, sizeof def));

    /* the scan keeps them: the dwell ... */
    load("SET,DWELL_MS,600\nSET,RESUME_S,5\nSET,BUSY_S,0\n" "155.10,FM,A,FIRE\n155.20,FM,B,FIRE\n155.30,FM,C,FIRE\n");
    scanner_init(&sc, &list, &list.cfg);
    radio_reset();
    scanner_start(&sc, r.now);
    run(10000);
    for (i = 1; i < r.n_visit; i++)
        CHECK(r.visit_ms[i] - r.visit_ms[i - 1] >= 600 + SCNR_SETTLE_MS + LAG_MS);
    CHECK(r.n_visit >= 10000 / (600 + SCNR_SETTLE_MS + LAG_MS + 3 * STEP_MS) - 1);
    /* ... the resume delay ... */
    set_open(155200000u, 0);
    run(2000);
    CHECK(scanner_cur(&sc)->hz == 155200000u);
    set_open(0, 0);
    t0 = r.now;
    i = r.n_visit;
    run(5000 - 50);
    CHECK_EQ(r.n_visit, i);                                    /* the default 2 s would have gone */
    run(100);
    CHECK_EQ(r.n_visit, i + 1);
    CHECK(r.visit_ms[i] - t0 >= 5000 - STEP_MS);
    /* ... and a busy carrier never left (BUSY_S 0) */
    set_open(155100000u, 0);
    run(3000);
    CHECK(scanner_cur(&sc)->hz == 155100000u);
    run(SCNR_BUSY_MS + 10000);
    CHECK(scanner_cur(&sc)->hz == 155100000u);
    CHECK_EQ(r.ended, 1);
}

/* ------------------------------------------------------------ the codes */

static void test_codes(void)
{
    uint16_t c = 1;
    char t[SCNR_CODE_TEXT];
    uint16_t sig;

    /* parsed by mode */
    CHECK(scanner_parse_code(RADIO_P25, "", &c) && c == 0);
    CHECK(scanner_parse_code(RADIO_P25, "293", &c) && c == (SCNR_CODE_ON | 0x293));
    CHECK(scanner_parse_code(RADIO_P25, "0xf7e", &c) && c == (SCNR_CODE_ON | 0xF7E));
    CHECK(scanner_parse_code(RADIO_P25, "000", &c) && c == SCNR_CODE_ON);
    CHECK(!scanner_parse_code(RADIO_P25, "1000", &c));
    CHECK(!scanner_parse_code(RADIO_P25, "29G", &c));
    CHECK(!scanner_parse_code(RADIO_P25, "0x", &c));
    CHECK(scanner_parse_code(RADIO_DMR, "1", &c) && c == (SCNR_CODE_ON | 1));
    CHECK(scanner_parse_code(RADIO_DMR, "15/2", &c) && c == (SCNR_CODE_ON | 2 << 4 | 15));
    CHECK(scanner_parse_code(RADIO_DMR, "0/1", &c) && c == (SCNR_CODE_ON | 1 << 4));
    CHECK(!scanner_parse_code(RADIO_DMR, "16", &c));
    CHECK(!scanner_parse_code(RADIO_DMR, "1/3", &c));
    CHECK(!scanner_parse_code(RADIO_DMR, "1/0", &c));
    CHECK(!scanner_parse_code(RADIO_DMR, "1/", &c));
    CHECK(!scanner_parse_code(RADIO_DMR, "/1", &c));
    CHECK(!scanner_parse_code(RADIO_DMR, "123456789", &c));
    CHECK(scanner_parse_code(RADIO_NXDN96, "63", &c) && c == (SCNR_CODE_ON | 63));
    CHECK(scanner_parse_code(RADIO_NXDN48, "1", &c) && c == (SCNR_CODE_ON | 1));
    CHECK(!scanner_parse_code(RADIO_NXDN48, "0", &c));
    CHECK(!scanner_parse_code(RADIO_NXDN96, "64", &c));
    CHECK(!scanner_parse_code(RADIO_FM, "1", &c));             /* analog: none (no tone squelch here) */
    CHECK(!scanner_parse_code(RADIO_AM, "1", &c));
    CHECK(!scanner_parse_code(RADIO_YSF, "1", &c));
    CHECK(scanner_parse_code(RADIO_FM, "", &c) && c == 0);

    /* the seventh column */
    load("460.10,P25,C,PD,0,0,293\n"
         "460.20,DMR,D,PD,,,1/2\n"
         "460.30,NXDN,N,PD,,,5\n"
         "460.40,FM,F,PD,,,\n"
         "460.50,FM,Bad,PD,,,1\n"                                 /* line 5: code */
         "460.60,DMR,Bad2,PD,,,99\n");                            /* line 6 */
    CHECK_EQ(list.n, 4);
    CHECK_EQ(list.bad, 2);
    CHECK_EQ(list.first[0].line, 5);
    CHECK_EQ(list.first[0].why, SCNR_W_CODE);
    CHECK_EQ(list.code[0], SCNR_CODE_ON | 0x293);
    CHECK_EQ(list.code[1], SCNR_CODE_ON | 2 << 4 | 1);
    CHECK_EQ(list.code[2], SCNR_CODE_ON | 5);
    CHECK_EQ(list.code[3], 0);
    CHECK_STR(scanner_why_name(SCNR_W_CODE), "code");

    /* a list without codes keeps its signature (lockouts kept from
     * before codes were read); a code changes it */
    load(five);
    sig = scanner_list_sig(&list);
    load("155.10,FM,A,FIRE,,,\n155.20,FM,B,FIRE\n460.10,P25,C,POLICE,0,0,\n460.20,FM,D,POLICE,0,1\n"
         "162.55,FM,W,WEATHER\n");
    CHECK_EQ(scanner_list_sig(&list), sig);
    load("155.10,FM,A,FIRE\n155.20,FM,B,FIRE\n460.10,P25,C,POLICE,0,0,293\n460.20,FM,D,POLICE,0,1\n"
         "162.55,FM,W,WEATHER\n");
    CHECK(scanner_list_sig(&list) != sig);

    /* from a call (call_rx's x1, x2) */
    CHECK_EQ(scanner_code_heard(RADIO_P25, 0x02, 0x93), SCNR_CODE_ON | 0x293);
    CHECK_EQ(scanner_code_heard(RADIO_DMR, 2, 7), SCNR_CODE_ON | 2 << 4 | 7);
    CHECK_EQ(scanner_code_heard(RADIO_DMR, 0, 7), 0);              /* no timeslot: not a call's */
    CHECK_EQ(scanner_code_heard(RADIO_DMR, 1, 16), 0);
    CHECK_EQ(scanner_code_heard(RADIO_NXDN48, 9, 0), SCNR_CODE_ON | 9);
    CHECK_EQ(scanner_code_heard(RADIO_NXDN96, 0, 0), 0);           /* the decoder had none */
    CHECK_EQ(scanner_code_heard(RADIO_FM, 1, 1), 0);
    /* matched */
    CHECK(scanner_code_match(RADIO_P25, 0, SCNR_CODE_ON | 0x293));
    CHECK(scanner_code_match(RADIO_P25, SCNR_CODE_ON | 0x293, 0));
    CHECK(scanner_code_match(RADIO_P25, SCNR_CODE_ON | 0x293, SCNR_CODE_ON | 0x293));
    CHECK(!scanner_code_match(RADIO_P25, SCNR_CODE_ON | 0x293, SCNR_CODE_ON | 0x2A3));
    CHECK(!scanner_code_match(RADIO_P25, SCNR_CODE_ON | 0x213, SCNR_CODE_ON | 0x223));
    CHECK(scanner_code_match(RADIO_DMR, SCNR_CODE_ON | 1, SCNR_CODE_ON | 2 << 4 | 1));     /* either slot */
    CHECK(scanner_code_match(RADIO_DMR, SCNR_CODE_ON | 1, SCNR_CODE_ON | 1 << 4 | 1));
    CHECK(!scanner_code_match(RADIO_DMR, SCNR_CODE_ON | 1, SCNR_CODE_ON | 1 << 4 | 2));
    CHECK(scanner_code_match(RADIO_DMR, SCNR_CODE_ON | 2 << 4 | 1, SCNR_CODE_ON | 2 << 4 | 1));
    CHECK(!scanner_code_match(RADIO_DMR, SCNR_CODE_ON | 2 << 4 | 1, SCNR_CODE_ON | 1 << 4 | 1));
    CHECK(!scanner_code_match(RADIO_NXDN96, SCNR_CODE_ON | 5, SCNR_CODE_ON | 6));
    /* shown */
    CHECK_EQ(scanner_code_text(t, RADIO_P25, SCNR_CODE_ON | 0x2A3), 7);
    CHECK_STR(t, "NAC 2A3");
    scanner_code_text(t, RADIO_DMR, SCNR_CODE_ON | 2 << 4 | 15);
    CHECK_STR(t, "CC 15 TS 2");
    scanner_code_text(t, RADIO_DMR, SCNR_CODE_ON | 3);
    CHECK_STR(t, "CC 3");
    scanner_code_text(t, RADIO_NXDN48, SCNR_CODE_ON | 63);
    CHECK_STR(t, "RAN 63");
    CHECK_EQ(scanner_code_text(t, RADIO_P25, 0), 0);
    CHECK_STR(t, "");
    CHECK_EQ(scanner_code_text(t, RADIO_FM, SCNR_CODE_ON | 1), 0);

    /* the scan: a call with another code is left and skipped a while,
     * one with the channel's code (or none heard) is received */
    begin("460.10,P25,C,PD,0,0,293\n155.10,FM,A,FIRE\n");
    set_open(460100000u, 0);
    run(1000);
    CHECK(scanner_cur(&sc)->hz == 460100000u);
    CHECK_EQ(scanner_heard_code(&sc, r.now, 0), 0);                     /* none yet */
    CHECK_EQ(scanner_heard_code(&sc, r.now, SCNR_CODE_ON | 0x293), 0);  /* its own */
    run(1000);
    CHECK(scanner_cur(&sc)->hz == 460100000u);
    CHECK_EQ(scanner_heard_code(&sc, r.now, SCNR_CODE_ON | 0x294), 1);  /* another user's */
    CHECK(scanner_cur(&sc)->hz != 460100000u);
    CHECK_EQ(r.ended, 0);
    run(10);
    CHECK_EQ(r.ended, 1);
    r.n_visit = 0;
    run(SCNR_OTHER_MS - 500);
    CHECK_EQ(visits(460100000u), 0);                                    /* skipped ... */
    run(1500);
    CHECK(visits(460100000u) >= 1);                                     /* ... SCNR_OTHER_MS */
    /* not while held: stays, but says it is not the channel's */
    begin("460.10,P25,C,PD,0,0,293\n155.10,FM,A,FIRE\n");
    set_open(460100000u, 0);
    run(1000);
    scanner_hold(&sc, 1);
    CHECK_EQ(scanner_heard_code(&sc, r.now, SCNR_CODE_ON | 0x294), 1);
    run(1000);
    CHECK(scanner_cur(&sc)->hz == 460100000u);
    /* a channel with no code takes any */
    begin("460.10,P25,C,PD\n155.10,FM,A,FIRE\n");
    set_open(460100000u, 0);
    run(1000);
    CHECK_EQ(scanner_heard_code(&sc, r.now, SCNR_CODE_ON | 0x294), 0);
    run(1000);
    CHECK(scanner_cur(&sc)->hz == 460100000u);
    /* not receiving: nothing to judge */
    begin("460.10,P25,C,PD,0,0,293\n155.10,FM,A,FIRE\n");
    run(50);
    CHECK_EQ(scanner_heard_code(&sc, r.now, SCNR_CODE_ON | 0x294), 0);
}

/* ------------------------------------------------------------ the signal's kind */

static void test_kind(void)
{
    CHECK_EQ(scanner_kind(RADIO_P25, 10, 3, 500), SCNR_K_VOICE);
    CHECK_EQ(scanner_kind(RADIO_DMR, 10, 0, 500), SCNR_K_DATA);
    CHECK_EQ(scanner_kind(RADIO_NXDN48, 0, 0, SCNR_NOSYNC_MS - 1), SCNR_K_NONE);    /* not yet known */
    CHECK_EQ(scanner_kind(RADIO_NXDN96, 0, 0, SCNR_NOSYNC_MS), SCNR_K_NOSYNC);
    CHECK_EQ(scanner_kind(RADIO_FM, 10, 10, 5000), SCNR_K_NONE);             /* analog: not told */
    CHECK_EQ(scanner_kind(RADIO_DV, 10, 10, 5000), SCNR_K_NONE);
    CHECK_STR(scanner_kind_name(SCNR_K_VOICE), "voice");
    CHECK_STR(scanner_kind_name(SCNR_K_DATA), "data");
    CHECK_STR(scanner_kind_name(SCNR_K_NOSYNC), "nosync");
    CHECK_STR(scanner_kind_name(SCNR_K_NONE), "");
    CHECK_STR(scanner_kind_name(99), "");
}

/* ------------------------------------------------------------ AUTO channels */

/* the made-up radio's mode too: it gets to a mode LAG_MS after it is
 * asked (by a tune or by scanner_detect), and a decoder syncs DEC_MS
 * after the radio is in the mode that is on the air there */
#define DEC_MS 200

static struct {
    int mode, want;                     /* the radio's mode; one asked for (-1 none) */
    uint32_t asked, since;
    uint32_t at_hz;
    uint32_t air_hz;                    /* what is on the air there: air_mode */
    int air_mode;
    int det[32], n_det;                 /* modes scanner_detect asked for */
    int tuned_mode[4000];               /* each visit's mode */
    int bad_mode;                       /* a mode asked for that is not a receive mode */
    uint32_t lag;                       /* the radio's time to change mode, 0: LAG_MS */
    uint32_t deaf;                      /* not 0: in a digital mode open only in the one on the air, this long after */
} am;

static void auto_reset(uint32_t air_hz, int air_mode)
{
    memset(&am, 0, sizeof am);
    am.mode = RADIO_FM;
    am.want = -1;
    am.air_hz = air_hz;
    am.air_mode = air_mode;
}

static void ask_mode(int mode)
{
    am.want = mode;
    am.asked = r.now;
    am.bad_mode |= !scanner_mode_ok(mode);
}

static void run_auto(uint32_t ms)
{
    for (uint32_t end = r.now + ms; r.now < end; r.now += STEP_MS) {
        uint32_t hz = 0;
        int mode = -1, ev, synced, open;

        if (r.want && r.now - r.asked_at >= LAG_MS) {
            r.hz = r.want;
            r.want = 0;
        }
        if (am.want >= 0 && r.now - am.asked >= (am.lag ? am.lag : LAG_MS)) {
            if (am.want != am.mode)
                am.since = r.now;
            am.mode = am.want;
            am.want = -1;
        }
        if (r.hz != am.at_hz) {
            am.at_hz = r.hz;
            am.since = r.now;
        }
        open = r.hz && !r.want && is_open(r.hz);
        if (am.deaf && am.mode != RADIO_FM && (am.mode != am.air_mode || r.now - am.since < am.deaf))
            open = 0;
        ev = scanner_poll(&sc, r.now, r.hz, open, &hz, &mode);
        if (ev & SCNR_EV_TUNE) {
            r.want = hz;
            r.asked_at = r.now;
            ask_mode(mode);
            if (r.n_visit < 4000) {
                am.tuned_mode[r.n_visit] = mode;
                r.visit_hz[r.n_visit] = hz;
                r.visit_ms[r.n_visit++] = r.now;
            }
        }
        if (ev & SCNR_EV_HEARD)
            r.heard++;
        if (ev & SCNR_EV_ENDED)
            r.ended++;
        synced = r.hz == am.air_hz && am.want < 0 && am.mode == am.air_mode && r.now - am.since >= DEC_MS;
        if (scanner_detect(&sc, r.now, am.mode, synced, &mode)) {
            if (am.n_det < 32)
                am.det[am.n_det++] = mode;
            ask_mode(mode);
        }
    }
}

/* the last visit's mode to @hz, -1 none */
static int last_tuned(uint32_t hz)
{
    for (int i = r.n_visit - 1; i >= 0; i--)
        if (r.visit_hz[i] == hz)
            return am.tuned_mode[i];
    return -1;
}

/* until the AUTO channel's search is over (or @max ms): how long it took */
static uint32_t until_found(uint32_t max)
{
    uint32_t t0 = r.now;

    while (sc.det != 2 && r.now - t0 < max)
        run_auto(STEP_MS);
    return r.now - t0;
}

static void test_auto(void)
{
    static const int order[] = { RADIO_P25, RADIO_DMR, RADIO_NXDN96, RADIO_NXDN48, RADIO_YSF, RADIO_DV };
    const char *two = "460.30,AUTO,A,PD\n155.10,FM,B,FIRE\n";
    uint32_t took, sig;
    int n;

    /* the file: AUTO (or DIGITAL) is P25 first, flagged; no code with it */
    load("460.30,AUTO,A,PD\n460.40,digital,B,PD\n460.50,Auto,C,PD,,,1\n460.60,AUTOMATIC,D,PD\n");
    CHECK_EQ(list.n, 2);
    CHECK_EQ(list.bad, 2);
    CHECK_EQ(list.first[0].why, SCNR_W_CODE);
    CHECK_EQ(list.first[1].why, SCNR_W_MODE);
    CHECK_EQ(list.ch[0].mode, RADIO_P25);
    CHECK(list.ch[0].flags & SCNR_AUTO);
    CHECK(list.ch[1].flags & SCNR_AUTO);
    CHECK_EQ(scanner_ch_mode(&list.ch[0]), RADIO_P25);
    /* its signature: not a P25 channel's, and the same whatever is found */
    sig = scanner_list_sig(&list);
    list.ch[0].mode = RADIO_DMR;
    list.ch[0].flags |= SCNR_ANALOG;
    CHECK_EQ(scanner_list_sig(&list), sig);
    load("460.30,P25,A,PD\n460.40,P25,B,PD\n");
    CHECK(scanner_list_sig(&list) != sig);
    CHECK_EQ(scanner_ch_mode(&list.ch[0]), RADIO_P25);
    list.ch[0].flags |= SCNR_ANALOG;                            /* only an AUTO channel's */
    CHECK_EQ(scanner_ch_mode(&list.ch[0]), RADIO_P25);

    /* each mode on the air is found, in the order tried, one try each
     * before it */
    for (int k = 0; k < 6; k++) {
        begin(two);
        auto_reset(460300000u, order[k]);
        set_open(460300000u, 0);
        run_auto(200);
        CHECK_EQ(r.heard, 1);
        CHECK_EQ(am.tuned_mode[0], RADIO_FM);                   /* looked at where there is a squelch */
        took = until_found(20000);
        CHECK_EQ(sc.det, 2);
        CHECK_EQ(list.ch[0].mode, order[k]);
        CHECK_EQ(am.mode, order[k]);
        CHECK_EQ(scanner_ch_mode(&list.ch[0]), order[k]);
        CHECK(!(list.ch[0].flags & SCNR_ANALOG));
        CHECK_EQ(am.n_det, k + 1);
        for (int i = 0; i < am.n_det; i++)
            CHECK_EQ(am.det[i], order[i]);
        CHECK(took <= (uint32_t)(k + 1) * (SCNR_TRY_MS + LAG_MS + 2 * STEP_MS) + DEC_MS + LAG_MS + 4 * STEP_MS);
        CHECK(scanner_cur(&sc)->hz == 460300000u);
        CHECK_EQ(am.bad_mode, 0);
    }

    /* found: kept for the reception, and the channel's first try next time */
    begin(two);
    auto_reset(460300000u, RADIO_NXDN48);
    set_open(460300000u, 0);
    run_auto(200);
    until_found(20000);
    n = am.n_det;
    run_auto(5000);
    CHECK_EQ(am.n_det, n);
    set_open(0, 0);
    run_auto(SCNR_RESUME_MS + 2000);
    CHECK_EQ(r.ended, 1);
    CHECK(visits(460300000u) >= 2);
    CHECK_EQ(last_tuned(460300000u), RADIO_FM);
    set_open(460300000u, 0);
    run_auto(1500);
    CHECK_EQ(r.heard, 2);
    CHECK_EQ(sc.det, 2);
    CHECK_EQ(am.n_det, n + 1);                                  /* nothing else tried */
    CHECK_EQ(am.det[n], RADIO_NXDN48);

    /* none syncs (analog): every decoder once, then FM for the rest of it */
    begin(two);
    auto_reset(460300000u, RADIO_FM);
    set_open(460300000u, 0);
    run_auto(200);
    took = until_found(20000);
    CHECK_EQ(sc.det, 2);
    CHECK_EQ(am.n_det, 7);
    for (int i = 0; i < 6; i++)
        CHECK_EQ(am.det[i], order[i]);
    CHECK_EQ(am.det[6], RADIO_FM);
    CHECK(took + 200 >= 6 * SCNR_TRY_MS);
    CHECK(took <= 6 * (SCNR_TRY_MS + LAG_MS + 2 * STEP_MS) + 4 * STEP_MS);
    CHECK(list.ch[0].flags & SCNR_ANALOG);
    CHECK_EQ(list.ch[0].mode, RADIO_P25);                       /* the digital mode to begin from next */
    CHECK_EQ(scanner_ch_mode(&list.ch[0]), RADIO_FM);
    run_auto(10000);
    CHECK_EQ(am.n_det, 7);
    CHECK_EQ(am.mode, RADIO_FM);
    CHECK(scanner_cur(&sc)->hz == 460300000u);
    /* ... tuned in FM after; a new reception goes digital again at once */
    set_open(0, 0);
    run_auto(SCNR_RESUME_MS + 2000);
    CHECK_EQ(last_tuned(460300000u), RADIO_FM);
    am.air_mode = RADIO_YSF;
    set_open(460300000u, 0);
    run_auto(800);
    CHECK(am.n_det >= 8);
    CHECK_EQ(am.det[7], RADIO_P25);
    until_found(20000);
    CHECK_EQ(list.ch[0].mode, RADIO_YSF);
    CHECK(!(list.ch[0].flags & SCNR_ANALOG));
    CHECK_EQ(am.bad_mode, 0);

    /* the priority channel looked at through the search: each look comes
     * back to the mode being tried, and the search goes on to the end */
    begin("460.30,AUTO,A,PD\n155.10,FM,P,FIRE,1\n");
    auto_reset(460300000u, RADIO_DV);
    set_open(460300000u, 0);
    run_auto(200);
    took = until_found(30000);
    CHECK_EQ(sc.det, 2);
    CHECK_EQ(list.ch[0].mode, RADIO_DV);
    CHECK(visits(155100000u) >= 1);                             /* looked at meanwhile */
    for (int i = 1; i < r.n_visit; i++)
        if (r.visit_hz[i] == 460300000u)
            CHECK(am.tuned_mode[i] != RADIO_FM);                /* back in a digital try */
    CHECK_EQ(am.n_det, 6);
    CHECK(scanner_cur(&sc)->hz == 460300000u);

    /* the squelch shut through the whole search (the digital modes' own is
     * the decoder's, and only the right one hears it): looked for to the end */
    begin(two);
    auto_reset(460300000u, RADIO_DV);
    am.deaf = 1;
    set_open(460300000u, 0);
    run_auto(200);
    until_found(20000);
    CHECK_EQ(r.ended, 0);
    CHECK_EQ(list.ch[0].mode, RADIO_DV);
    run_auto(5000);
    CHECK_EQ(r.ended, 0);
    /* and a call held that ends: in FM again, for one in another mode */
    scanner_hold(&sc, 1);
    set_open(0, 0);
    run_auto(SCNR_RESUME_MS + 2000);
    CHECK_EQ(r.ended, 1);
    CHECK_EQ(r.hz, 460300000u);
    CHECK_EQ(am.mode, RADIO_FM);
    am.air_mode = RADIO_DMR;
    set_open(460300000u, 0);
    run_auto(200);
    until_found(20000);
    CHECK_EQ(r.heard, 2);
    CHECK_EQ(list.ch[0].mode, RADIO_DMR);

    /* a digital call, its channel left for looks at the priority one: each
     * time the decoder takes 0.6 s to find it again, and it is not ended */
    begin("460.30,DMR,A,PD\n155.10,DMR,P,FIRE,1\nSET,RESUME_S,1\nSET,PRIORITY_S,4\n");
    auto_reset(460300000u, RADIO_DMR);
    am.deaf = 600;
    set_open(460300000u, 0);
    run_auto(30000);
    CHECK(visits(155100000u) >= 4);
    CHECK_EQ(r.heard, 1);
    CHECK_EQ(r.ended, 0);
    /* and ended when it ends: looks as often as the resume delay is long
     * (both 2 s, the defaults) do not put that off for ever */
    begin("460.30,DMR,A,PD\n155.10,FM,P,FIRE,1\n");
    auto_reset(460300000u, RADIO_DMR);
    am.deaf = 600;
    set_open(460300000u, 0);
    run_auto(10000);
    CHECK_EQ(r.heard, 1);
    CHECK_EQ(r.ended, 0);
    set_open(0, 0);
    run_auto(2 * (SCNR_RESUME_MS + 600));
    CHECK_EQ(r.ended, 1);

    /* a radio slower to change mode than a try: each try's time runs from
     * when the radio is in its mode, so the mode on the air is still found */
    begin(two);
    auto_reset(460300000u, RADIO_NXDN96);
    am.lag = SCNR_TRY_MS + 200;
    set_open(460300000u, 0);
    run_auto(200);
    until_found(20000);
    CHECK_EQ(list.ch[0].mode, RADIO_NXDN96);
    CHECK(!(list.ch[0].flags & SCNR_ANALOG));
    CHECK_EQ(am.n_det, 3);

    /* a channel of one mode: never searched */
    begin(five);
    auto_reset(460100000u, RADIO_DMR);
    set_open(460100000u, 0);
    run_auto(5000);
    CHECK_EQ(r.heard, 1);
    CHECK_EQ(am.n_det, 0);
    CHECK_EQ(list.ch[2].mode, RADIO_P25);
    /* nor anything while not receiving */
    begin(two);
    auto_reset(460300000u, RADIO_DMR);
    run_auto(3000);
    CHECK_EQ(am.n_det, 0);
}

int main(void)
{
    test_parse();
    test_from_mem();
    test_rotation_groups();
    test_resume_hold();
    test_lockout();
    test_busy_skip();
    test_skip();
    test_busy_skip_pri(pri_list);
    test_priority();
    test_log_line();
    test_log_card();
    test_saved();
    test_saved_settings();
    test_cellular();
    test_set_times();
    test_codes();
    test_kind();
    test_auto();
    return check_done("test_scanner");
}
