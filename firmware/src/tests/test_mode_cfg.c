/* app/mode_cfg.c: job 02's mode settings in bytes 976..979 of the settings
 * file (docs/SETTINGS_DIGITAL.md). Each field reads back as written; an
 * older file (zeros) and any damaged byte give the field's own default, in
 * range; writing touches nothing outside 976..979, so never Transmit, Max
 * TX Power or Web PTT. */
#include <stddef.h>
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../app/mode_cfg.c"

/* settings.c stands in: one struct, as settings_get/_set keep it */
static struct settings now;
static int sets;

void settings_get(struct settings *s)
{
    *s = now;
}

void settings_set(const struct settings *s)
{
    now = *s;
    sets++;
}

/* every field in range: what a page may be given */
static void check_in_range(const struct mode_cfg *c)
{
    CHECK(c->ft8_slot >= 0 && c->ft8_slot < MODE_FT8_SLOTS);
    CHECK(c->ft8_tries >= MODE_FT8_TRIES_MIN && c->ft8_tries <= MODE_FT8_TRIES_MAX);
    CHECK(c->wspr_offset >= MODE_WSPR_OFF_LO && c->wspr_offset <= MODE_WSPR_OFF_HI);
}

static void test_layout(void)
{
    CHECK_EQ((int)offsetof(struct settings, ft8_slot), 976);
    CHECK_EQ((int)offsetof(struct settings, ft8_cq_tries), 977);
    CHECK_EQ((int)offsetof(struct settings, wspr_off), 978);
    CHECK_EQ((int)offsetof(struct settings, pad_j02r), 979);
    /* the next job's line is untouched */
    CHECK_EQ((int)offsetof(struct settings, pad_j03), 980);
}

/* an all-zero file (a reset, every older file) is each field's old default */
static void test_defaults(void)
{
    struct mode_cfg c;

    memset(&now, 0, sizeof now);
    mode_cfg_read(&now, &c);
    check_in_range(&c);
    CHECK_EQ(c.ft8_slot, MODE_FT8_SLOT_AUTO);
    CHECK_EQ(c.ft8_tries, MODE_FT8_TRIES_DEF);
    CHECK_EQ(c.wspr_offset, MODE_WSPR_OFF_DEF);
}

static void test_round_trip(void)
{
    static const int slots[] = { MODE_FT8_SLOT_AUTO, MODE_FT8_SLOT_EVEN, MODE_FT8_SLOT_ODD };
    static const int offs[] = { 1400, 1450, 1500, 1550, 1600 };

    for (unsigned a = 0; a < sizeof slots / sizeof slots[0]; a++)
        for (int tries = MODE_FT8_TRIES_MIN; tries <= MODE_FT8_TRIES_MAX; tries++)
            for (unsigned o = 0; o < sizeof offs / sizeof offs[0]; o++) {
                struct mode_cfg w = { .ft8_slot = slots[a], .ft8_tries = tries, .wspr_offset = offs[o] }, r;

                memset(&now, 0, sizeof now);
                mode_cfg_write(&now, &w);
                mode_cfg_read(&now, &r);
                check_in_range(&r);
                CHECK_EQ(r.ft8_slot, w.ft8_slot);
                CHECK_EQ(r.ft8_tries, w.ft8_tries);
                CHECK_EQ(r.wspr_offset, w.wspr_offset);
            }
}

/* out of range is refused (kept as the default), never clamped to an edge */
static void test_refused(void)
{
    struct mode_cfg w, r;

    memset(&now, 0, sizeof now);
    w = (struct mode_cfg){ .ft8_slot = 3, .ft8_tries = 0, .wspr_offset = 1399 };
    mode_cfg_write(&now, &w);
    mode_cfg_read(&now, &r);
    CHECK_EQ(r.ft8_slot, MODE_FT8_SLOT_AUTO);
    CHECK_EQ(r.ft8_tries, MODE_FT8_TRIES_DEF);
    CHECK_EQ(r.wspr_offset, MODE_WSPR_OFF_DEF);

    w = (struct mode_cfg){ .ft8_slot = -1, .ft8_tries = 6, .wspr_offset = 1601 };
    mode_cfg_write(&now, &w);
    mode_cfg_read(&now, &r);
    CHECK_EQ(r.ft8_slot, MODE_FT8_SLOT_AUTO);
    CHECK_EQ(r.ft8_tries, MODE_FT8_TRIES_DEF);
    CHECK_EQ(r.wspr_offset, MODE_WSPR_OFF_DEF);

    /* the tries can never go above tx_guard's limit */
    w = (struct mode_cfg){ .ft8_slot = 0, .ft8_tries = 99, .wspr_offset = 1500 };
    mode_cfg_write(&now, &w);
    mode_cfg_read(&now, &r);
    CHECK_EQ(r.ft8_tries, MODE_FT8_TRIES_DEF);
}

