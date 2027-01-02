/* app/dig_cfg.c: the data-mode pages' settings in bytes 640..727 of the
 * settings file (docs/SETTINGS_DIGITAL.md). Each page's choices read back
 * as written; an older file (zeros) and any damaged byte give the page's
 * own default, in range; writing touches nothing outside 640..727, so
 * never Transmit, Max TX Power or Web PTT. */
#include <stddef.h>
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../app/dig_cfg.c"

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
static void check_in_range(const struct dig_cfg *c)
{
    CHECK(c->rtty.mark >= DIG_RTTY_LO && c->rtty.mark <= DIG_RTTY_HI);
    CHECK(c->rtty.shift_i >= 0 && c->rtty.shift_i < DIG_SHIFTS);
    CHECK(c->rtty.baud_i >= 0 && c->rtty.baud_i < DIG_BAUDS);
    CHECK(c->rtty.rev == 0 || c->rtty.rev == 1);
    CHECK(c->rtty.usos == 0 || c->rtty.usos == 1);
    CHECK(c->cw.pitch >= DIG_CW_MIN && c->cw.pitch <= DIG_CW_MAX);
    CHECK(c->cw.autop == 0 || c->cw.autop == 1);
    CHECK(c->psk.mode == 0 || c->psk.mode == 1);
    CHECK(c->psk.hz >= DIG_CFG_PSK_LO && c->psk.hz <= DIG_CFG_PSK_HI);
    CHECK(c->psk.afc == 0 || c->psk.afc == 1);
    CHECK(c->psk.sql_i >= 0 && c->psk.sql_i < DIG_CFG_PSK_SQLS);
    CHECK(c->hell.tone >= HELL_TONE_MIN && c->hell.tone <= HELL_TONE_MAX + HELL_FSK_SHIFT);
    CHECK(c->hell.mode >= HELL_FELD && c->hell.mode <= HELL_FSKR);
    CHECK(c->hell.contrast >= 0 && c->hell.contrast < HELL_CONTRASTS);
    CHECK(c->hell.autos == 0 || c->hell.autos == 1);
    CHECK((c->navtex.stations & ~NAVTEX_ALL) == 0);
    CHECK((c->navtex.subjects & ~NAVTEX_ALL) == 0);
    CHECK(c->navtex.scan_off < 7);
    CHECK(c->navtex.autosave >= -1 && c->navtex.autosave <= 1);
    CHECK(c->sstv.autosave >= -1 && c->sstv.autosave <= 1);
    CHECK(c->acars.chan >= 0 && c->acars.chan < ACARS_CHANS);
    CHECK(c->acars.save >= -1 && c->acars.save <= 1);
    CHECK(c->ais.chan_b == 0 || c->ais.chan_b == 1);
    CHECK(c->ais.save >= -1 && c->ais.save <= 1);
    CHECK(c->pocsag.baud_i >= 0 && c->pocsag.baud_i < POCSAG_BAUDS);
    CHECK(c->pocsag.save >= -1 && c->pocsag.save <= 1);
    CHECK(c->pocsag.ric <= POCSAG_RIC_MAX);
    CHECK(c->pota.prog >= POTA_PROG_POTA && c->pota.prog <= POTA_PROG_WWFF);
    CHECK(c->pota.hunter == 0 || c->pota.hunter == 1);
    CHECK(c->rptdir.range_i >= 0 && c->rptdir.range_i < DIG_CFG_RPT_RANGES);
    CHECK(c->rptdir.band_i >= 0 && c->rptdir.band_i < DIG_CFG_RPT_BANDS);
    CHECK(c->rptdir.ahead == 0 || c->rptdir.ahead == 1);
    CHECK(c->scout.slots >= 0 && c->scout.slots <= DIG_CFG_SCOUT_SLOTS);
    CHECK(c->kmem.cut >= 0 && c->kmem.cut < DIG_CFG_KMEM_CUTS);
    for (int i = 0; i < 3; i++) {
        char t[POTA_REF_MAX + 1];
        int n = 0;

        while (n < POTA_REF_MAX + 1 && c->pota.ref[i][n])
            n++;
        CHECK(n <= POTA_REF_MAX);       /* NUL-ended */
        CHECK(!c->pota.ref[i][0] || pota_ref_valid(POTA_PROG_POTA + i, c->pota.ref[i], t));
    }
}

