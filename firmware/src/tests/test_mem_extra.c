/* A memory channel's shift, tone and width to and from the radio
 * (app/mem_extra.c), for the MEMORY page and the V/M key, with the real
 * duplex.c: what a key-up would send on after a recall. */
#include <string.h>
#include "host.h"
#include "radio.h"
#include "settings.h"
#include "tx_guard.h"
#include "duplex.h"
#include "../app/mem_extra.c"

static struct settings set;
void settings_get(struct settings *s) { *s = set; }
void settings_update(int (*fn)(struct settings *s, void *arg), void *arg) { fn(&set, arg); }

struct radio_state radio;
struct radio_tx_state radio_tx;
struct tone_cfg radio_tone;
volatile int radio_want_filter = -1;

int radio_filter_count(int mode) { return mode == RADIO_FM ? 2 : 3; }

static void fresh(void)
{
    struct settings s;

    memset(&s, 0, sizeof s);
    duplex_load(&s);
    duplex_set_auto(DUP_AUTO_OFF);
    memset(&set, 0, sizeof set);
    txfreq_init();
    dr_access_clear();
    radio_tone = (struct tone_cfg){ TONE_OFF, 8, 023, 0 };
    radio_want_filter = -1;
    radio.filter = 0;
}

static struct mem_ch ch(uint32_t hz, int mode, int dup, uint32_t offset)
{
    struct mem_ch c;

    memset(&c, 0, sizeof c);
    c.hz = hz;
    c.mode = (int8_t)mode;
    c.dup = (uint8_t)dup;
    c.offset = offset;
    return c;
}

/* where the operator's voice would go out */
static uint32_t tx_at(int mode, uint32_t hz)
{
    struct duplex_tx t;

    duplex_plan(TXG_SRC_MIC, mode, hz, hz, &t);
    return t.ok ? t.tx_hz : 0;
}

static void test_apply(void)
{
    struct mem_ch c = ch(146940000, RADIO_FM, MEM_DUP_MINUS, 600000);

    fresh();
    c.tmode = TONE_TSQL;
    c.ctcss = 12;
    c.narrow = 1;
    CHECK_EQ(mem_extra_apply(&c), 0);
    CHECK_EQ(tx_at(RADIO_FM, c.hz), 146340000u);
    CHECK_EQ(radio_tone.mode, TONE_TSQL);
    CHECK_EQ(radio_tone.ctcss, 12);
    CHECK_EQ(radio_want_filter, 1);

    /* a shift with no offset of its own: the band's default, not the one
     * the last channel left */
    c = ch(147000000, RADIO_FM, MEM_DUP_PLUS, 1000000);
    CHECK_EQ(mem_extra_apply(&c), 0);
    CHECK_EQ(tx_at(RADIO_FM, c.hz), 148000000u);
    c.offset = 0;
    CHECK_EQ(mem_extra_apply(&c), 0);
    CHECK_EQ(tx_at(RADIO_FM, c.hz), 147000000u + duplex_offset_default(DUP_BAND_2M));

    /* an offset the radio can not set: never the last one's instead */
    c = ch(146940000, RADIO_FM, MEM_DUP_MINUS, 600500);
    CHECK_EQ(mem_extra_apply(&c), -1);
    CHECK_EQ(tx_at(RADIO_FM, c.hz), 146940000u);

    /* a digital voice channel: its shift, the tone not touched */
    fresh();
    radio_tone.mode = TONE_TONE;
    c = ch(145670000, RADIO_DV, MEM_DUP_MINUS, 600000);
    CHECK_EQ(mem_extra_apply(&c), 0);
    CHECK_EQ(tx_at(RADIO_DV, c.hz), 145070000u);
    CHECK_EQ(radio_tone.mode, TONE_TONE);
    CHECK_EQ(radio_want_filter, -1);
}

/* no tone on the channel: the tone off, the operator's tone and code kept
 * for when it is turned on again; and no "simplex by hand" left behind */
