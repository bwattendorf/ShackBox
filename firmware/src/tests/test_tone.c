/* tone: FM's tone squelch on the ARM (drivers/tone_sql.c): the tables
 * against the SHARC's (dsp/tonesq.c, the program that uses them), the 5C
 * word for each mode, the settings bytes read safely and stored back,
 * the squelch's timing (open after 150 ms of the tone, not on a shorter
 * one, held through a fade under 200 ms, shut 200 ms after it is lost,
 * at once on a reverse burst or DCS's turn-off code, never on another
 * tone or code), and the screen's tag. */
#include "host.h"
#include <stdio.h>

#include "../drivers/tone_sql.c"
#include "../dsp/tonesq.h"

static void test_tables(void)
{
    int i, same = 1, rising = 1;

    for (i = 0; i < TONE_CTCSS_N; i++) {
        if (tone_ctcss_dhz[i] != tsq_ctcss_dhz[i])
            same = 0;
        if (i && tone_ctcss_dhz[i] <= tone_ctcss_dhz[i - 1])
            rising = 0;
    }
    CHECK(same);
    CHECK(rising);
    CHECK_EQ(TONE_CTCSS_N, TSQ_CTCSS_N);
    CHECK_EQ(tone_ctcss_dhz[TONE_CTCSS_DEFAULT], 885);
    for (i = 0, same = 1; i < TONE_DCS_N; i++)
        if (tone_dcs_codes[i] > 0777 || (i && tone_dcs_codes[i] <= tone_dcs_codes[i - 1]))
            same = 0;
    CHECK(same);
    CHECK_EQ(tone_dcs_index(023), 0);
    CHECK_EQ(tone_dcs_index(0754), TONE_DCS_N - 1);
    CHECK_EQ(tone_dcs_index(024), -1);
}

static void test_word(void)
{
    struct tone_cfg c = { TONE_OFF, 12, 023, 0 };

    CHECK_EQ(tone_word(&c, 0), 0x5C000000u);             /* nothing sent, no decoder */
    CHECK_EQ(tone_word(&c, 1), 0x5C080000u);             /* the burst only */
    c.mode = TONE_TONE;
    CHECK_EQ(tone_word(&c, 0), 0x5C000000u | 1u << 22 | 1000);  /* 100.0 Hz sent, no decoder */
    c.mode = TONE_TSQL;
    CHECK_EQ(tone_word(&c, 0), 0x5C000000u | 1u << 22 | 1u << 21 | 1000);
    c.ctcss = 0;
    CHECK_EQ(tone_word(&c, 0) & 0xFFF, 670u);
    c.ctcss = 49;
    CHECK_EQ(tone_word(&c, 0) & 0xFFF, 2541u);
    c.ctcss = 50;                                        /* not a tone: nothing */
    CHECK_EQ(tone_word(&c, 0), 0x5C000000u);
    c.mode = TONE_DTCS;
    CHECK_EQ(tone_word(&c, 0), 0x5C000000u | 2u << 22 | 1u << 20 | 023);
    c.dcs_inv = 1;
    c.dcs = 0754;
    CHECK_EQ(tone_word(&c, 0), 0x5C000000u | 2u << 22 | 1u << 20 | 1u << 9 | 0754);
    c.dcs = 024;                                         /* not a code: nothing */
    CHECK_EQ(tone_word(&c, 0), 0x5C000000u);
    /* never more than the word's 24 bits, and never the deviation field
     * (the SHARC's per-mode default) */
    c.dcs = 0754;
    CHECK_EQ(tone_word(&c, 1) & 0x3F000u, 0u);
}

