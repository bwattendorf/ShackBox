/* modes/dv_filter.c: the DV modes' receive filters, their settings, the
 * page's values and USE HEARD. IDs here are made up. */
#include <stddef.h>
#include "host.h"
#include "../modes/dv_filter.c"

static struct dv_filter any(void)
{
    struct dv_filter f = { -1, 0, 0, 0, -1, 0, -1, { 0 } };

    return f;
}

/* the defaults pass everything, as the receivers did before */
static void defaults(void)
{
    struct dv_filter f = dv_filter;

    for (int cc = 0; cc < 16; cc++)
        CHECK(dvf_dmr_cc_ok(&f, cc));
    CHECK(dvf_dmr_ts_ok(&f, 0) && dvf_dmr_ts_ok(&f, 1));
    CHECK(!dvf_dmr_tg_on(&f));
    CHECK(dvf_dmr_lc_ok(&f, 0, 1234567) && dvf_dmr_lc_ok(&f, 1, 99));
    CHECK(dvf_ysf_ok(&f, 0) && dvf_ysf_ok(&f, 42) && dvf_ysf_ok(&f, 127));
    CHECK(dvf_p25_ok(&f, 0) && dvf_p25_ok(&f, 0x293) && dvf_p25_ok(&f, 0xFFF));
    CHECK(dvf_nxdn_ok(&f, 0) && dvf_nxdn_ok(&f, 63));
    CHECK(dvf_m17_ok(&f, 0) && dvf_m17_ok(&f, 15));
    for (int m = 0; m < DVF_N; m++)
        CHECK_EQ(dv_heard[m].code, -1);
}

static void dmr(void)
{
    struct dv_filter f = any();

    f.dmr_cc = 3;
    CHECK(dvf_dmr_cc_ok(&f, 3));
    CHECK(!dvf_dmr_cc_ok(&f, 1));
    CHECK(!dvf_dmr_cc_ok(&f, 0));
    f.dmr_ts = 2;
    CHECK(dvf_dmr_ts_ok(&f, 1));        /* timeslot 2 */
    CHECK(!dvf_dmr_ts_ok(&f, 0));
    f.dmr_ts = 1;
    CHECK(dvf_dmr_ts_ok(&f, 0) && !dvf_dmr_ts_ok(&f, 1));
    f.dmr_ts = 7;                       /* not a value: both */
    CHECK(dvf_dmr_ts_ok(&f, 0) && dvf_dmr_ts_ok(&f, 1));
    f.dmr_tg = 23456;
    CHECK(dvf_dmr_tg_on(&f));
    CHECK(dvf_dmr_lc_ok(&f, 1, 23456));
    CHECK(!dvf_dmr_lc_ok(&f, 1, 23457));
    CHECK(!dvf_dmr_lc_ok(&f, 0, 23456));        /* a private call to that number */
}

static void others(void)
{
    struct dv_filter f = any();

    f.ysf_dgid = 42;
    CHECK(dvf_ysf_ok(&f, 42) && !dvf_ysf_ok(&f, 0) && !dvf_ysf_ok(&f, 41));
    f.p25_nac = 0x293;
    CHECK(dvf_p25_ok(&f, 0x293) && !dvf_p25_ok(&f, 0x292) && !dvf_p25_ok(&f, 0xF7E));
    f.p25_nac = 0xF7E;                  /* the standard's "any" */
    CHECK(dvf_p25_ok(&f, 0x001) && dvf_p25_ok(&f, 0xABC));
    f.p25_nac = 0xF7F;
    CHECK(dvf_p25_ok(&f, 0x123));
    f.nxdn_ran = 5;
    CHECK(dvf_nxdn_ok(&f, 5) && !dvf_nxdn_ok(&f, 6) && !dvf_nxdn_ok(&f, 0));
    f.m17_can = 0;
    CHECK(dvf_m17_ok(&f, 0) && !dvf_m17_ok(&f, 1));
    f.m17_can = 15;
    CHECK(dvf_m17_ok(&f, 15) && !dvf_m17_ok(&f, 0));
}