static void test_plain(void)
{
    struct mem_ch c = ch(146520000, RADIO_FM, MEM_DUP_SIMPLEX, 0);

    fresh();
    radio_tone.mode = TONE_TONE;
    CHECK_EQ(mem_extra_apply(&c), 0);
    CHECK_EQ(radio_tone.mode, TONE_OFF);
    CHECK_EQ(radio_tone.ctcss, 8);
    CHECK_EQ(radio_tone.dcs, 023);
    CHECK_EQ(duplex_by_hand(), 0);
    CHECK_EQ(tx_at(RADIO_FM, c.hz), 146520000u);

    /* Auto Repeater is not switched off by it */
    tx_guard_set_region(TXG_REGION_US, 1);
    duplex_set_auto(DUP_AUTO_ON);
    CHECK_EQ(tx_at(RADIO_FM, 146940000), 146340000u);
}

static void test_capture(void)
{
    struct mem_ch c = ch(146940000, RADIO_FM, 0, 0);

    fresh();
    duplex_set(DUP_MINUS);
    radio_tone = (struct tone_cfg){ TONE_DTCS, 8, 0754, 1 };
    radio.filter = 1;
    c.ext_keep = 1;
    mem_extra_capture(&c);
    CHECK_EQ(c.dup, MEM_DUP_MINUS);
    CHECK_EQ(c.offset, 600000);
    CHECK_EQ(c.tmode, TONE_DTCS);
    CHECK_EQ(c.dcs, 0754);
    CHECK_EQ(c.dcs_inv, 1);
    CHECK_EQ(c.narrow, 1);
    CHECK_EQ(c.ext_keep, 0);

    /* the shift Auto Repeater gives is what the radio uses: stored */
    fresh();
    tx_guard_set_region(TXG_REGION_US, 1);
    duplex_set_auto(DUP_AUTO_ON);
    mem_extra_capture(&c);
    CHECK_EQ(c.dup, MEM_DUP_MINUS);
    CHECK_EQ(c.offset, 600000);

    /* SSB: nothing */
    fresh();
    duplex_set(DUP_PLUS);
    c = ch(14250000, RADIO_USB, 0, 0);
    mem_extra_capture(&c);
    CHECK_EQ(c.dup, MEM_DUP_SIMPLEX);
    CHECK_EQ(c.offset, 0);
    CHECK_EQ(c.tmode, TONE_OFF);
}

/* V/M: to a repeater's memory and back, from an FM and an SSB VFO */
static void test_vm(void)
{
    static const struct { uint32_t hz; int mode; } vfo[] = { { 146520000, RADIO_FM }, { 14250000, RADIO_USB } };
    struct mem_ch c = ch(146940000, RADIO_FM, MEM_DUP_MINUS, 1000000);
    struct mem_extra_vfo v;

    c.tmode = TONE_TONE;
    c.ctcss = 20;
    c.narrow = 1;
    for (int i = 0; i < 2; i++) {
        fresh();
        duplex_set_offset(DUP_BAND_2M, 700000);
        radio.hz = vfo[i].hz;
        radio.mode = vfo[i].mode;
        mem_extra_vfo_save(&v, &c);
        CHECK_EQ(mem_extra_apply(&c), 0);
        CHECK_EQ(tx_at(RADIO_FM, c.hz), 145940000u);
        radio.hz = c.hz;
        radio.mode = c.mode;
        radio.filter = 1;
        radio_want_filter = -1;
        mem_extra_vfo_back(&v);
        CHECK_EQ(tx_at(vfo[i].mode, vfo[i].hz), vfo[i].hz);
        CHECK_EQ(duplex_get(), DUP_SIMPLEX);
        CHECK_EQ(duplex_offset(DUP_BAND_2M), 700000);
        CHECK_EQ(radio_tone.mode, TONE_OFF);
        CHECK_EQ(radio_tone.ctcss, 8);
        CHECK_EQ(radio_want_filter, i ? -1 : 0);
    }
    /* the VFO on a repeater, by hand; a simplex memory; back on the repeater */
    fresh();
    radio.hz = 147000000;
    radio.mode = RADIO_FM;
    duplex_set(DUP_PLUS);
    radio_tone.mode = TONE_TSQL;
    c = ch(446000000, RADIO_FM, MEM_DUP_SIMPLEX, 0);
    mem_extra_vfo_save(&v, &c);
    mem_extra_apply(&c);
    CHECK_EQ(tx_at(RADIO_FM, c.hz), 446000000u);
    CHECK_EQ(radio_tone.mode, TONE_OFF);
    mem_extra_vfo_back(&v);
    CHECK_EQ(tx_at(RADIO_FM, 147000000), 147600000u);
    CHECK_EQ(radio_tone.mode, TONE_TSQL);
    /* simplex chosen by hand stays so */
    fresh();
    duplex_set(DUP_SIMPLEX);
    c = ch(146940000, RADIO_FM, MEM_DUP_MINUS, 600000);
    mem_extra_vfo_save(&v, &c);
    mem_extra_apply(&c);
    mem_extra_vfo_back(&v);
    CHECK_EQ(duplex_by_hand(), 1);
}