/* the layout: the bytes the doc lists, after the voice modes' 616..639 (int16) */
static void test_layout(void)
{
    CHECK_EQ((int)offsetof(struct settings, rtty_mark), DIG_CFG_FIRST);
    CHECK_EQ(DIG_CFG_FIRST, 640);
    CHECK_EQ((int)offsetof(struct settings, rtty_shift), 642);
    CHECK_EQ((int)offsetof(struct settings, rtty_usos), 645);
    CHECK_EQ((int)offsetof(struct settings, cwd_pitch), 646);
    CHECK_EQ((int)offsetof(struct settings, cwd_auto), 648);
    CHECK_EQ((int)offsetof(struct settings, psk_mode), 649);
    CHECK_EQ((int)offsetof(struct settings, psk_hz), 650);
    CHECK_EQ((int)offsetof(struct settings, psk_sql), 653);
    CHECK_EQ((int)offsetof(struct settings, hell_tone), 654);
    CHECK_EQ((int)offsetof(struct settings, hell_mode), 656);
    CHECK_EQ((int)offsetof(struct settings, hell_auto), 658);
    CHECK_EQ((int)offsetof(struct settings, navtex_auto), 659);
    CHECK_EQ((int)offsetof(struct settings, navtex_st_off), 660);
    CHECK_EQ((int)offsetof(struct settings, navtex_su_off), 664);
    CHECK_EQ((int)offsetof(struct settings, sstv_auto), 668);
    CHECK_EQ((int)offsetof(struct settings, acars_chan), 669);
    CHECK_EQ((int)offsetof(struct settings, ais_chan), 671);
    CHECK_EQ((int)offsetof(struct settings, pocsag_baud), 673);
    CHECK_EQ((int)offsetof(struct settings, pad675), 675);
    CHECK_EQ((int)offsetof(struct settings, pocsag_ric), 676);
    CHECK_EQ((int)offsetof(struct settings, pota_prog), 680);
    CHECK_EQ((int)offsetof(struct settings, pota_side), 681);
    CHECK_EQ((int)offsetof(struct settings, pota_park), 682);
    CHECK_EQ((int)offsetof(struct settings, pota_summit), 699);
    CHECK_EQ((int)offsetof(struct settings, pad716), 716);
    CHECK_EQ((int)offsetof(struct settings, rptdir_range), 720);
    CHECK_EQ((int)offsetof(struct settings, rptdir_ahead), 722);
    CHECK_EQ((int)offsetof(struct settings, scout_slots), 723);
    CHECK_EQ((int)offsetof(struct settings, scout_off), 724);
    CHECK_EQ((int)offsetof(struct settings, kmem_cut), 726);
    CHECK_EQ((int)offsetof(struct settings, pad727), 727);
    CHECK_EQ((int)offsetof(struct settings, pad727) + 1, DIG_CFG_END);
    CHECK_EQ(DIG_CFG_END, 728);
    /* after them, SET > Display > Start-up Morse's 32 bytes, then the voice
     * pass's (test_settings has the whole map) */
    CHECK_EQ((int)offsetof(struct settings, startup_cw), DIG_CFG_END);
    CHECK_EQ((int)offsetof(struct settings, vs_wfm_mono), DIG_CFG_END + 32);
    /* nothing of ours before 640: the voice modes' bytes and older fields */
    CHECK((int)offsetof(struct settings, pad635) + 5 == DIG_CFG_FIRST);
    CHECK(offsetof(struct settings, web_ptt) < DIG_CFG_FIRST);
    CHECK(offsetof(struct settings, tx_enable) < DIG_CFG_FIRST);
}