static void test_bytes(void)
{
    struct tone_cfg c, d;
    uint8_t m, t, inv;
    uint16_t code;
    int mode, i, ok = 1;

    /* an older file: all 0 */
    tone_cfg_load(&c, 0, 0, 0, 0);
    CHECK_EQ(c.mode, TONE_OFF);
    CHECK_EQ(c.ctcss, TONE_CTCSS_DEFAULT);
    CHECK_EQ(c.dcs, 023);
    CHECK_EQ(c.dcs_inv, 0);
    /* all 0xFF, or any other branch's bytes: the defaults */
    tone_cfg_load(&c, 0xFF, 0xFF, 0xFFFF, 0xFF);
    CHECK_EQ(c.mode, TONE_OFF);
    CHECK_EQ(c.ctcss, TONE_CTCSS_DEFAULT);
    CHECK_EQ(c.dcs, 023);
    CHECK_EQ(c.dcs_inv, 0);
    for (i = 0; i < 256; i++) {
        tone_cfg_load(&c, (uint8_t)i, 51, 024, 1);
        if (c.mode != (i == TONE_SAVED_TONE ? TONE_TONE : i == TONE_SAVED_TSQL ? TONE_TSQL
                       : i == TONE_SAVED_DTCS ? TONE_DTCS : TONE_OFF) || c.ctcss != TONE_CTCSS_DEFAULT ||
            c.dcs != 023 || c.dcs_inv)
            ok = 0;
    }
    CHECK(ok);
    /* every setting stored and read back */
    for (mode = 0, ok = 1; mode < TONE_MODES; mode++)
        for (i = 0; i < TONE_DCS_N; i++) {
            c.mode = mode;
            c.ctcss = i % TONE_CTCSS_N;
            c.dcs = tone_dcs_codes[i];
            c.dcs_inv = i & 1;
            tone_cfg_store(&c, &m, &t, &code, &inv);
            tone_cfg_load(&d, m, t, code, inv);
            if (memcmp(&c, &d, sizeof c))
                ok = 0;
            if (mode == TONE_OFF && m != 0)
                ok = 0;
        }
    CHECK(ok);
}

/* the reading the SHARC sends (dsp/tonesq.c tsq_reading) */
static int r_ctcss(int idx, int burst)
{
    return (idx >= 0 ? idx + 1 : 0) | (burst ? 1 << 6 : 0);
}

static int r_dcs(int code, int inv, int there, int off)
{
    return 1 << 14 | (there ? 1 << 13 : 0) | (off ? 1 << 12 : 0) | (inv ? 1 << 9 : 0) | code;
}

/* @ms of @reading every 10 ms (the ARM's squelch poll) from *now; the
 * time it first opened (-1 never) and whether it is open at the end */
static int run(struct tone_gate *g, const struct tone_cfg *c, int reading, int ms, uint32_t *now, int *open_at)
{
    int o = g->open;

    *open_at = -1;
    for (int t = 0; t < ms; t += 10, *now += 10) {
        o = tone_gate(g, c, reading, *now);
        if (o && *open_at < 0)
            *open_at = t;
    }
    return o;
}

static void test_gate(void)
{
    struct tone_cfg c = { TONE_TSQL, 12, 023, 0 };
    struct tone_gate g;
    uint32_t now = 123456;
    int at, o;

    tone_gate_reset(&g);
    /* nothing, or another tone (97.4, 103.5, any), never opens */
    CHECK_EQ(run(&g, &c, 0, 2000, &now, &at), 0);
    CHECK_EQ(run(&g, &c, r_ctcss(11, 0), 2000, &now, &at), 0);
    CHECK_EQ(run(&g, &c, r_ctcss(13, 0), 2000, &now, &at), 0);
    for (int i = 0; i < TONE_CTCSS_N; i++)
        if (i != 12)
            CHECK_EQ(run(&g, &c, r_ctcss(i, 0), 300, &now, &at), 0);
    /* a DCS reading is not a CTCSS one */
    CHECK_EQ(run(&g, &c, 1 << 14 | 13, 1000, &now, &at), 0);
    /* the tone for 140 ms, then gone: never opens */
    run(&g, &c, 0, 500, &now, &at);
    CHECK_EQ(run(&g, &c, r_ctcss(12, 0), 140, &now, &at), 0);
    CHECK_EQ(run(&g, &c, 0, 500, &now, &at), 0);
    /* held: open at 150 ms, not before */
    o = run(&g, &c, r_ctcss(12, 0), 1000, &now, &at);
    CHECK_EQ(o, 1);
    CHECK_EQ(at, 150);
    /* a fade of 190 ms: stays open */
    o = run(&g, &c, 0, 190, &now, &at);
    CHECK_EQ(o, 1);
    o = run(&g, &c, r_ctcss(12, 0), 100, &now, &at);
    CHECK_EQ(o, 1);
    /* lost: shut at 200 ms after the last match, not before */
    {
        int shut_at = -1;

        for (int t = 0; t < 500; t += 10, now += 10)
            if (!tone_gate(&g, &c, 0, now) && shut_at < 0)
                shut_at = t;
        CHECK_EQ(shut_at, 200);
    }
    /* the reverse burst: at once */
    run(&g, &c, r_ctcss(12, 0), 500, &now, &at);
    CHECK_EQ(g.open, 1);
    CHECK_EQ(tone_gate(&g, &c, r_ctcss(-1, 1), now), 0);
    now += 10;
    /* and again only after a full 150 ms */
    o = run(&g, &c, r_ctcss(12, 0), 400, &now, &at);
    CHECK_EQ(at, 150);
    /* a change of tone: the gate sees the other tone as lost */
    c.ctcss = 13;
    o = run(&g, &c, r_ctcss(12, 0), 300, &now, &at);
    CHECK_EQ(o, 0);

    /* DTCS */
    c.mode = TONE_DTCS;
    c.dcs = 023;
    c.dcs_inv = 0;
    tone_gate_reset(&g);
    CHECK_EQ(run(&g, &c, r_dcs(023, 0, 0, 0), 1000, &now, &at), 0);    /* listening, not there */
    CHECK_EQ(run(&g, &c, r_dcs(025, 0, 1, 0), 1000, &now, &at), 0);    /* the DSP on another code */
    CHECK_EQ(run(&g, &c, r_dcs(023, 1, 1, 0), 1000, &now, &at), 0);    /* the other polarity */
    CHECK_EQ(run(&g, &c, r_ctcss(12, 0), 1000, &now, &at), 0);         /* a CTCSS reading */
    o = run(&g, &c, r_dcs(023, 0, 1, 0), 500, &now, &at);
    CHECK_EQ(o, 1);
    CHECK_EQ(at, 150);
    CHECK_EQ(tone_gate(&g, &c, r_dcs(023, 0, 1, 1), now), 0);          /* the turn-off code: at once */
    now += 10;
    c.dcs = 0754;
    c.dcs_inv = 1;
    o = run(&g, &c, r_dcs(0754, 1, 1, 0), 500, &now, &at);
    CHECK_EQ(o, 1);

    /* OFF and TONE decode nothing: always open */
    c.mode = TONE_OFF;
    CHECK_EQ(run(&g, &c, 0, 100, &now, &at), 1);
    CHECK_EQ(at, 0);
    c.mode = TONE_TONE;
    CHECK_EQ(run(&g, &c, r_ctcss(3, 1), 100, &now, &at), 1);
    /* the clock wrapping round: no open early, no stuck gate */
    c.mode = TONE_TSQL;
    c.ctcss = 12;
    tone_gate_reset(&g);
    now = 0xFFFFFF00u;
    o = run(&g, &c, r_ctcss(12, 0), 500, &now, &at);
    CHECK_EQ(at, 150);
    CHECK_EQ(o, 1);
}