/* the LSF's CAN, as m17_core.c's m17_lsf_make() puts it */
static void m17_can(void)
{
    for (int can = 0; can < 16; can++) {
        uint8_t lsf[30] = { 0 };

        lsf[12] = (uint8_t)((can >> 1) & 0x07);
        lsf[13] = (uint8_t)(0x05 | ((can & 1) << 7));
        CHECK_EQ(dvf_m17_can(lsf), can);
        lsf[12] |= 0xF8;                /* the reserved and other bits: not it */
        lsf[13] |= 0x7F;
        CHECK_EQ(dvf_m17_can(lsf), can);
    }
}

static void settings_fields(void)
{
    struct settings s;
    struct dv_filter f = any(), g;

    CHECK_EQ((int)offsetof(struct settings, dv_dmr_tg), 168);
    /* the filters end at byte 178 (179 is padding): fields added later go
     * after them, so files saved with them keep them where they were */
    CHECK_EQ((int)offsetof(struct settings, dv_m17_can), 178);
    CHECK_EQ((int)(sizeof(struct settings) >= 180), 1);
    memset(&s, 0, sizeof s);            /* an older file: none of them */
    g = any();
    g.dmr_cc = 9;
    dvf_load(&g, &s);
    CHECK_EQ(g.dmr_cc, -1);
    CHECK_EQ(g.dmr_ts, 0);
    CHECK_EQ(g.dmr_tg, 0);
    CHECK_EQ(g.ysf_dgid, 0);
    CHECK_EQ(g.p25_nac, -1);
    CHECK_EQ(g.nxdn_ran, 0);
    CHECK_EQ(g.m17_can, -1);

    f.dmr_cc = 0;                       /* 0 is a colour code, not "any" */
    f.dmr_ts = 2;
    f.dmr_tg = 9999999;
    f.ysf_dgid = 99;
    f.p25_nac = 0;
    f.nxdn_ran = 63;
    f.m17_can = 0;
    dvf_store(&f, &s);
    g = any();
    dvf_load(&g, &s);
    CHECK_EQ(g.dmr_cc, 0);
    CHECK_EQ(g.dmr_ts, 2);
    CHECK_EQ(g.dmr_tg, 9999999);
    CHECK_EQ(g.ysf_dgid, 99);
    CHECK_EQ(g.p25_nac, 0);
    CHECK_EQ(g.nxdn_ran, 63);
    CHECK_EQ(g.m17_can, 0);

    /* values out of range (a damaged file): any */
    s.dv_dmr_cc = 17;
    s.dv_dmr_ts = 3;
    s.dv_dmr_tg = 0x1000000;
    s.dv_ysf_dgid = 100;
    s.dv_p25_nac = 0x1001;
    s.dv_nxdn_ran = 64;
    s.dv_m17_can = 255;
    dvf_load(&g, &s);
    CHECK_EQ(g.dmr_cc, -1);
    CHECK_EQ(g.dmr_ts, 0);
    CHECK_EQ(g.dmr_tg, 0);
    CHECK_EQ(g.ysf_dgid, 0);
    CHECK_EQ(g.p25_nac, -1);
    CHECK_EQ(g.nxdn_ran, 0);
    CHECK_EQ(g.m17_can, -1);
    s.dv_p25_nac = 0x1000;              /* NAC FFF */
    dvf_load(&g, &s);
    CHECK_EQ(g.p25_nac, 0xFFF);
}