/* an older file (or a reset): every byte 0, each page as before */
static void test_defaults(void)
{
    struct settings s;
    struct dig_cfg c;

    memset(&s, 0, sizeof s);
    dig_cfg_read(&s, &c);
    check_in_range(&c);
    CHECK_EQ(c.rtty.mark, 2125);
    CHECK_EQ(c.rtty.shift_i, 0);        /* 170 Hz */
    CHECK_EQ(dig_shift_hz[c.rtty.shift_i], 170);
    CHECK_EQ(c.rtty.baud_i, 0);         /* 45.45 */
    CHECK_EQ(c.rtty.rev, 0);
    CHECK_EQ(c.rtty.usos, 1);
    CHECK_EQ(c.cw.pitch, 600);
    CHECK_EQ(c.cw.autop, 1);
    CHECK_EQ(c.psk.mode, 0);
    CHECK_EQ(c.psk.hz, 1000);
    CHECK_EQ(c.psk.afc, 1);
    CHECK_EQ(c.psk.sql_i, 2);
    CHECK_EQ(c.hell.tone, 980);
    CHECK_EQ(c.hell.mode, HELL_FELD);
    CHECK_EQ(c.hell.contrast, 1);
    CHECK_EQ(c.hell.autos, 1);
    CHECK_EQ((int)c.navtex.stations, (int)NAVTEX_ALL);
    CHECK_EQ((int)c.navtex.subjects, (int)NAVTEX_ALL);
    CHECK_EQ(c.navtex.scan_off, 0);     /* all three scanned */
    CHECK_EQ(c.navtex.autosave, -1);    /* left as the receiver has it */
    CHECK_EQ(c.sstv.autosave, -1);
    CHECK_EQ(c.acars.chan, 0);
    CHECK_EQ(c.acars.save, -1);
    CHECK_EQ(c.ais.chan_b, 0);
    CHECK_EQ(c.ais.save, -1);
    CHECK_EQ(c.pocsag.baud_i, 0);
    CHECK_EQ(c.pocsag.save, -1);
    CHECK_EQ((int)c.pocsag.ric, 0);
    CHECK_EQ(c.pota.prog, POTA_PROG_POTA);
    CHECK_EQ(c.pota.hunter, 0);
    CHECK_STR(c.pota.ref[0], "");
    CHECK_STR(c.pota.ref[1], "");
    CHECK_EQ(c.rptdir.range_i, 1);      /* 50 km */
    CHECK_EQ(c.rptdir.band_i, 0);       /* all */
    CHECK_EQ(c.rptdir.ahead, 0);
    CHECK_EQ(c.scout.slots, 0);         /* scout_init's own */
    CHECK_EQ((int)c.scout.off, 0);      /* every band ticked */
    CHECK_EQ(c.kmem.cut, 0);            /* SBX_KMEM_CUT_NONE */

    /* the decoder starts on SET's CW pitch (MULTI) when it has none of its own */
    s.cw_pitch = 750;
    dig_cfg_read(&s, &c);
    CHECK_EQ(c.cw.pitch, 750);
    s.cwd_pitch = 520;                  /* its own, once saved, wins */
    dig_cfg_read(&s, &c);
    CHECK_EQ(c.cw.pitch, 520);
    s.cwd_pitch = 0;
    s.cw_pitch = 5000;                  /* SET's out of the decoder's range: 600 */
    dig_cfg_read(&s, &c);
    CHECK_EQ(c.cw.pitch, 600);
}

