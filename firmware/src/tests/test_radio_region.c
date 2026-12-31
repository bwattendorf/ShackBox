/* radio_region.c: E or J, from the sub-CPU's version and the EEPROM's tag,
 * and what that does to tx_guard. The records here are written out from
 * the observed behaviour of the stock radio (radio_region.h), not from the
 * code under test. */
#include "host.h"
#include "lib.h"
#include "../drivers/tx_guard.c"
#include "../app/radio_region.c"

/* The tests here were written for transmit allowed: each fresh start
 * also turns SET > Function > Transmit ON and Max TX Power to 100 %, so
 * the build's ceiling (TX_GUARD_POWER_MAX_PCT) is the one in force.
 * test_tx_enable.c checks the switch OFF and the default (100 %) themselves. */
static void init_transmit_on(void)
{
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_set_max_power(100);
}
#define tx_guard_init init_transmit_on

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

/* -------------------------------------------- the sub-CPU and the EEPROM */

static uint8_t regs[SUBLINK_REGS];
static struct sublink_stats stats;

const uint8_t *sublink_regs(void)
{
    return regs;
}

const struct sublink_stats *sublink_stats(void)
{
    return &stats;
}

static uint8_t ee[EEPROM_SIZE];
static int ee_answers = 1;
static int ee_reads, ee_outside;        /* reads, and reads outside the two records */

int eeprom_read(uint32_t addr, uint8_t *buf, int n)
{
    ee_reads++;
    if (!((addr == RADIO_REGION_EE_TAG && n == 16) || (addr == RADIO_REGION_EE_CODE && n == 4)))
        ee_outside++;
    if (addr + (uint32_t)n > 0x3FF50 && addr < 0x3FF6E)
        ee_outside += 100;              /* the serial number: never */
    if (!ee_answers || addr + (uint32_t)n > EEPROM_SIZE)
        return -1;
    memcpy(buf, ee + addr, n);
    return 0;
}

/* the destination code: a made-up one (no entry in radio_region_codes)
 * at each power_on; us_codes() the US radio's, both records */
static const uint8_t made_up_sub[3] = { 0x12, 0x34, 0x56 }, made_up_ee[4] = { 0x12, 0x34, 0x56, 0x00 };
static uint8_t sub_code[3];

static void codes(const uint8_t *sub, const uint8_t *e)
{
    memcpy(sub_code, sub, 3);
    memcpy(ee + RADIO_REGION_EE_CODE, e, 4);
}

static void us_codes(void)
{
    static const uint8_t sub[3] = { 0xf1, 0x4f, 0x70 }, e[4] = { 0xf1, 0x4f, 0x70, 0x00 };

    codes(sub, e);
}

/* the sub-CPU's block: its code, then its version "120x00101y00" */
static void sub_block(char a, char b)
{
    const uint8_t *code = sub_code;
    char v[13];

    memset(regs, 0, sizeof regs);
    memcpy(regs, code, 3);
    format(v, sizeof v, "120%c00101%c00", a, b);
    memcpy(regs + 3, v, 12);
}

static void ee_tag(const char *t)
{
    memset(ee + RADIO_REGION_EE_TAG, 0xFF, 16);
    memcpy(ee + RADIO_REGION_EE_TAG, t, strlen(t) < 16 ? strlen(t) : 16);
}

/* power-on: nothing read, tx_guard as at start, the app's hold */
static void power_on(void)
{
    codes(made_up_sub, made_up_ee);
    memset(&rr, 0, sizeof rr);
    blocks_seen = 0;
    stats.blocks = 0;
    ee_answers = 1;
    ee_reads = ee_outside = 0;
    host_text_clear();
    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    radio_region_begin();
}

/* the gui task's polls, every 100 ms, from @from to @to ms */
static void polls(uint32_t from, uint32_t to)
{
    for (uint32_t t = from; t <= to; t += 100)
        radio_region_poll(t);
}

static int keys(uint32_t hz, int mode)
{
    return tx_guard_may_key(TXG_SRC_MIC, hz, mode, 0);
}

/* ------------------------------------------------------------- parsing */