static void steps(void)
{
    CHECK_EQ(dvf_step(DVF_F_DMR_CC, -1, 1), 0);
    CHECK_EQ(dvf_step(DVF_F_DMR_CC, 15, 1), -1);
    CHECK_EQ(dvf_step(DVF_F_DMR_CC, -1, -1), 15);
    CHECK_EQ(dvf_step(DVF_F_DMR_CC, 0, -1), -1);
    CHECK_EQ(dvf_step(DVF_F_DMR_CC, 3, 17), 3);         /* round the ring of 17 */
    CHECK_EQ(dvf_step(DVF_F_DMR_TS, 0, 1), 1);
    CHECK_EQ(dvf_step(DVF_F_DMR_TS, 2, 1), 0);
    CHECK_EQ(dvf_step(DVF_F_DMR_TG, 0, -1), (int)DVF_DMR_TG_MAX);
    CHECK_EQ(dvf_step(DVF_F_DMR_TG, (int)DVF_DMR_TG_MAX, 1), 0);
    CHECK_EQ(dvf_step(DVF_F_DMR_TG, 91, 10), 101);
    CHECK_EQ(dvf_step(DVF_F_YSF_DGID, 99, 1), 0);
    CHECK_EQ(dvf_step(DVF_F_YSF_DGID, 0, -1), 99);
    CHECK_EQ(dvf_step(DVF_F_P25_NAC, -1, 1), 0);
    CHECK_EQ(dvf_step(DVF_F_P25_NAC, 0xFFF, 1), -1);
    CHECK_EQ(dvf_step(DVF_F_NXDN_RAN, 63, 1), 0);
    CHECK_EQ(dvf_step(DVF_F_M17_CAN, 15, 2), 0);
    CHECK_EQ(dvf_step(DVF_F_M17_CAN, 200, 1), 0);       /* out of range: from any */
    CHECK_EQ(dvf_step(99, 5, 1), 0);
    CHECK_EQ(dvf_step(-1, 5, 1), 0);
    CHECK_EQ(dvf_any(DVF_F_DMR_CC), -1);
    CHECK_EQ(dvf_any(DVF_F_YSF_DGID), 0);
    CHECK_EQ(dvf_any(42), 0);
}