/* written, read back; every choice each page can make */
static void test_round_trip(void)
{
    struct settings s;
    struct dig_cfg c, d;

    memset(&s, 0, sizeof s);
    for (int sh = 0; sh < DIG_SHIFTS; sh++)
        for (int b = 0; b < DIG_BAUDS; b++)
            for (int t = 0; t < 4; t++) {
                dig_cfg_read(&s, &c);
                c.rtty.mark = 1000 + 10 * sh + b;
                c.rtty.shift_i = sh;
                c.rtty.baud_i = b;
                c.rtty.rev = t & 1;
                c.rtty.usos = t >> 1;
                dig_cfg_write(&s, &c);
                dig_cfg_read(&s, &d);
                CHECK(!memcmp(&c.rtty, &d.rtty, sizeof c.rtty));
            }
    for (int i = 0; i < DIG_CFG_PSK_SQLS; i++)
        for (int m = 0; m < 2; m++) {
            dig_cfg_read(&s, &c);
            c.psk.mode = m;
            c.psk.sql_i = i;
            c.psk.afc = (i + m) & 1;
            c.psk.hz = 200 + 100 * i + m;
            dig_cfg_write(&s, &c);
            dig_cfg_read(&s, &d);
            CHECK(!memcmp(&c.psk, &d.psk, sizeof c.psk));
        }
    for (int m = HELL_FELD; m <= HELL_FSKR; m++)
        for (int k = 0; k < HELL_CONTRASTS; k++) {
            dig_cfg_read(&s, &c);
            c.hell.mode = m;
            c.hell.contrast = k;
            c.hell.autos = k & 1;
            c.hell.tone = m == HELL_FSKR ? HELL_TONE_MAX + HELL_FSK_SHIFT : 300 + k * 10;
            dig_cfg_write(&s, &c);
            dig_cfg_read(&s, &d);
            CHECK(!memcmp(&c.hell, &d.hell, sizeof c.hell));
        }
    for (int a = 0; a < 2; a++) {
        dig_cfg_read(&s, &c);
        c.cw.pitch = a ? DIG_CW_MAX : DIG_CW_MIN;
        c.cw.autop = a;
        dig_cfg_write(&s, &c);
        dig_cfg_read(&s, &d);
        CHECK(!memcmp(&c.cw, &d.cw, sizeof c.cw));
    }
    for (int sv = -1; sv <= 1; sv++) {
        memset(&c, 0, sizeof c);        /* the structs' padding the same in both */
        memset(&d, 0, sizeof d);
        dig_cfg_read(&s, &c);
        c.navtex.stations = NAVTEX_ALL & ~(1u << (sv + 3));
        c.navtex.subjects = sv ? NAVTEX_ALL : NAVTEX_ALL & ~(1u << 25);
        c.navtex.autosave = sv;
        c.navtex.scan_off = (uint8_t)(2 * (sv + 1) + 2);    /* 2, 4, 6 */
        c.sstv.autosave = sv;
        c.acars.chan = ACARS_CHANS - 1 - (sv + 1);
        c.acars.save = sv;
        c.ais.chan_b = sv == 1;
        c.ais.save = sv;
        c.pocsag.baud_i = POCSAG_BAUDS - 1 - (sv + 1);
        c.pocsag.save = sv;
        c.pocsag.ric = sv == 1 ? POCSAG_RIC_MAX : sv == 0 ? 1 : 0;
        dig_cfg_write(&s, &c);
        dig_cfg_read(&s, &d);
        CHECK(!memcmp(&c, &d, sizeof c));
    }
}

/* POTA's: the program, the side, our park and summit; only a reference of
 * its program's form is kept */