static void parsing(void)
{
    static const uint8_t blank[16] = { 0 };
    uint8_t t[16];

    /* the tag */
    CHECK_EQ(radio_region_tag_letter((const uint8_t *)"SX4075 V4.51-E00"), 'E');
    CHECK_EQ(radio_region_tag_letter((const uint8_t *)"SX4075 V4.51-J00"), 'J');
    CHECK_EQ(radio_region_tag_letter((const uint8_t *)"SX4075 V1.40-J00"), 'J');
    memcpy(t, "Partial\377\377\377\377\377\377\377\377\377", 16);  /* after a stock reset */
    CHECK_EQ(radio_region_tag_letter(t), 0);
    memcpy(t, "VFO Rst\0\0\0\0\0\0\0\0\0", 16);
    CHECK_EQ(radio_region_tag_letter(t), 0);
    memset(t, 0xFF, 16);                        /* blank */
    CHECK_EQ(radio_region_tag_letter(t), 0);
    CHECK_EQ(radio_region_tag_letter(blank), 0);
    CHECK_EQ(radio_region_tag_letter((const uint8_t *)"SX4075 V4.51-K00"), 0);  /* no such region */
    CHECK_EQ(radio_region_tag_letter((const uint8_t *)"SX4075 V4.51 E00"), 0);
    CHECK_EQ(radio_region_tag_letter((const uint8_t *)"SX4075 V4x51-E00"), 0);
    CHECK_EQ(radio_region_tag_letter((const uint8_t *)"SX4075 VA.51-E00"), 0);
    CHECK_EQ(radio_region_tag_letter((const uint8_t *)"SX4076 V4.51-J00"), 0);
    CHECK_EQ(radio_region_tag_letter((const uint8_t *)"sx4075 v4.51-J00"), 0);
    CHECK_EQ(radio_region_tag_letter((const uint8_t *)"SX4075 V1.91-000"), 0);  /* the factory tag */
    CHECK_EQ(radio_region_tag_letter((const uint8_t *)"SX4075 V4.51-e00"), 0);

    /* the sub-CPU's letter */
    sub_block('E', 'E');
    CHECK_EQ(radio_region_sub_letter(regs), 'E');
    sub_block('J', 'J');
    CHECK_EQ(radio_region_sub_letter(regs), 'J');
    sub_block('J', 'E');                        /* its two versions disagree */
    CHECK_EQ(radio_region_sub_letter(regs), '?');
    sub_block('E', 'J');
    CHECK_EQ(radio_region_sub_letter(regs), '?');
    sub_block('J', '0');                        /* the second not a letter: the first's */
    CHECK_EQ(radio_region_sub_letter(regs), 'J');
    sub_block('K', 'K');
    CHECK_EQ(radio_region_sub_letter(regs), '?');
    sub_block('e', 'e');
    CHECK_EQ(radio_region_sub_letter(regs), '?');
    memset(regs, 0, sizeof regs);               /* nothing there */
    CHECK_EQ(radio_region_sub_letter(regs), '?');
    sub_block('E', 'E');
    regs[4] = 'x';                              /* not a version */
    CHECK_EQ(radio_region_sub_letter(regs), '?');
}

/* -------------------------------------------------------- the decision */

static void decisions(void)
{
    enum { E = 0, JP = RADIO_REGION_JP, HOLD = RADIO_REGION_HOLD };
    /* every pair: the sub-CPU's letter (0: no report) and the tag's (0:
     * none, not read, or no letter) */
    static const struct { int sub, tag, want; } table[] = {
        { 'E', 'E', E },        { 'E', 'J', HOLD | JP }, { 'E', 0, E },
        { 'J', 'E', HOLD | JP }, { 'J', 'J', JP },       { 'J', 0, JP },
        { '?', 'E', HOLD },     { '?', 'J', JP },        { '?', 0, HOLD },
        { 0, 'E', HOLD },       { 0, 'J', HOLD | JP },   { 0, 0, HOLD },
    };

    for (int i = 0; i < (int)(sizeof table / sizeof table[0]); i++)
        CHECK_EQ(radio_region_decide(table[i].sub, table[i].tag), table[i].want);
    /* the rules behind the table, for any letters */
    for (int s = 0; s < 128; s++)
        for (int t = 0; t < 128; t++) {
            int v = radio_region_decide(s, t);

            CHECK_EQ(!!(v & JP), s == 'J' || t == 'J');      /* a J anywhere: Japan's plan */
            if ((s == 'E' && t != 'J') || (s == 'J' && t != 'E') || (s && s != 'E' && s != 'J' && t == 'J'))
                CHECK(!(v & HOLD));
            else
                CHECK(v & HOLD);                /* not told, or the records disagree */
        }
}