static void heard_and_use(void)
{
    struct dv_filter f = any();
    struct dv_heard h = { .code = -1 };
    uint32_t seen;

    /* nothing heard: nothing taken */
    for (int k = 0; k < DVF_F_N; k++)
        CHECK(!dvf_use_heard(&f, k, &h));
    CHECK(!dvf_use_heard(&f, 99, &h));
    CHECK_EQ(f.dmr_cc, -1);

    dvf_heard_code(DVF_DMR, 7);
    dvf_heard_ts(2);
    dvf_heard_ids(DVF_DMR, 1, 1234567, 3100);
    seen = dv_heard[DVF_DMR].seen;
    dvf_heard_ids(DVF_DMR, 1, 1234567, 3100);   /* the same again: no redraw */
    CHECK_EQ(dv_heard[DVF_DMR].seen, seen);
    CHECK(dvf_use_heard(&f, DVF_F_DMR_CC, &dv_heard[DVF_DMR]));
    CHECK(dvf_use_heard(&f, DVF_F_DMR_TS, &dv_heard[DVF_DMR]));
    CHECK(dvf_use_heard(&f, DVF_F_DMR_TG, &dv_heard[DVF_DMR]));
    CHECK_EQ(f.dmr_cc, 7);
    CHECK_EQ(f.dmr_ts, 2);
    CHECK_EQ(f.dmr_tg, 3100);
    dvf_heard_ids(DVF_DMR, 0, 1234567, 7654321);        /* a private call: no TG to take */
    CHECK(!dvf_use_heard(&f, DVF_F_DMR_TG, &dv_heard[DVF_DMR]));
    CHECK_EQ(f.dmr_tg, 3100);

    /* DMR's color codes counted, the same one again too (a code plug
     * channel's COLOR CODE FREE: is it in use now), and no other mode's */
    {
        int cc = 0;
        uint32_t n = dvf_dmr_codes(&cc);

        CHECK_EQ(cc, 7);
        dvf_heard_code(DVF_DMR, 7);
        CHECK_EQ(dvf_dmr_codes(&cc), n + 1);
        dvf_heard_code(DVF_DMR, 3);
        CHECK_EQ(dvf_dmr_codes(&cc), n + 2);
        CHECK_EQ(cc, 3);
        dvf_heard_code(DVF_P25, 5);
        CHECK_EQ(dvf_dmr_codes(&cc), n + 2);
        CHECK_EQ(cc, 3);
    }

    dvf_heard_code(DVF_YSF, 42);
    CHECK(dvf_use_heard(&f, DVF_F_YSF_DGID, &dv_heard[DVF_YSF]));
    CHECK_EQ(f.ysf_dgid, 42);
    dvf_heard_code(DVF_YSF, 0);         /* DG-ID 0 heard: "all" is no filter to take */
    CHECK(!dvf_use_heard(&f, DVF_F_YSF_DGID, &dv_heard[DVF_YSF]));
    dvf_heard_code(DVF_YSF, 120);       /* past 99 */
    CHECK(!dvf_use_heard(&f, DVF_F_YSF_DGID, &dv_heard[DVF_YSF]));
    CHECK_EQ(f.ysf_dgid, 42);

    dvf_heard_code(DVF_P25, 0x293);
    CHECK(dvf_use_heard(&f, DVF_F_P25_NAC, &dv_heard[DVF_P25]));
    CHECK_EQ(f.p25_nac, 0x293);
    dvf_heard_code(DVF_NXDN, 12);
    CHECK(dvf_use_heard(&f, DVF_F_NXDN_RAN, &dv_heard[DVF_NXDN]));
    CHECK_EQ(f.nxdn_ran, 12);
    dvf_heard_code(DVF_M17, 0);
    CHECK(dvf_use_heard(&f, DVF_F_M17_CAN, &dv_heard[DVF_M17]));
    CHECK_EQ(f.m17_can, 0);

    /* callsigns: cut to the field, unprintable as '?' */
    dvf_heard_call(DVF_M17, 0, "N0CALL");
    CHECK_STR(dv_heard[DVF_M17].src_call, "N0CALL");
    dvf_heard_call(DVF_YSF, 1, "ABCDEFGHIJKLMNOP");
    CHECK_STR(dv_heard[DVF_YSF].dst_call, "ABCDEFGHIJK");
    dvf_heard_call(DVF_YSF, 0, "A\001B");
    CHECK_STR(dv_heard[DVF_YSF].src_call, "A?B");
    dvf_heard_call(DVF_YSF, 0, 0);      /* nothing: kept */
    CHECK_STR(dv_heard[DVF_YSF].src_call, "A?B");
    dvf_heard_call(9, 0, "X");          /* not a mode: nothing */
    dvf_heard_code(-1, 3);
    dvf_heard_ids(DVF_N, 1, 1, 1);
    dvf_heard_pass(DVF_N, 1);

    dvf_heard_pass(DVF_P25, 1);
    dvf_heard_pass(DVF_P25, 0);
    dvf_heard_pass(DVF_P25, 0);
    CHECK_EQ(dv_heard[DVF_P25].passed, 1);
    CHECK_EQ(dv_heard[DVF_P25].blocked, 2);
}