/* where a key-up would go, SPLIT and the shift together, as radio.c asks */
static uint32_t key_up(int mode, uint32_t hz, int *why)
{
    struct duplex_tx t;
    uint32_t tx;

    duplex_plan(TXG_SRC_MIC, mode, hz, hz, &t);
    *why = txfreq_plan(TXG_SRC_MIC, mode, hz, t.tx_hz, 0, &tx);
    return tx;
}

static void test_split(void)
{
    struct mem_ch c = ch(14195000, RADIO_USB, MEM_DUP_SPLIT, 14205000), p = ch(14250000, RADIO_USB, 0, 0), back;
    struct mem_extra_vfo v;
    int why;

    fresh();
    CHECK_EQ(mem_extra_apply(&c), 0);
    CHECK_EQ(txfreq_split(), 1);
    CHECK_EQ(key_up(RADIO_USB, c.hz, &why), 14205000u);
    CHECK_EQ(why, TXF_OK);
    CHECK_EQ(set.split_on, TXF_SAVED_ON);       /* kept over a restart */
    back = p;
    back.hz = c.hz;
    mem_extra_capture(&back);                   /* stored as it is used */
    CHECK_EQ(back.dup, MEM_DUP_SPLIT);
    CHECK_EQ(back.offset, 14205000u);

    /* the next channel has none: SPLIT off, never the last one's place */
    CHECK_EQ(mem_extra_apply(&p), 0);
    CHECK_EQ(txfreq_split(), 0);
    CHECK_EQ(key_up(RADIO_USB, p.hz, &why), 14250000u);
    CHECK(set.split_on != TXF_SAVED_ON);

    /* a transmit frequency in another band: set, and a key-up refused */
    c = ch(145960000, RADIO_FM, MEM_DUP_SPLIT, 435250000);
    CHECK_EQ(mem_extra_apply(&c), 0);
    key_up(RADIO_FM, c.hz, &why);
    CHECK_EQ(why, TXF_SPLIT_BAND);
    back = c;
    mem_extra_capture(&back);                   /* not one it could use: not stored */
    CHECK_EQ(back.dup, MEM_DUP_SIMPLEX);
    /* one the radio does not have: SPLIT off, and said */
    c.offset = 900000000;
    CHECK_EQ(mem_extra_apply(&c), -1);
    CHECK_EQ(txfreq_split(), 0);

    /* V/M: the operator's own SPLIT put away and brought back */
    fresh();
    txfreq_set_split_hz(7150000);
    txfreq_set_split(1);
    radio.hz = 7100000;
    radio.mode = RADIO_LSB;
    c = ch(146940000, RADIO_FM, MEM_DUP_MINUS, 600000);
    mem_extra_vfo_save(&v, &c);
    CHECK_EQ(mem_extra_apply(&c), 0);
    CHECK_EQ(key_up(RADIO_FM, c.hz, &why), 146340000u);
    mem_extra_vfo_back(&v);
    CHECK_EQ(txfreq_split(), 1);
    CHECK_EQ(key_up(RADIO_LSB, 7100000, &why), 7150000u);
}