/* ------------------------------------------------- at start, end to end */

static void starts(void)
{
    char t[300];

    /* before anything: transmit held, nothing read yet */
    power_on();
    CHECK_EQ(tx_guard_held(), TXG_HOLD_WAIT);
    CHECK_EQ(keys(MHZ(146.52), RADIO_FM), TXG_REGION);
    radio_region_line(t, sizeof t);
    CHECK_STR(t, "checking");
    polls(0, 2000);
    CHECK_EQ(radio_region_get()->state, 0);
    CHECK_EQ(ee_reads, 0);                      /* nothing read before the sub-CPU reports */

    /* an E radio, its destination code the US radio's: the sub-CPU's block,
     * then a poll later the decision */
    power_on();
    us_codes();
    sub_block('E', 'E');
    ee_tag("SX4075 V4.51-E00");
    polls(0, 300);
    stats.blocks = 1;
    radio_region_poll(400);
    CHECK_EQ(radio_region_get()->state, 0);     /* the block may be half in yet */
    radio_region_poll(500);
    CHECK_EQ(radio_region_get()->state, 1);
    CHECK_EQ(radio_region_get()->verdict, 0);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_NONE);
    CHECK(!tx_guard_radio_jp());
    CHECK_EQ(tx_guard_region(), TXG_REGION_US);
    CHECK_EQ(keys(MHZ(146.52), RADIO_FM), TXG_OK);  /* as before: the US plan */
    CHECK_EQ(ee_outside, 0);
    CHECK_EQ(ee_reads, 2);
    radio_region_line(t, sizeof t);
    CHECK_STR(t, "E (export)");
    /* once: later polls read nothing more */
    polls(600, 20000);
    CHECK_EQ(ee_reads, 2);

    /* an E radio whose tag a stock reset left as "Partial": E still */
    power_on();
    sub_block('E', 'E');
    ee_tag("Partial");
    stats.blocks = 1;
    polls(0, 200);
    CHECK_EQ(radio_region_get()->verdict, 0);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_NONE);

    /* a J radio: Japan's plan, locked */
    power_on();
    sub_block('J', 'J');
    ee_tag("SX4075 V4.51-J00");
    stats.blocks = 1;
    polls(0, 200);
    CHECK_EQ(radio_region_get()->verdict, RADIO_REGION_JP);
    CHECK(tx_guard_radio_jp());
    CHECK_EQ(tx_guard_region(), TXG_REGION_JP);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_NONE);
    CHECK_EQ(keys(MHZ(145.0), RADIO_FM), TXG_OK);
    CHECK_EQ(keys(MHZ(146.52), RADIO_FM), TXG_OUT_OF_BAND);    /* US 2 m, not Japan's */
    CHECK_EQ(keys(MHZ(7.250), RADIO_CW), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 1), -1);       /* not even the USB console */
    radio_region_line(t, sizeof t);
    CHECK_STR(t, "J (Japan)");

    /* a J radio, the EEPROM not answering: the sub-CPU's word */
    power_on();
    sub_block('J', 'J');
    ee_answers = 0;
    stats.blocks = 1;
    polls(0, 200);
    CHECK_EQ(radio_region_get()->verdict, RADIO_REGION_JP);
    CHECK(tx_guard_radio_jp());
    CHECK_EQ(tx_guard_held(), TXG_HOLD_NONE);

    /* the records disagree: every keying refused until power-off, Japan's
     * plan as well */
    power_on();
    sub_block('E', 'E');
    ee_tag("SX4075 V4.51-J00");
    stats.blocks = 1;
    polls(0, 200);
    CHECK_EQ(radio_region_get()->verdict, RADIO_REGION_JP | RADIO_REGION_HOLD);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_STUCK);
    CHECK(tx_guard_radio_jp());
    CHECK_EQ(keys(MHZ(145.0), RADIO_FM), TXG_REGION);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(145.0), RADIO_FM, 0), TXG_REGION);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, MHZ(7.074), RADIO_USB, 1), TXG_REGION);
    tx_guard_clear();
    tx_guard_hold(TXG_HOLD_NONE);               /* nothing lets it go */
    CHECK_EQ(keys(MHZ(145.0), RADIO_FM), TXG_REGION);
    CHECK(host_text_has("not known: transmit refused until power-off"));
    radio_region_line(t, sizeof t);
    CHECK_STR(t, "not known: transmit off");

    power_on();
    sub_block('J', 'J');
    ee_tag("SX4075 V4.51-E00");
    stats.blocks = 1;
    polls(0, 200);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_STUCK);
    CHECK(tx_guard_radio_jp());

    /* the sub-CPU never reports: held from the timeout on */
    power_on();
    ee_tag("SX4075 V4.51-E00");
    polls(0, RADIO_REGION_WAIT_MS - 100);
    CHECK_EQ(radio_region_get()->state, 0);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_WAIT);
    radio_region_poll(RADIO_REGION_WAIT_MS);
    CHECK_EQ(radio_region_get()->state, 2);
    CHECK_EQ(radio_region_get()->sub, 0);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_STUCK);
    CHECK(!tx_guard_radio_jp());
    CHECK_EQ(keys(MHZ(146.52), RADIO_FM), TXG_REGION);
    /* its block after that: too late, held still */
    sub_block('E', 'E');
    stats.blocks = 1;
    polls(RADIO_REGION_WAIT_MS + 100, RADIO_REGION_WAIT_MS + 1000);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_STUCK);

    /* no report, a J tag: Japan's plan and held */
    power_on();
    ee_tag("SX4075 V4.51-J00");
    polls(0, RADIO_REGION_WAIT_MS);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_STUCK);
    CHECK(tx_guard_radio_jp());

    /* a sub-CPU version not understood, the tag J: Japan's plan */
    power_on();
    sub_block('K', 'K');
    ee_tag("SX4075 V4.51-J00");
    stats.blocks = 1;
    polls(0, 200);
    CHECK_EQ(radio_region_get()->verdict, RADIO_REGION_JP);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_NONE);
    CHECK(tx_guard_radio_jp());
    /* ... the tag E: held */
    power_on();
    sub_block('K', 'K');
    ee_tag("SX4075 V4.51-E00");
    stats.blocks = 1;
    polls(0, 200);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_STUCK);
}