static void test_pota(void)
{
    struct settings s;
    struct dig_cfg c;

    memset(&s, 0, sizeof s);
    dig_cfg_read(&s, &c);
    c.pota.prog = POTA_PROG_SOTA;
    c.pota.hunter = 1;
    strcpy(c.pota.ref[0], "K-0001");    /* made up */
    strcpy(c.pota.ref[1], "W1/AA-001");
    dig_cfg_write(&s, &c);
    CHECK_EQ(s.pota_prog, 2);
    CHECK_EQ(s.pota_side, 2);
    CHECK_STR(s.pota_park, "K-0001");
    CHECK_STR(s.pota_summit, "W1/AA-001");
    memset(&c, 0x55, sizeof c);
    dig_cfg_read(&s, &c);
    CHECK_EQ(c.pota.prog, POTA_PROG_SOTA);
    CHECK_EQ(c.pota.hunter, 1);
    CHECK_STR(c.pota.ref[0], "K-0001");
    CHECK_STR(c.pota.ref[1], "W1/AA-001");
    CHECK_STR(c.pota.ref[2], "");
    c.pota.prog = POTA_PROG_WWFF;       /* 3, and the reference in its 4 bytes */
    strcpy(c.pota.ref[2], "KFF-0001");
    dig_cfg_write(&s, &c);
    CHECK_EQ(s.pota_prog, 3);
    CHECK_STR(s.pota_park, "K-0001");
    memset(&c, 0x55, sizeof c);
    dig_cfg_read(&s, &c);
    CHECK_EQ(c.pota.prog, POTA_PROG_WWFF);
    CHECK_STR(c.pota.ref[2], "KFF-0001");
    c.pota.prog = POTA_PROG_SOTA;
    c.pota.ref[2][0] = 0;
    dig_cfg_write(&s, &c);
    CHECK_EQ((int)(s.wwff_ref[0] | s.wwff_ref[1] | s.wwff_ref[2] | s.wwff_ref[3]), 0);

    /* each in the other's place: not of that form, none */
    strcpy(s.pota_park, "W1/AA-001");
    strcpy(s.pota_summit, "K-0001");
    dig_cfg_read(&s, &c);
    CHECK_STR(c.pota.ref[0], "");
    CHECK_STR(c.pota.ref[1], "");
    /* no NUL in the 17 bytes: none (never read past the field) */
    memset(s.pota_park, 'A', sizeof s.pota_park);
    dig_cfg_read(&s, &c);
    CHECK_STR(c.pota.ref[0], "");
    /* a bad one on writing: none saved */
    strcpy(c.pota.ref[0], "NOT A PARK");
    dig_cfg_write(&s, &c);
    CHECK_STR(s.pota_park, "");
    /* lower case typed: kept as the page shows it, in capitals */
    strcpy(c.pota.ref[0], "k-0002");
    dig_cfg_write(&s, &c);
    CHECK_STR(s.pota_park, "K-0002");
}

/* RPT DIR, SCOUT and KEYER: every choice each page can make */
static void test_more_pages(void)
{
    struct settings s;
    struct dig_cfg c, d;

    memset(&s, 0, sizeof s);
    for (int r = 0; r < DIG_CFG_RPT_RANGES; r++)
        for (int b = 0; b < DIG_CFG_RPT_BANDS; b++)
            for (int a = 0; a < 2; a++) {
                dig_cfg_read(&s, &c);
                c.rptdir.range_i = r;
                c.rptdir.band_i = b;
                c.rptdir.ahead = a;
                c.scout.slots = 1 + (r + b) % DIG_CFG_SCOUT_SLOTS;
                c.scout.off = 0x5A5u >> a;
                c.kmem.cut = (r + a) % DIG_CFG_KMEM_CUTS;
                dig_cfg_write(&s, &c);
                dig_cfg_read(&s, &d);
                CHECK(!memcmp(&c.rptdir, &d.rptdir, sizeof c.rptdir));
                CHECK(!memcmp(&c.scout, &d.scout, sizeof c.scout));
                CHECK(!memcmp(&c.kmem, &d.kmem, sizeof c.kmem));
            }
    /* SCOUT's slots out of range: its own default (0), never 5 */
    s.scout_slots = 5;
    dig_cfg_read(&s, &c);
    CHECK_EQ(c.scout.slots, 0);
    c.scout.slots = 9;
    dig_cfg_write(&s, &c);
    CHECK_EQ(s.scout_slots, 0);
}

/* any byte value in 640..727: each field in range (a damaged or newer
 * file never gives a page a setting it cannot take) */