/* where the PTT would transmit, as radio.c radio_tx_freq has it */
static uint32_t tx_of(uint32_t hz)
{
    struct duplex_tx d;
    uint32_t tx;

    duplex_plan(TXG_SRC_MIC, RADIO_DV, hz, hz, &d);
    if (txfreq_split())
        d.tx_hz = hz;
    txfreq_plan(TXG_SRC_MIC, RADIO_DV, hz, d.tx_hz, 0, &tx);
    return tx;
}

static void test_dstar(void)
{
    struct mem_ch c = ch(145670000, RADIO_DV, MEM_DUP_MINUS, 600000), s = ch(145600000, RADIO_DV, 0, 0), back;
    struct mem_extra_vfo v;

    fresh();
    memcpy(set.dv_ur, "Q9OWN   ", 8);
    radio.hz = 146520000;
    radio.mode = RADIO_FM;
    CHECK(!dv_cs_take(DV_CS_UR, "CQCQCQ", c.ur) && !dv_cs_take(DV_CS_R1, "Q1ABC B", c.r1) &&
          !dv_cs_take(DV_CS_R2, "Q1ABC G", c.r2));
    mem_extra_vfo_save(&v, &c);
    CHECK_EQ(mem_extra_apply(&c), 0);
    CHECK(!memcmp(set.dv_ur, "CQCQCQ  ", 8) && !memcmp(set.dv_r1, "Q1ABC  B", 8) && !memcmp(set.dv_r2, "Q1ABC  G", 8));
    /* the repeater listens elsewhere: refused until that is proven (dr.h) */
    CHECK_EQ(dr_tx_block("Q1ABC  B", c.hz, tx_of(c.hz)), DR_TX_DUPLEX);
    dr_dup_unlock(1, 1);                /* once it is: on its input */
    CHECK_EQ(dr_tx_block("Q1ABC  B", c.hz, tx_of(c.hz)), DR_TX_OK);
    CHECK_EQ(tx_of(c.hz), 145070000u);
    dr_dup_unlock(0, 0);
    back = c;
    memset(back.ur, 'x', sizeof back.ur);
    mem_extra_capture(&back);
    CHECK(!strcmp(back.ur, c.ur) && !strcmp(back.r1, c.r1) && !strcmp(back.r2, c.r2));
    mem_extra_vfo_back(&v);
    CHECK(!memcmp(set.dv_ur, "Q9OWN   ", 8) && !set.dv_r1[0] && !set.dv_r2[0]);
    CHECK_EQ(dr_tx_block("Q1ABC  B", c.hz, tx_of(c.hz)), DR_TX_NOT_CHOSEN);

    c.dup = MEM_DUP_SPLIT;                      /* the same by SPLIT */
    c.offset = 145070000;
    CHECK_EQ(mem_extra_apply(&c), 0);
    CHECK_EQ(dr_tx_block("Q1ABC  B", c.hz, tx_of(c.hz)), DR_TX_DUPLEX);
    dr_dup_unlock(1, 1);                /* once it is: on its input */
    CHECK_EQ(dr_tx_block("Q1ABC  B", c.hz, tx_of(c.hz)), DR_TX_OK);
    CHECK_EQ(tx_of(c.hz), 145070000u);
    dr_dup_unlock(0, 0);
    c.dup = MEM_DUP_SIMPLEX;                    /* a simplex hotspot */
    CHECK_EQ(mem_extra_apply(&c), 0);
    CHECK_EQ(dr_tx_block("Q1ABC  B", c.hz, tx_of(c.hz)), DR_TX_OK);

    /* a DV memory from before, with no route: the operator's is left alone,
     * and the last repeater is not called from there */
    CHECK_EQ(mem_extra_apply(&s), 0);
    CHECK(!memcmp(set.dv_r1, "Q1ABC  B", 8));
    CHECK_EQ(dr_tx_block("Q1ABC  B", s.hz, tx_of(s.hz)), DR_TX_OFF_FREQ);
    /* one kept as simplex clears it */
    dv_cs_take(DV_CS_UR, "CQCQCQ", s.ur);
    CHECK_EQ(mem_extra_apply(&s), 0);
    CHECK(!set.dv_r1[0] && !set.dv_r2[0]);
}