static void test_tag(void)
{
    struct tone_cfg c = { TONE_OFF, 8, 023, 0 };
    char b[16];

    tone_tag(&c, b, sizeof b);
    CHECK(!strcmp(b, ""));
    c.mode = TONE_TONE;
    tone_tag(&c, b, sizeof b);
    CHECK(!strcmp(b, "T 88.5"));
    c.mode = TONE_TSQL;
    c.ctcss = 49;
    tone_tag(&c, b, sizeof b);
    CHECK(!strcmp(b, "TSQL 254.1"));
    c.mode = TONE_DTCS;
    tone_tag(&c, b, sizeof b);
    CHECK(!strcmp(b, "DTCS 023N"));
    c.dcs = 0754;
    c.dcs_inv = 1;
    tone_tag(&c, b, sizeof b);
    CHECK(!strcmp(b, "DTCS 754R"));
    tone_tag(&c, b, 5);
    CHECK_EQ((int)strlen(b), 4);
    /* the short form (DUP/SPLIT or RIT on the row too): the mode alone,
       TONE's as the long form; nothing when OFF; cut to the buffer */
    tone_tag_short(&c, b, sizeof b);
    CHECK(!strcmp(b, "DTCS"));
    c.mode = TONE_TSQL;
    tone_tag_short(&c, b, sizeof b);
    CHECK(!strcmp(b, "TSQL"));
    c.mode = TONE_TONE;
    tone_tag_short(&c, b, sizeof b);
    CHECK(!strcmp(b, "T 254.1"));
    c.mode = TONE_OFF;
    tone_tag_short(&c, b, sizeof b);
    CHECK(!strcmp(b, ""));
    c.mode = TONE_TSQL;
    tone_tag_short(&c, b, 3);
    CHECK(!strcmp(b, "TS"));
    CHECK(!strcmp(tone_mode_name(TONE_OFF), "OFF"));
    CHECK(!strcmp(tone_mode_name(TONE_TONE), "TONE"));
    CHECK(!strcmp(tone_mode_name(TONE_TSQL), "TSQL"));
    CHECK(!strcmp(tone_mode_name(TONE_DTCS), "DTCS"));
    CHECK(!strcmp(tone_mode_name(7), "OFF"));
    CHECK(!strcmp(tone_mode_name(-1), "OFF"));
}