static void test_damaged(void)
{
    struct settings s;
    struct dig_cfg c;
    uint32_t r = 12345;

    for (int b = DIG_CFG_FIRST; b < DIG_CFG_END; b++)
        for (int v = 0; v < 256; v++) {
            memset(&s, 0, sizeof s);
            ((uint8_t *)&s)[b] = (uint8_t)v;
            dig_cfg_read(&s, &c);
            check_in_range(&c);
        }
    for (int i = 0; i < 2000; i++) {    /* all of them at once, at random */
        for (int b = DIG_CFG_FIRST; b < DIG_CFG_END; b++) {
            r = r * 1103515245u + 12345u;
            ((uint8_t *)&s)[b] = (uint8_t)(r >> 16);
        }
        dig_cfg_read(&s, &c);
        check_in_range(&c);
    }
    /* out of range on writing: kept as the default, never the bad value */
    memset(&s, 0, sizeof s);
    dig_cfg_read(&s, &c);
    c.rtty.mark = 99999;
    c.rtty.shift_i = DIG_SHIFTS;
    c.psk.sql_i = -3;
    c.hell.mode = HELL_OFF;
    c.pocsag.ric = POCSAG_RIC_MAX + 1;
    c.acars.chan = ACARS_CHANS;
    dig_cfg_write(&s, &c);
    CHECK_EQ(s.rtty_mark, 0);
    CHECK_EQ(s.rtty_shift, 0);
    CHECK_EQ(s.psk_sql, 0);
    CHECK_EQ(s.hell_mode, 0);
    CHECK_EQ((int)s.pocsag_ric, 0);
    CHECK_EQ(s.acars_chan, 0);
    dig_cfg_read(&s, &c);
    check_in_range(&c);
}

/* writing changes bytes 640..727 only: Transmit stays OFF (and every other
 * byte as it was), whatever the pages choose */
static void test_only_ours(void)
{
    struct settings s, before;
    struct dig_cfg c;
    uint32_t r = 777;

    for (int round = 0; round < 200; round++) {
        for (int b = 0; b < (int)sizeof s; b++) {
            r = r * 1103515245u + 12345u;
            ((uint8_t *)&s)[b] = (uint8_t)(r >> 16);
        }
        if (round == 0)
            memset(&s, 0, sizeof s);    /* a fresh install: Transmit OFF */
        before = s;
        dig_cfg_read(&s, &c);
        c.rtty.rev ^= 1;
        c.psk.hz = 1500;
        c.pocsag.save = 1;
        dig_cfg_write(&s, &c);
        CHECK(!memcmp(&s, &before, DIG_CFG_FIRST));
        CHECK_EQ(s.tx_enable, before.tx_enable);
        CHECK_EQ(s.tx_max_pct, before.tx_max_pct);
        CHECK_EQ(s.web_ptt, before.web_ptt);
        if (round == 0)
            CHECK_EQ(s.tx_enable | s.tx_max_pct | s.web_ptt, 0);
    }
}

/* the gui task's two calls: through settings_get / _set, a change only */
static void test_load_store(void)
{
    struct dig_cfg c;

    memset(&now, 0, sizeof now);
    now.tx_enable = 0;
    dig_cfg_load(&c);
    CHECK_EQ(c.rtty.mark, 2125);
    c.rtty.mark = 1445;
    c.ais.chan_b = 1;
    sets = 0;
    dig_cfg_store(&c);
    CHECK_EQ(sets, 1);
    CHECK_EQ(now.rtty_mark, 1445);
    CHECK_EQ(now.ais_chan, 2);
    CHECK_EQ(now.tx_enable, 0);
    dig_cfg_load(&c);
    CHECK_EQ(c.rtty.mark, 1445);
    CHECK_EQ(c.ais.chan_b, 1);
}

int main(void)
{
    test_layout();
    test_defaults();
    test_round_trip();
    test_pota();
    test_more_pages();
    test_damaged();
    test_only_ours();
    test_load_store();
    return check_done("test_dig_cfg");
}