static void texts(void)
{
    char t[16];

    dvf_text(DVF_F_DMR_CC, -1, t, sizeof t);
    CHECK_STR(t, "ANY");
    dvf_text(DVF_F_DMR_CC, 0, t, sizeof t);
    CHECK_STR(t, "0");
    dvf_text(DVF_F_DMR_TS, 0, t, sizeof t);
    CHECK_STR(t, "BOTH");
    dvf_text(DVF_F_DMR_TS, 2, t, sizeof t);
    CHECK_STR(t, "2");
    dvf_text(DVF_F_DMR_TG, 0, t, sizeof t);
    CHECK_STR(t, "ANY");
    dvf_text(DVF_F_DMR_TG, 3100, t, sizeof t);
    CHECK_STR(t, "3100");
    dvf_text(DVF_F_YSF_DGID, 0, t, sizeof t);
    CHECK_STR(t, "ALL");
    dvf_text(DVF_F_P25_NAC, 0x29, t, sizeof t);
    CHECK_STR(t, "029");
    dvf_text(DVF_F_P25_NAC, 0xF7E, t, sizeof t);
    CHECK_STR(t, "F7E any");
    dvf_text(DVF_F_P25_NAC, -1, t, sizeof t);
    CHECK_STR(t, "ANY");
    dvf_text(DVF_F_M17_CAN, 99, t, sizeof t);   /* out of range: as any */
    CHECK_STR(t, "ANY");
    dvf_text(DVF_F_NXDN_RAN, 5, t, 2);  /* short: cut */
    CHECK_STR(t, "5");
    dvf_text(DVF_F_DMR_TG, 3100, t, 3);
    CHECK_STR(t, "31");
    dvf_text(DVF_F_DMR_CC, 1, t, 0);    /* no room: nothing written */
}

static void get_set(void)
{
    struct dv_filter f = any();

    for (int k = 0; k < DVF_F_N; k++) {
        dvf_set(&f, k, 5);
        CHECK_EQ(dvf_get(&f, k), k == DVF_F_DMR_TS ? 0 : 5);   /* TS 5: both */
        dvf_set(&f, k, dvf_any(k));
        CHECK_EQ(dvf_get(&f, k), dvf_any(k));
    }
    dvf_set(&f, 99, 5);
    CHECK_EQ(dvf_get(&f, 99), 0);
    dvf_set(&f, DVF_F_DMR_TG, -5);
    CHECK_EQ(f.dmr_tg, 0);
}

/* DMR's RX group list (bytes 764..775): with a talk group set, up to
 * three more heard; with ANY every call plays and the list waits; the
 * entry's text parsed strictly; kept in the settings and read back, a
 * damaged byte never a talk group out of range. Talk groups made up. */