/* away to a frequency of its own and back (DV GW > LIVE): what was there
 * before comes back, but for what the operator changed by hand meanwhile */
static void test_keep(void)
{
    static const uint8_t ur[8] = { 'N', '0', 'A', 'A', 'A', 'A', 0, 0 };
    struct mem_ch hot = ch(433650000, RADIO_FM, MEM_DUP_SIMPLEX, 0);
    struct mem_extra_vfo v, put;

    for (int hand = 0; hand < 7; hand++) {
        fresh();
        radio.mode = RADIO_FM;
        radio.filter = 1;
        duplex_set(DUP_MINUS);
        duplex_set_offset(DUP_BAND_70CM, 5000000);
        radio_tone.mode = TONE_TONE;
        txfreq_set_split_hz(439000000);
        txfreq_set_split(1);
        memcpy(set.dv_ur, "CQCQCQ", 6);
        mem_extra_vfo_save(&v, &hot);
        mem_extra_apply(&hot);
        mem_extra_vfo_save(&put, &hot);
        radio.filter = 0;
        CHECK(duplex_get() == DUP_SIMPLEX && radio_tone.mode == TONE_OFF && !txfreq_split());
        switch (hand) {
        case 1: duplex_set(DUP_PLUS); break;
        case 2: duplex_set_offset(DUP_BAND_70CM, 7600000); break;
        case 3: radio_tone.ctcss = 20; break;
        case 4: memcpy(set.dv_ur, ur, 8); memcpy(set.dv_r1, ur, 8); dr_access_set("N0AAAA B", 433650000, 0); break;
        case 5: txfreq_set_split_hz(438000000); break;
        case 6: radio.filter = 1; radio_tone.mode = TONE_TSQL; break;
        }
        mem_extra_vfo_keep(&v, &put, &hot);
        mem_extra_vfo_back(&v);
        CHECK_EQ(duplex_get(), hand == 1 ? DUP_PLUS : DUP_MINUS);
        CHECK_EQ(duplex_offset(DUP_BAND_70CM), hand == 2 ? 7600000 : 5000000);
        CHECK_EQ(radio_tone.ctcss, hand == 3 ? 20 : 8);
        CHECK_EQ(radio_tone.mode, hand == 6 ? TONE_TSQL : TONE_TONE);
        CHECK(!memcmp(set.dv_ur, hand == 4 ? (const char *)ur : "CQCQCQ\0\0", 8));
        CHECK(!memcmp(set.dv_r1, hand == 4 ? (const char *)ur : "\0\0\0\0\0\0\0\0", 8));
        {
            struct dr_access a;

            dr_access_get(&a);
            CHECK_EQ(a.set != 0, hand == 4);
        }
        CHECK_EQ(txfreq_split(), hand != 5);
        CHECK_EQ(txfreq_split_hz(), hand == 5 ? 438000000u : 439000000u);
        CHECK_EQ(radio_want_filter, 1);
    }
}

int main(void)
{
    CHECK_EQ(mem_extra_busy(), 0);
    radio_tx.on = 1;
    CHECK_EQ(mem_extra_busy(), 1);
    radio_tx.on = 0;
    test_split();
    test_dstar();
    test_apply();
    test_plain();
    test_capture();
    test_keep();
    test_vm();
    return check_done("test_mem_extra");
}