/* ------------------------------------------------------ the console's */

static void report(void)
{
    char t[400];

    power_on();
    radio_region_report(t, sizeof t);
    CHECK_STR(t, "region: checking\n");

    /* an E radio whose code is not in the table (made up here): the narrowest */
    power_on();
    sub_block('E', 'E');
    ee_tag("SX4075 V4.51-E00");
    memcpy(ee + RADIO_REGION_EE_CODE, "\x12\x34\x56\x00", 4);
    stats.blocks = 1;
    polls(0, 200);
    radio_region_report(t, sizeof t);
    CHECK_STR(t, "region: E (export)\n"
                 "  sub-CPU: E, version \"120E00101E00\", code 12 34 56\n"
                 "  EEPROM tag: E, \"SX4075 V4.51-E00\"\n"
                 "  EEPROM code: 12 34 56 00\n"
                 "  transmit: band plan narrow (the code's: narrow), J lock no, region hold no\n");

    /* a J radio */
    power_on();
    sub_block('J', 'J');
    ee_tag("SX4075 V4.51-J00");
    stats.blocks = 1;
    polls(0, 200);
    radio_region_report(t, sizeof t);
    CHECK_STR(t, "region: J (Japan)\n"
                 "  sub-CPU: J, version \"120J00101J00\", code 12 34 56\n"
                 "  EEPROM tag: J, \"SX4075 V4.51-J00\"\n"
                 "  EEPROM code: 12 34 56 00\n"
                 "  transmit: band plan jp (the code's: jp), J lock yes, region hold no\n");

    /* "Partial" after a stock reset: the bytes past it shown as dots */
    power_on();
    sub_block('E', 'E');
    ee_tag("Partial");
    stats.blocks = 1;
    polls(0, 200);
    radio_region_report(t, sizeof t);
    CHECK_STR(t, "region: E (export)\n"
                 "  sub-CPU: E, version \"120E00101E00\", code 12 34 56\n"
                 "  EEPROM tag: -, \"Partial.........\"\n"
                 "  EEPROM code: 12 34 56 00\n"
                 "  transmit: band plan narrow (the code's: narrow), J lock no, region hold no\n");

    /* no report, no EEPROM */
    power_on();
    ee_answers = 0;
    polls(0, RADIO_REGION_WAIT_MS);
    radio_region_report(t, sizeof t);
    CHECK_STR(t, "region: not known: transmit off\n"
                 "  sub-CPU: no report in 15 s\n"
                 "  EEPROM tag: not read\n"
                 "  EEPROM code: not read\n"
                 "  transmit: band plan narrow (the code's: narrow), J lock no, region hold until power-off\n");

    /* a short buffer: cut, ended */
    radio_region_report(t, 20);
    CHECK_EQ(strlen(t), 19);
    radio_region_report(t, 1);
    CHECK_STR(t, "");
}