/* tone scan (#120): what tone a repeater or station sends, by listening.
 * The 5C word gets the CTCSS decoder on (bit 21) whatever the mode sends,
 * except in DTCS (its DCS decoder's reading would hide the tone): the
 * transmitted part never changes. The tone is reported only after the
 * same one has been read TONE_SCAN_MS, never on noise, a DCS reading, a
 * tone out of the table or a shorter one; the last found is kept through
 * a fade, and a new one replaces it. */
static void test_scan(void)
{
    struct tone_cfg c = { TONE_OFF, TONE_CTCSS_DEFAULT, 023, 0 };
    struct tone_scan s;
    uint32_t t = 1000;
    int i;

    /* the word: only the decoder bit added, the rest as tone_word's */
    CHECK_EQ(tone_word_scan(tone_word(&c, 0)), tone_word(&c, 0) | 1u << 21);
    CHECK_EQ(tone_word_scan(tone_word(&c, 0)), 0x5C200000u);   /* OFF: nothing sent, the decoder on */
    c.mode = TONE_TONE;
    CHECK_EQ(tone_word_scan(tone_word(&c, 0)), tone_word(&c, 0) | 1u << 21);
    CHECK_EQ(tone_word_scan(tone_word(&c, 0)) & 0x00C00FFFu, tone_word(&c, 0) & 0x00C00FFFu); /* TX unchanged */
    CHECK_EQ(tone_word_scan(tone_word(&c, 1)) & 1u << 19, 1u << 19);    /* the burst kept */
    c.mode = TONE_TSQL;
    CHECK_EQ(tone_word_scan(tone_word(&c, 0)), tone_word(&c, 0));       /* already decoding */
    c.mode = TONE_DTCS;
    CHECK_EQ(tone_word_scan(tone_word(&c, 0)), tone_word(&c, 0));       /* DTCS: no CTCSS scan */
    CHECK(!tone_scan_ok(&c));
    for (int m = TONE_OFF; m < TONE_DTCS; m++) {
        c.mode = m;
        CHECK(tone_scan_ok(&c));
    }

    /* nothing heard: nothing found */
    tone_scan_reset(&s);
    for (i = 0; i < 100; i++, t += 20)
        CHECK_EQ(tone_scan_step(&s, 0, t), -1);
    /* 100.0 Hz (index 12) read for less than TONE_SCAN_MS: not yet */
    for (i = 0; i * 20 < TONE_SCAN_MS; i++, t += 20)
        CHECK_EQ(tone_scan_step(&s, 12 + 1, t), -1);
    /* held: found, and kept */
    CHECK_EQ(tone_scan_step(&s, 12 + 1, t), 12);
    CHECK_EQ(tone_ctcss_dhz[12], 1000);
    t += 20;
    for (i = 0; i < 50; i++, t += 20)
        CHECK_EQ(tone_scan_step(&s, 0, t), 12);                         /* through a fade or the end of the over */
    /* a reverse burst (bit 6) with the same tone: still that tone */
    CHECK_EQ(tone_scan_step(&s, 12 + 1 | 1 << 6, t), 12);
    /* another tone, 131.8 Hz (index 20), flickering: not taken */
    for (i = 0; i < 40; i++, t += 20)
        CHECK_EQ(tone_scan_step(&s, (i & 1) ? 0 : 20 + 1, t), 12);   /* ends on a gap */
    /* held: it replaces the first */
    for (i = 0; i * 20 < TONE_SCAN_MS; i++, t += 20)
        CHECK_EQ(tone_scan_step(&s, 20 + 1, t), 12);
    CHECK_EQ(tone_scan_step(&s, 20 + 1, t), 20);
    CHECK_EQ(tone_ctcss_dhz[20], 1318);
    /* a DCS reading and out-of-table numbers are no tone */
    tone_scan_reset(&s);
    for (i = 0; i < 100; i++, t += 20) {
        CHECK_EQ(tone_scan_step(&s, 1 << 14 | 1 << 13 | 023, t), -1);
        CHECK_EQ(tone_scan_step(&s, TONE_CTCSS_N + 1, t), -1);
        CHECK_EQ(tone_scan_step(&s, 0x3F, t), -1);
    }
    /* ticks across the wrap: the time is a difference */
    tone_scan_reset(&s);
    t = 0xFFFFFF00u;
    for (i = 0; i * 20 <= TONE_SCAN_MS; i++, t += 20)
        tone_scan_step(&s, 5 + 1, t);
    CHECK_EQ(tone_scan_step(&s, 5 + 1, t), 5);
}

int main(void)
{
    test_tables();
    test_word();
    test_bytes();
    test_gate();
    test_tag();
    test_scan();
    return check_done("test_tone");
}