static void group_list(void)
{
    struct dv_filter f = any(), was;
    struct settings s;
    char t[40];

    /* empty list: as before (only the talk group) */
    f.dmr_tg = 3100;
    CHECK(dvf_dmr_lc_ok(&f, 1, 3100));
    CHECK(!dvf_dmr_lc_ok(&f, 1, 9));
    CHECK_EQ(dvf_group_count(&f), 0);
    dvf_group_text(&f, t, sizeof t);
    CHECK_STR(t, "-");

    CHECK_EQ(dvf_group_parse(&f, "9 91/310"), 0);
    CHECK_EQ(dvf_group_count(&f), 3);
    dvf_group_text(&f, t, sizeof t);
    CHECK_STR(t, "9 91 310");
    CHECK(dvf_dmr_lc_ok(&f, 1, 3100));
    CHECK(dvf_dmr_lc_ok(&f, 1, 9) && dvf_dmr_lc_ok(&f, 1, 91) && dvf_dmr_lc_ok(&f, 1, 310));
    CHECK(!dvf_dmr_lc_ok(&f, 1, 92));
    CHECK(!dvf_dmr_lc_ok(&f, 0, 9));    /* a private call to that ID: not a group call */
    CHECK(!dvf_dmr_lc_ok(&f, 1, 0));
    CHECK(dvf_dmr_tg_on(&f));
    /* ANY: everything plays, the list kept */
    f.dmr_tg = 0;
    CHECK(!dvf_dmr_tg_on(&f));
    CHECK(dvf_dmr_lc_ok(&f, 1, 92) && dvf_dmr_lc_ok(&f, 0, 1234567));
    CHECK_EQ(dvf_group_count(&f), 3);
    f.dmr_tg = 3100;

    /* refused: f unchanged */
    {
        static const char *const bad[] = { "9 91 310 4", "0", "16777216", "123456789", "9a", "x",
                                           "9,91", "- 9", "--", "9 -", "/", "99999999" };

        was = f;
        for (int i = 0; i < (int)(sizeof bad / sizeof bad[0]); i++) {
            CHECK_EQ(dvf_group_parse(&f, bad[i]), -1);
            CHECK(!memcmp(&f, &was, sizeof f));
        }
    }
    /* accepted edge cases */
    CHECK_EQ(dvf_group_parse(&f, " 16776415 "), 0);
    CHECK_EQ((int)f.dmr_tg_more[0], 16776415);
    CHECK_EQ((int)(f.dmr_tg_more[1] | f.dmr_tg_more[2]), 0);
    CHECK_EQ(dvf_group_parse(&f, "16777215"), 0);   /* the largest 24-bit ID */
    CHECK_EQ(dvf_group_parse(&f, "-"), 0);
    CHECK_EQ(dvf_group_count(&f), 0);
    CHECK_EQ(dvf_group_parse(&f, "1 2"), 0);
    CHECK_EQ(dvf_group_parse(&f, ""), 0);
    CHECK_EQ(dvf_group_count(&f), 0);
    CHECK_EQ(dvf_group_parse(&f, 0), 0);
    /* the text goes back through the parse unchanged */
    CHECK_EQ(dvf_group_parse(&f, "1 16777215 42"), 0);
    dvf_group_text(&f, t, sizeof t);
    was = f;
    CHECK_EQ(dvf_group_parse(&f, t), 0);
    CHECK(!memcmp(&f, &was, sizeof f));
    dvf_group_text(&f, t, 6);           /* short buffer: cut, NUL-ended */
    CHECK_EQ((int)strlen(t) < 6, 1);

    /* the settings: kept and read back */
    memset(&s, 0, sizeof s);
    CHECK_EQ(dvf_group_parse(&f, "9 91"), 0);
    dvf_store(&f, &s);
    CHECK_EQ((int)s.dv_dmr_tg_more[0], 9);
    CHECK_EQ((int)s.dv_dmr_tg_more[1], 91);
    CHECK_EQ((int)s.dv_dmr_tg_more[2], 0);
    CHECK_EQ((int)s.dv_dmr_tg, 3100);
    was = any();
    dvf_load(&was, &s);
    CHECK(!memcmp(&was, &f, sizeof f));
    /* an older file: the list empty, the filter as before */
    memset(&s, 0, sizeof s);
    s.dv_dmr_tg = 3100;
    dvf_load(&f, &s);
    CHECK_EQ(dvf_group_count(&f), 0);
    CHECK(!dvf_dmr_lc_ok(&f, 1, 9));
    /* damaged bytes: out of range dropped, the rest moved up */
    s.dv_dmr_tg_more[0] = 0xFFFFFFFFu;
    s.dv_dmr_tg_more[1] = 0;
    s.dv_dmr_tg_more[2] = 777;
    dvf_load(&f, &s);
    CHECK_EQ((int)f.dmr_tg_more[0], 777);
    CHECK_EQ((int)(f.dmr_tg_more[1] | f.dmr_tg_more[2]), 0);
    for (uint32_t r = 1, i = 0; i < 20000; i++) {   /* any bytes: only valid talk groups */
        r = r * 1103515245u + 12345u;
        s.dv_dmr_tg_more[i % 3] = r ^ (r << 7);
        dvf_load(&f, &s);
        for (int k = 0; k < DVF_DMR_GROUP_MORE; k++)
            CHECK(f.dmr_tg_more[k] <= DVF_DMR_TG_MAX);
    }
}

int main(void)
{
    defaults();
    dmr();
    others();
    m17_can();
    settings_fields();
    steps();
    heard_and_use();
    texts();
    get_set();
    group_list();
    return check_done("test_dv_filter");
}