/* the default value stores as 0, so a reset is the default */
static void test_default_is_zero(void)
{
    struct mode_cfg w = { .ft8_slot = MODE_FT8_SLOT_AUTO, .ft8_tries = MODE_FT8_TRIES_DEF,
                          .wspr_offset = MODE_WSPR_OFF_DEF };

    memset(&now, 0xAB, sizeof now);
    mode_cfg_write(&now, &w);
    CHECK_EQ(now.ft8_slot, 0);
    CHECK_EQ(now.ft8_cq_tries, 0);
    CHECK_EQ(now.wspr_off, 0);
    CHECK_EQ(now.pad_j02r, 0);
}

/* every one of the 256 values of each byte reads back in range */
static void test_damaged(void)
{
    struct mode_cfg c;

    for (int v = 0; v < 256; v++) {
        memset(&now, 0, sizeof now);
        now.ft8_slot = (uint8_t)v;
        now.ft8_cq_tries = (uint8_t)v;
        now.wspr_off = (uint8_t)v;
        now.pad_j02r = (uint8_t)v;
        mode_cfg_read(&now, &c);
        check_in_range(&c);
    }
}

/* writing changes bytes 976..979 only: every other byte (Transmit, Max TX
 * Power, Web PTT among them) is left as it was */
static void test_only_ours(void)
{
    struct settings s, before;
    struct mode_cfg c = { .ft8_slot = MODE_FT8_SLOT_ODD, .ft8_tries = 2, .wspr_offset = 1550 };

    for (int fill = 0; fill < 2; fill++) {
        memset(&s, fill ? 0xFF : 0, sizeof s);
        s.tx_enable = 0;
        s.tx_max_pct = fill ? 100 : 1;
        s.web_ptt = 0;
        before = s;
        mode_cfg_write(&s, &c);
        /* only 976..979 differ */
        for (int k = 0; k < (int)sizeof s; k++)
            if (k < 976 || k > 979)
                CHECK_EQ(((const uint8_t *)&s)[k], ((const uint8_t *)&before)[k]);
        CHECK_EQ(s.tx_enable, 0);
        CHECK_EQ(s.web_ptt, 0);
        CHECK_EQ((int)s.tx_max_pct, fill ? 100 : 1);
    }
}

/* load / store go through settings_get / _set */
static void test_load_store(void)
{
    struct mode_cfg c;

    memset(&now, 0, sizeof now);
    now.tx_max_pct = 1;
    sets = 0;
    mode_cfg_load(&c);
    CHECK_EQ(c.wspr_offset, MODE_WSPR_OFF_DEF);
    c.ft8_slot = MODE_FT8_SLOT_EVEN;
    c.wspr_offset = 1450;
    mode_cfg_store(&c);
    CHECK_EQ(sets, 1);
    CHECK_EQ(now.ft8_slot, MODE_FT8_SLOT_EVEN);
    CHECK_EQ(now.tx_enable, 0);
    CHECK_EQ((int)now.tx_max_pct, 1);
    mode_cfg_load(&c);
    CHECK_EQ(c.ft8_slot, MODE_FT8_SLOT_EVEN);
    CHECK_EQ(c.wspr_offset, 1450);
}

int main(void)
{
    test_layout();
    test_defaults();
    test_round_trip();
    test_refused();
    test_default_is_zero();
    test_damaged();
    test_only_ours();
    test_load_store();
    return check_done("test_mode_cfg");
}