/* --------------------------------------- the transmit plan from the code */

/* an E radio with @sub and @e (EEPROM answering if @ee_ok), decided */
static void e_radio(const uint8_t *sub, const uint8_t *e, int ee_ok)
{
    power_on();
    codes(sub, e);
    sub_block('E', 'E');
    ee_tag("SX4075 V4.51-E00");
    ee_answers = ee_ok;
    stats.blocks = 1;
    polls(0, 200);
    CHECK_EQ(radio_region_get()->state, 1);
}

/* The start-up decision table (the HIGH fix of 2026-12-20): the US code
 * gets the US plan; anything else on an E radio the narrowest; a J radio
 * Japan's. Before the fix every E radio here got the US plan. */
static void plans_at_start(void)
{
    static const uint8_t us_sub[3] = { 0xf1, 0x4f, 0x70 }, us_ee[4] = { 0xf1, 0x4f, 0x70, 0x00 };
    uint8_t s[3], e[4];

    /* the table itself: the one entry, its plan, nothing for half a code */
    CHECK_EQ(radio_region_n_codes, 2);
    {                                   /* a radio sold in Spain (#215): Europe's plan, both records or none */
        static const uint8_t es_sub[3] = { 0xe9, 0x2f, 0x71 }, es_ee[4] = { 0xe9, 0x2f, 0x71, 0x00 };

        CHECK_EQ(radio_region_plan(es_sub, es_ee), TXG_REGION_EU);
        CHECK_EQ(radio_region_plan(es_sub, us_ee), TXG_REGION_NARROW);
        CHECK_EQ(radio_region_plan(us_sub, es_ee), TXG_REGION_NARROW);
        CHECK_EQ(radio_region_plan(es_sub, 0), TXG_REGION_NARROW);
    }
    CHECK_EQ(radio_region_plan(us_sub, us_ee), TXG_REGION_US);
    CHECK_EQ(radio_region_plan(0, us_ee), TXG_REGION_NARROW);
    CHECK_EQ(radio_region_plan(us_sub, 0), TXG_REGION_NARROW);
    CHECK_EQ(radio_region_plan(0, 0), TXG_REGION_NARROW);
    for (int i = 0; i < radio_region_n_codes; i++)
        CHECK(radio_region_codes[i].plan != TXG_REGION_JP && radio_region_codes[i].plan >= 0 &&
              radio_region_codes[i].plan < TXG_REGION_N);
    /* every single bit flipped in either record: not recognised */
    for (int bit = 0; bit < 56; bit++) {
        memcpy(s, us_sub, 3);
        memcpy(e, us_ee, 4);
        if (bit < 24)
            s[bit / 8] ^= (uint8_t)(1 << bit % 8);
        else
            e[(bit - 24) / 8] ^= (uint8_t)(1 << (bit - 24) % 8);
        CHECK_EQ(radio_region_plan(s, e), TXG_REGION_NARROW);
    }

    /* recognised US: the US plan, 146.52 and 7.25 MHz as before */
    e_radio(us_sub, us_ee, 1);
    CHECK_EQ(tx_guard_region(), TXG_REGION_US);
    CHECK_EQ(tx_guard_radio_plan(), TXG_REGION_US);
    CHECK_EQ(radio_region_get()->plan, TXG_REGION_US);
    CHECK_EQ(keys(MHZ(146.52), RADIO_FM), TXG_OK);
    CHECK_EQ(keys(MHZ(7.25), RADIO_CW), TXG_OK);
    CHECK(host_text_has("recognised: the us transmit plan"));
    /* an unknown code (a European radio's, say): the narrowest, where its
     * stock plan never transmits refused (CLAUDE.md's HIGH fix) */
    e_radio(made_up_sub, made_up_ee, 1);
    CHECK_EQ(tx_guard_region(), TXG_REGION_NARROW);
    CHECK_EQ(radio_region_get()->plan, TXG_REGION_NARROW);
    CHECK_EQ(keys(MHZ(146.52), RADIO_FM), TXG_OUT_OF_BAND);
    CHECK_EQ(keys(MHZ(445.0), RADIO_FM), TXG_OUT_OF_BAND);
    CHECK_EQ(keys(MHZ(7.25), RADIO_CW), TXG_OUT_OF_BAND);
    CHECK_EQ(keys(MHZ(3.9), RADIO_CW), TXG_OUT_OF_BAND);
    CHECK_EQ(keys(MHZ(52.5), RADIO_CW), TXG_OUT_OF_BAND);
    CHECK_EQ(keys(MHZ(1.805), RADIO_CW), TXG_OUT_OF_BAND);
    CHECK_EQ(keys(MHZ(145.5), RADIO_FM), TXG_OK);
    CHECK_EQ(keys(MHZ(14.2), RADIO_CW), TXG_OK);
    CHECK(host_text_has("not recognised: the narrowest"));
    /* the US sub-CPU code with another EEPROM copy, or the EEPROM not
     * read: both records or nothing */
    memcpy(e, us_ee, 4);
    e[3] = 0x01;
    e_radio(us_sub, e, 1);
    CHECK_EQ(tx_guard_region(), TXG_REGION_NARROW);
    e_radio(us_sub, us_ee, 0);
    CHECK_EQ(tx_guard_region(), TXG_REGION_NARROW);
    CHECK_EQ(tx_guard_held(), TXG_HOLD_NONE);       /* the sub-CPU's E: told */
    /* a J radio with the US code: Japan's, locked */
    power_on();
    us_codes();
    sub_block('J', 'J');
    ee_tag("SX4075 V4.51-J00");
    stats.blocks = 1;
    polls(0, 200);
    CHECK_EQ(tx_guard_region(), TXG_REGION_JP);
    CHECK_EQ(radio_region_get()->plan, TXG_REGION_JP);
    CHECK_EQ(keys(MHZ(146.52), RADIO_FM), TXG_OUT_OF_BAND);
    /* before the decision: held, and the narrowest */
    power_on();
    CHECK_EQ(tx_guard_region(), TXG_REGION_NARROW);
    CHECK_EQ(keys(MHZ(145.5), RADIO_FM), TXG_REGION);

    /* the operator's saved choice, read before or after the decision */
    for (int order = 0; order < 2; order++) {
        power_on();
        if (!order)
            tx_guard_load_region(TXG_SAVED_US);
        codes(made_up_sub, made_up_ee);
        sub_block('E', 'E');
        ee_tag("SX4075 V4.51-E00");
        stats.blocks = 1;
        polls(0, 200);
        if (order)
            tx_guard_load_region(TXG_SAVED_US);
        CHECK_EQ(tx_guard_region(), TXG_REGION_US);         /* widened from the console before */
        CHECK_EQ(tx_guard_radio_plan(), TXG_REGION_NARROW);
    }
    /* an old settings file (byte 313 = 0, which meant the US plan): the
     * code's plan, in either order */
    for (int order = 0; order < 2; order++) {
        power_on();
        if (!order)
            tx_guard_load_region(0);
        sub_block('E', 'E');
        ee_tag("SX4075 V4.51-E00");
        stats.blocks = 1;
        polls(0, 200);
        if (order)
            tx_guard_load_region(0);
        CHECK_EQ(tx_guard_region(), TXG_REGION_NARROW);
    }
    /* widening on the radio's plan: the USB console with Transmit OFF only */
    e_radio(made_up_sub, made_up_ee, 1);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 0), -1);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 1), -1);   /* Transmit ON here */
    tx_guard_set_enabled(0);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 1), 0);
    CHECK_EQ(tx_guard_region(), TXG_REGION_US);
}

int main(void)
{
    parsing();
    decisions();
    starts();
    report();
    plans_at_start();
    return check_done("test_radio_region");
}
