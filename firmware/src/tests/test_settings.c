/* settings.c with fat.c on a FAT16 card image in RAM */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#define dirty fat_dirty                 /* its own: the two "static int dirty" would be one here */
#include "../fs/fat.c"
#undef dirty
#include "fat_fail.h"
#include "../rtos/settings.c"
#include "passband.h"
#include "radio.h"
#include "../drivers/passband.c"
#include "../drivers/filpreset.c"
#include "../drivers/tx_guard.c"
#include "../drivers/vox.c"
#include "../app/tx_enable.c"
#include "../app/fpga_choice.c"
#include "call_alert.h"
#include "tuner.h"
#include "../drivers/tone_sql.c"

#define DIG_FIRST 640                   /* app/dig_cfg.h DIG_CFG_FIRST */

static uint8_t image[16 << 20];         /* mkfs.vfat writes it, 16 MB */
static uint8_t file[2048] __attribute__((aligned(4)));
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f set.img; mkfs.vfat -C -F 16 set.img 16384 >/dev/null") ||
        !(fp = fopen("set.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);

    /* \IC-705: a cluster of zeros made a directory (fat.c makes none) */
    CHECK(v.spc * 512 <= sizeof zeros);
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

/* the free bytes from 903 and the code plug channel's in @s: 0 none set
 * (900 ft8_log_ask, 901 needed_marks, 902 needed_sound are real settings
 * now, not counted here) */
static int cp_words(const struct settings *s)
{
    int v = s->cp_ch != 0 || s->cp_crc != 0;

    v |= s->hsx_tx_pct;
    v |= s->logsend_set;
    v |= s->tx_max_batt_pct;            /* 922: a real setting since 2026-12-26, 0 still "not set" */
    v |= s->wifi_roots;
    v |= s->rtc_off != 0 || s->rtc_off_at != 0;
    v |= s->tuner_type;                 /* 930, 931: real settings since 2026-12-27, 0 still "not set" */
    v |= s->tuner_power;
    v |= s->call_alert;                 /* 932: a real setting since 2026-12-26, 0 still "not set" */
    return v != 0;
}

/* as after a restart: nothing read, the defaults in RAM */
static void restart(void)
{
    static struct settings defaults;    /* settings.c's, as at the first call */
    static int kept;

    if (!kept) {
        defaults = now;
        kept = 1;
    }
    now = defaults;
    loaded = 0;
    from = -1;
    counts[0] = counts[1] = 0;
    dirty = 0;
    held = 0;
    ready = 0;
}

static uint32_t starts(void)
{
    struct settings s;

    settings_get(&s);
    return s.starts;
}

static const char *info(void)
{
    host_text_clear();
    settings_info();
    return host_text;
}

/* the layout version put_file writes: 1 the older builds' (and the test
   branches'), 2 int16's */
static int put_version = 1;

/* a settings file as some version might have written it */
static void put_file(const char *name, uint32_t count, const void *data, int n, int good)
{
    memcpy(file, good ? "IC705SET" : "IC705SEX", 8);
    put_le(file + 8, put_version, 2);
    put_le(file + 10, n, 2);
    put_le(file + 12, count, 4);
    memcpy(file + HEADER, data, n);
    put_le(file + 16, crc32(file + HEADER, n), 4);
    CHECK_EQ(fat_write(ic705_dir, name, file, HEADER + n, 0x5B87, 0), 0);
}

static void test_no_card(void)
{
    restart();
    ic705_dir = 0;
    settings_load();
    CHECK_EQ(starts(), 0);
    CHECK_EQ(settings_save(), E_NOCARD);
    CHECK(host_same(info(), "settings: the defaults, not saved (card: not read)\n"));
}

static void test_in_turn(void)
{
    restart();
    settings_load();
    CHECK_EQ(starts(), 1);
    CHECK(host_same(info(), "settings: the defaults, no file yet; started 1 times\n"));

    for (int i = 1; i <= 4; i++) {      /* BIN, BAK, BIN, BAK */
        CHECK_EQ(settings_save(), 0);
        restart();
        settings_load();
        CHECK_EQ(from, (i - 1) % 2);
        CHECK_EQ(counts[from], i);
        CHECK_EQ(starts(), i + 1);
    }
    CHECK(host_same(info(), "settings: SETTINGS.BAK, saved 4 times, started 5 times\n"));
}

static void test_damaged(void)
{
    uint32_t s7 = 7, s9 = 9;

    put_file("SETTINGS.BIN", 20, &s7, 4, 1);
    put_file("SETTINGS.BAK", 21, &s9, 4, 1);
    restart();
    settings_load();
    CHECK_EQ(starts(), 10);             /* the higher count */

    put_file("SETTINGS.BAK", 22, &s9, 4, 0);   /* bad magic */
    restart();
    settings_load();
    CHECK_EQ(starts(), 8);

    put_file("SETTINGS.BAK", 23, &s9, 4, 1);
    file[HEADER] ^= 1;                  /* the data no longer fits its CRC */
    CHECK_EQ(fat_write(ic705_dir, "SETTINGS.BAK", file, HEADER + 4, 0x5B87, 0), 0);
    restart();
    settings_load();
    CHECK_EQ(starts(), 8);

    /* the next save goes over the bad one, the good one stays */
    CHECK_EQ(settings_save(), 0);
    CHECK_EQ(from, 1);
    CHECK_EQ(counts[1], 21);
    restart();
    settings_load();
    CHECK_EQ(starts(), 9);
}

/* the fields in what was the named padding after ft8_bg (313..315): each
 * one byte, 0 its default */
static const struct {
    const char *name;
    size_t at;
} late[] = {
    { "tx_region", offsetof(struct settings, tx_region) },  /* 1: Japan's plan */
    { "utc_auto", offsetof(struct settings, utc_auto) },    /* 1: Auto (GPS) */
    { "scope_labels", offsetof(struct settings, scope_labels) },    /* 1: Mode Labels on Scope ON */
};
#define LATE (int)(sizeof late / sizeof late[0])

static uint8_t late_get(const struct settings *s, int i)
{
    return ((const uint8_t *)s)[late[i].at];
}

/* a 316-byte file as saved before any of the late fields: every byte
 * 0xFF (so the earlier fields read back as the file has them) but 313..315,
 * the named padding, 0; utc_offset_q UTC-05:00 */
static void put_before_late(uint32_t count)
{
    uint8_t old[316];

    memset(old, 0xFF, sizeof old);
    CHECK_EQ((int)offsetof(struct settings, utc_offset_q), 121);
    old[121] = (uint8_t)-20;
    old[313] = old[314] = old[315] = 0;
    put_file("SETTINGS.BIN", count, old, sizeof old, 1);
    put_file("SETTINGS.BAK", 0, "", 0, 0);
}

static void test_late_fields(void)
{
    /* every older layout the tests know (0 bytes, then before bt_af,
     * scope3d_plain, tx_tot_min, My Station, splash_off, ft8_bg, and 316
     * bytes with 313..315 the named padding) reads each late field as 0:
     * the US plan, UTC Offset Mode Manual, Mode Labels on Scope OFF */
    static const int sizes[] = { 0, 116, 272, 276, 280, 308, 312, 316 };

    for (int k = 0; k < (int)(sizeof sizes / sizeof sizes[0]); k++) {
        uint8_t old[316];
        struct settings s;

        memset(old, 0xFF, sizeof old);
        old[313] = old[314] = old[315] = 0;
        put_file("SETTINGS.BIN", 200 + k, old, sizes[k], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        for (int i = 0; i < LATE; i++) {
            if (late_get(&s, i) != 0)
                printf("%d-byte file: %s %d\n", sizes[k], late[i].name, late_get(&s, i));
            CHECK_EQ(late_get(&s, i), 0);
        }
    }

    /* the 316-byte layout before them: the fields before read from the
     * file, the manual UTC offset kept */
    {
        struct settings s;

        put_before_late(300);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(from, 0);
        CHECK_EQ(s.ft8_bg, 0xFF);       /* ours, read from the file */
        CHECK_EQ(s.utc_offset_q, -20);
        for (int i = 0; i < LATE; i++)
            CHECK_EQ(late_get(&s, i), 0);
    }

    /* each set alone, saved and read back: the others stay 0, the fields
     * before as they were */
    for (int i = 0; i < LATE; i++) {
        struct settings s;

        put_before_late(310 + 10 * i);
        restart();
        settings_load();
        settings_get(&s);
        ((uint8_t *)&s)[late[i].at] = 1;
        settings_set(&s);
        CHECK_EQ(settings_save(), 0);
        restart();
        settings_load();
        settings_get(&s);
        for (int j = 0; j < LATE; j++) {
            if (late_get(&s, j) != (j == i))
                printf("%s set: %s %d\n", late[i].name, late[j].name, late_get(&s, j));
            CHECK_EQ(late_get(&s, j), j == i);
        }
        CHECK_EQ(s.ft8_bg, 0xFF);
        CHECK_EQ(s.utc_offset_q, -20);
    }

    /* set one after another, each saved: all kept; then each cleared alone */
    {
        struct settings s;

        put_before_late(400);
        restart();
        settings_load();
        for (int i = 0; i < LATE; i++) {
            settings_get(&s);
            ((uint8_t *)&s)[late[i].at] = 1;
            settings_set(&s);
            CHECK_EQ(settings_save(), 0);
            restart();
            settings_load();
        }
        settings_get(&s);
        for (int i = 0; i < LATE; i++)
            CHECK_EQ(late_get(&s, i), 1);
        for (int i = 0; i < LATE; i++) {
            settings_get(&s);
            ((uint8_t *)&s)[late[i].at] = 0;
            settings_set(&s);
            CHECK_EQ(settings_save(), 0);
            restart();
            settings_load();
            settings_get(&s);
            for (int j = 0; j < LATE; j++)
                CHECK_EQ(late_get(&s, j), j > i);
        }
        CHECK_EQ(s.ft8_bg, 0xFF);
        CHECK_EQ(s.utc_offset_q, -20);
    }
}

static void test_layouts(void)
{
    /* a newer layout: one more field, whatever the size now */
    uint32_t longer[sizeof(struct settings) / 4 + 1] = { 30 };

    longer[sizeof longer / 4 - 1] = 99;
    CHECK(sizeof longer > sizeof(struct settings));
    put_file("SETTINGS.BIN", 40, longer, sizeof longer, 1);
    put_file("SETTINGS.BAK", 0, "", 0, 0);
    restart();
    settings_load();
    CHECK_EQ(starts(), 31);

    put_file("SETTINGS.BIN", 41, "", 0, 1);    /* an older one: no fields */
    restart();
    settings_load();
    CHECK_EQ(starts(), 1);              /* the default, counted */

    /* the layout before bt_af: 116 bytes, its padding 113..115 anything */
    {
        uint8_t old[116];
        struct settings s;

        CHECK_EQ((int)offsetof(struct settings, bt_af), 116);
        memset(old, 0, sizeof old);
        put_file("SETTINGS.BIN", 50, old, sizeof old, 1);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.bt_af, 0x33);        /* stock's default, not the padding */
    }
    /* the layout before scope3d_plain: 272 bytes, its padding 270..271
     * anything; the 3D view's auto look, the default, stays */
    {
        uint8_t old[272];
        struct settings s;

        CHECK_EQ((int)offsetof(struct settings, scope3d_plain), 272);
        memset(old, 0xFF, sizeof old);
        put_file("SETTINGS.BIN", 60, old, sizeof old, 1);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.scope3d_plain, 0);
    }
    /* the layout before tx_tot_min: 276 bytes, its padding 273..275
     * anything; the time-out timer keeps its default (0: 3 min) */
    {
        uint8_t old[276];
        struct settings s;

        CHECK_EQ((int)offsetof(struct settings, tx_tot_min), 276);
        memset(old, 0xFF, sizeof old);
        put_file("SETTINGS.BIN", 60, old, sizeof old, 1);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.tx_tot_min, 0);
    }
    /* upstream's SET > My Station and RDS fields, after ours (settings.h):
     * where they are, and the layout before them, 280 bytes (277..279
     * padding, anything), leaves them not set, RDS on */
    CHECK_EQ((int)offsetof(struct settings, old_padding8), 277);
    CHECK_EQ((int)offsetof(struct settings, my_call), 280);
    CHECK_EQ((int)offsetof(struct settings, my_note), 289);
    CHECK_EQ((int)offsetof(struct settings, old_padding9), 294);
    CHECK_EQ((int)offsetof(struct settings, dmr_id), 296);
    CHECK_EQ((int)offsetof(struct settings, ft8_call), 133);  /* tools/test_sim_fit.py writes it */
    CHECK_EQ((int)offsetof(struct settings, p25_id), 300);
    CHECK_EQ((int)offsetof(struct settings, nxdn_id), 304);
    CHECK_EQ((int)offsetof(struct settings, rds_off), 306);
    CHECK_EQ((int)offsetof(struct settings, old_padding10), 307);
    CHECK_EQ((int)offsetof(struct settings, splash_off), 308);
    CHECK_EQ((int)offsetof(struct settings, pad309), 309);
    CHECK_EQ((int)offsetof(struct settings, ft8_bg), 312);
    CHECK_EQ((int)offsetof(struct settings, tx_region), 313);
    CHECK_EQ((int)offsetof(struct settings, utc_auto), 314);
    CHECK_EQ((int)offsetof(struct settings, scope_labels), 315);
    CHECK_EQ((int)offsetof(struct settings, rx_soft), 316);
    CHECK_EQ((int)offsetof(struct settings, pad317), 317);
    CHECK_EQ((int)offsetof(struct settings, fil_preset), 320);
    CHECK_EQ((int)offsetof(struct settings, fil_preset[5][2]), 337);
    CHECK_EQ((int)offsetof(struct settings, pbt), 338);
    CHECK_EQ((int)offsetof(struct settings, tx_enable), 344);
    CHECK_EQ((int)offsetof(struct settings, tx_max_pct), 345);
    CHECK_EQ((int)offsetof(struct settings, tx_auto_min), 346);
    CHECK_EQ((int)offsetof(struct settings, pad347), 347);
    CHECK_EQ((int)offsetof(struct settings, fpga_choice), 348);
    CHECK_EQ((int)offsetof(struct settings, hw_wdt), 349);
    CHECK_EQ((int)offsetof(struct settings, replay_len), 350);
    CHECK_EQ((int)offsetof(struct settings, pad351), 351);
    CHECK_EQ((int)offsetof(struct settings, scan_lock_sig), 352);
    CHECK_EQ((int)offsetof(struct settings, scan_group_sig), 354);
    CHECK_EQ((int)offsetof(struct settings, scan_groups_off), 356);
    CHECK_EQ((int)offsetof(struct settings, scan_lock), 357);
    CHECK_EQ((int)sizeof(((struct settings *)0)->scan_lock), 25);
    CHECK_EQ((int)offsetof(struct settings, emg_key), 382);
    CHECK_EQ((int)offsetof(struct settings, pad383), 383);
    CHECK_EQ((int)offsetof(struct settings, civ_usb), 384);
    CHECK_EQ((int)offsetof(struct settings, civ_addr), 385);
    CHECK_EQ((int)offsetof(struct settings, usb_audio), 386);
    CHECK_EQ((int)offsetof(struct settings, theme), 387);
    CHECK_EQ((int)offsetof(struct settings, theme_card), 388);
    CHECK_EQ((int)sizeof(((struct settings *)0)->theme_card), 8);
    CHECK_EQ((int)offsetof(struct settings, track_on), 396);
    CHECK_EQ((int)offsetof(struct settings, track_iv), 397);
    CHECK_EQ((int)offsetof(struct settings, track_fmt), 398);
    CHECK_EQ((int)offsetof(struct settings, web_ptt), 399);
    CHECK_EQ((int)offsetof(struct settings, fd_node), 400);
    CHECK_EQ((int)offsetof(struct settings, pad401), 401);
    CHECK_EQ((int)offsetof(struct settings, fd_last), 404);
    CHECK_EQ((int)offsetof(struct settings, comp_on), 408);
    CHECK_EQ((int)offsetof(struct settings, pad409), 409);
    /* upstream's keyer and battery bytes (9bd89ef), renumbered past ours */
    CHECK_EQ((int)offsetof(struct settings, keyer_saved), 412);
    CHECK_EQ((int)offsetof(struct settings, key_delay), 420);
    CHECK_EQ((int)offsetof(struct settings, batt_bars), 421);
    CHECK_EQ((int)offsetof(struct settings, pad422), 422);
    /* the DV TX settings (tx-dv), renumbered past them */
    CHECK_EQ((int)offsetof(struct settings, dvtx_dmr_tg), 424);
    CHECK_EQ((int)offsetof(struct settings, dvtx_dmr_contact), 428);
    CHECK_EQ((int)offsetof(struct settings, dvtx_p25_nac), 432);
    CHECK_EQ((int)offsetof(struct settings, dvtx_p25_tg), 434);
    CHECK_EQ((int)offsetof(struct settings, dvtx_nxdn_grp), 436);
    CHECK_EQ((int)offsetof(struct settings, dvtx_dmr_cc), 438);
    CHECK_EQ((int)offsetof(struct settings, dvtx_ysf_dgid), 439);
    CHECK_EQ((int)offsetof(struct settings, dvtx_nxdn_ran), 440);
    CHECK_EQ((int)offsetof(struct settings, dvtx_m17_can), 441);
    CHECK_EQ((int)offsetof(struct settings, pad442), 442);
    CHECK_EQ((int)offsetof(struct settings, dvtx_ysf_dst), 444);
    CHECK_EQ((int)offsetof(struct settings, dvtx_m17_dst), 454);
    CHECK_EQ((int)offsetof(struct settings, pad463), 463);
    /* the hotspot's bytes (MENU > DV > DV GW, docs/HOTSPOT.md), renumbered past them */
    CHECK_EQ((int)offsetof(struct settings, hsx_net), 464);
    CHECK_EQ((int)offsetof(struct settings, hsx_rf_modes), 465);
    CHECK_EQ((int)offsetof(struct settings, hsx_relay), 466);
    CHECK_EQ((int)offsetof(struct settings, hsx_rf_tx), 467);
    CHECK_EQ((int)offsetof(struct settings, hsx_rx_hz), 468);
    CHECK_EQ((int)offsetof(struct settings, hsx_tg), 472);
    CHECK_EQ((int)offsetof(struct settings, hsx_cc), 476);
    CHECK_EQ((int)offsetof(struct settings, hsx_essid), 477);
    CHECK_EQ((int)offsetof(struct settings, hsx_tx_mode), 478);
    CHECK_EQ((int)offsetof(struct settings, hsx_tot_min), 479);
    CHECK_EQ((int)offsetof(struct settings, hsx_host), 480);
    CHECK_EQ((int)offsetof(struct settings, hsx_port), 520);
    CHECK_EQ((int)offsetof(struct settings, hsx_mod), 522);
    CHECK_EQ((int)offsetof(struct settings, hsx_slot), 523);
    CHECK_EQ((int)offsetof(struct settings, hsx_pass), 524);
    CHECK_EQ((int)offsetof(struct settings, hsx_opts), 548);
    CHECK_EQ((int)offsetof(struct settings, hsx_hang_s), 612);
    CHECK_EQ((int)offsetof(struct settings, hsx_pos), 613);
    CHECK_EQ((int)offsetof(struct settings, hsx_rf_auto), 614);
    CHECK_EQ((int)offsetof(struct settings, hsx_links), 615);
    /* SET > Voice Modes' bytes (cloud/settings-voice 450..468), renumbered past them */
    CHECK_EQ((int)offsetof(struct settings, vs_agc), 616);
    CHECK_EQ((int)offsetof(struct settings, vs_filter), 622);
    CHECK_EQ((int)offsetof(struct settings, vs_funcs), 630);
    CHECK_EQ((int)offsetof(struct settings, vs_funcs_start), 631);
    CHECK_EQ((int)offsetof(struct settings, dpmr_voice_off), 632);
    CHECK_EQ((int)offsetof(struct settings, dpmr_invert), 633);
    CHECK_EQ((int)offsetof(struct settings, dpmr_chan), 634);
    CHECK_EQ((int)offsetof(struct settings, pad635), 635);
    /* the data pages' bytes (cloud/settings-digital 600..687), renumbered past them */
    CHECK_EQ((int)offsetof(struct settings, rtty_mark), 640);  /* the data pages' (app/dig_cfg.h) */
    CHECK_EQ((int)offsetof(struct settings, pocsag_ric), 676);
    CHECK_EQ((int)offsetof(struct settings, pota_summit), 699);
    CHECK_EQ((int)offsetof(struct settings, kmem_cut), 726);
    /* SET > Display > Start-up Morse (app/startup_cw.h), after them */
    CHECK_EQ((int)offsetof(struct settings, startup_cw), 728);
    CHECK_EQ((int)offsetof(struct settings, startup_cw_text), 729);
    CHECK_EQ((int)sizeof(((struct settings *)0)->startup_cw_text), 31);
    /* SET > Voice Modes, the second pass (cloud/settings-voice2), after them */
    CHECK_EQ((int)offsetof(struct settings, vs_wfm_mono), 760);
    CHECK_EQ((int)offsetof(struct settings, vs_ssb_tbw), 761);
    CHECK_EQ((int)offsetof(struct settings, pad762), 762);
    CHECK_EQ((int)offsetof(struct settings, dv_dmr_tg_more), 764);
    /* the data pages' second pass (cloud/settings-digital2 800..883), after them */
    CHECK_EQ((int)offsetof(struct settings, ft8_off), 776);  /* app/dig_cfg2.h */
    CHECK_EQ((int)offsetof(struct settings, ardop_target), 784);
    CHECK_EQ((int)offsetof(struct settings, wl_gw), 796);
    CHECK_EQ((int)offsetof(struct settings, aprs_min), 807);
    CHECK_EQ((int)offsetof(struct settings, kmem_nr), 808);
    CHECK_EQ((int)offsetof(struct settings, aprs_comment), 816);
    CHECK_EQ((int)offsetof(struct settings, navtex_center), 856);
    CHECK_EQ((int)offsetof(struct settings, wx_units), 860);  /* MENU > MAPS > WEATHER */
    CHECK_EQ((int)offsetof(struct settings, pskrep), 861);    /* SET > Function > PSKReporter */
    CHECK_EQ((int)offsetof(struct settings, dv_call_own), 862);   /* cloud/my-call */
    CHECK_EQ((int)offsetof(struct settings, pad863), 863);
    CHECK_EQ((int)offsetof(struct settings, vs_wfm_deemph), 864);    /* SET > Voice Modes: WFM de-emphasis */
    CHECK_EQ((int)offsetof(struct settings, vs_nb_level), 865);      /* ... the NB's LEVEL, WIDTH, DEPTH */
    CHECK_EQ((int)offsetof(struct settings, vs_nb_width), 866);
    CHECK_EQ((int)offsetof(struct settings, vs_nb_depth), 867);
    CHECK_EQ((int)offsetof(struct settings, vs_nr_level), 868);      /* ... NR's level */
    CHECK_EQ((int)offsetof(struct settings, vs_monitor), 869);       /* ... MULTI > MONITOR on */
    CHECK_EQ((int)offsetof(struct settings, hsx_xcode), 870); /* DV GW RF > XCODE (hs-transcode, 864 on its branch) */
    CHECK_EQ((int)offsetof(struct settings, fdv_mode), 871);  /* FreeDV's sub-mode (VA3BPF's #71; 864 on upstream-1222) */
    CHECK_EQ((int)offsetof(struct settings, rx800_on), 872);  /* SET > Function > 800 MHz RX (rx800.h) */
    CHECK_EQ((int)offsetof(struct settings, heard), 873);     /* SET > Function > Heard Map (heard.h, 864 on its branch) */
    CHECK_EQ((int)offsetof(struct settings, pad874), 874);
    CHECK_EQ((int)offsetof(struct settings, dup_dir), 876);   /* FM/DV duplex: DUP (duplex.h) */
    CHECK_EQ((int)offsetof(struct settings, dup_auto), 877);  /* ... the Auto Repeater */
    CHECK_EQ((int)offsetof(struct settings, dup_offset_khz), 878);    /* ... the offsets, 10 m .. 70 cm */
    CHECK_EQ((int)offsetof(struct settings, pad886), 886);
    CHECK_EQ((int)offsetof(struct settings, tone_mode), 888); /* FM's tone squelch (tone_sql.h; 952 on its branch) */
    CHECK_EQ((int)offsetof(struct settings, tone_ctcss), 889);
    CHECK_EQ((int)offsetof(struct settings, tone_dcs), 890);
    CHECK_EQ((int)offsetof(struct settings, tone_dcs_inv), 892);
    CHECK_EQ((int)offsetof(struct settings, pad893), 893);
    CHECK_EQ((int)offsetof(struct settings, vox_gain), 896);  /* SET > Function > VOX GAIN (vox.h, #118; 874 on its branch) */
    CHECK_EQ((int)offsetof(struct settings, vox_anti), 897);  /* ... ANTI VOX */
    CHECK_EQ((int)offsetof(struct settings, vox_delay), 898); /* ... VOX DELAY */
    CHECK_EQ((int)offsetof(struct settings, pad899), 899);
    CHECK_EQ((int)offsetof(struct settings, ft8_log_ask), 900);       /* SET > Function "log FT8 without asking" */
    CHECK_EQ((int)offsetof(struct settings, needed_marks), 901);      /* SET > Function "Needed marks" (needed.h) */
    CHECK_EQ((int)offsetof(struct settings, needed_sound), 902);      /* SET > Function "Needed sound" */
    CHECK_EQ((int)offsetof(struct settings, hsx_tx_pct), 903);   /* DV GW > TX POWER */
    CHECK_EQ((int)offsetof(struct settings, rtc_off), 904);   /* the clock chip (utc_clock.h) */
    CHECK_EQ((int)offsetof(struct settings, rtc_off_at), 908);
    CHECK_EQ((int)offsetof(struct settings, hsx_pass_srv), 912);
    CHECK_EQ((int)offsetof(struct settings, hsx_card_srv), 916);
    CHECK_EQ((int)offsetof(struct settings, hsx_host_net), 920);
    CHECK_EQ((int)offsetof(struct settings, logsend_set), 921);         /* LOG SEND's: never the power's */
    CHECK_EQ((int)sizeof ((struct settings *)0)->logsend_set, 1);
    CHECK_EQ((int)offsetof(struct settings, tx_max_batt_pct), 922);     /* Max TX Power (Batt) */
    CHECK_EQ((int)sizeof ((struct settings *)0)->tx_max_batt_pct, 1);
    CHECK_EQ((int)offsetof(struct settings, wifi_roots), 923);
    CHECK_EQ((int)sizeof ((struct settings *)0)->wifi_roots, 1);
    CHECK_EQ((int)offsetof(struct settings, cp_crc), 924);    /* the code plug channel the radio is on (cp_tune.h) */
    CHECK_EQ((int)offsetof(struct settings, cp_ch), 928);
    CHECK_EQ((int)offsetof(struct settings, tuner_type), 930);
    CHECK_EQ((int)offsetof(struct settings, tuner_power), 931);
    CHECK_EQ((int)offsetof(struct settings, call_alert), 932);        /* SET > Function > Call Alert (call_alert.h) */
    CHECK_EQ((int)sizeof ((struct settings *)0)->call_alert, 1);
    CHECK_EQ((int)offsetof(struct settings, lang_card), 933); /* SET > Display > Language (lang_card.h) */
    CHECK_EQ((int)offsetof(struct settings, sleep_code), 934);        /* SET > Function: Sleep (app/sleep.h) */
    CHECK_EQ((int)offsetof(struct settings, dim_code), 935);
    CHECK_EQ((int)offsetof(struct settings, nap_wifi), 936);
    CHECK_EQ((int)offsetof(struct settings, nap_bt), 937);
    CHECK_EQ((int)offsetof(struct settings, nap_gps), 938);
    CHECK_EQ((int)offsetof(struct settings, setup_done), 939);        /* the setup wizard seen (setup_wiz.h) */
    CHECK_EQ((int)offsetof(struct settings, dtx_on), 940);    /* dTX / XIT (txfreq.h) */
    CHECK_EQ((int)offsetof(struct settings, split_on), 941);  /* SPLIT */
    CHECK_EQ((int)offsetof(struct settings, split_hz), 944);  /* SPLIT's TX frequency */
    CHECK_EQ((int)offsetof(struct settings, bcl_on), 948);    /* Busy Lockout (tx_guard.h) */
    CHECK_EQ((int)offsetof(struct settings, dstar_tx_msg), 952);      /* D-STAR TX message, 20 characters */
    CHECK_EQ((int)offsetof(struct settings, scan_src), 1080); /* SCAN > SCANNER's SOURCE (scanner.h) */
    CHECK_EQ((int)offsetof(struct settings, scan_band_lo), 1084);
    CHECK_EQ((int)sizeof(struct settings), 1096);       /* ... dstar_tx_msg 952..971, the jobs' block 972..1035 */
    CHECK_EQ((int)sizeof(struct settings) % 4, 0);
    CHECK(HEADER + sizeof(struct settings) <= sizeof buf);     /* a file still fits settings.c's buffer */
    {
        uint8_t old[280];
        struct settings s;

        memset(old, 0xFF, sizeof old);
        put_file("SETTINGS.BIN", 70, old, sizeof old, 1);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.tx_tot_min, 0xFF);   /* ours, read from the file */
        CHECK_EQ(s.my_call[0], 0);
        CHECK_EQ(s.my_note[0], 0);
        CHECK_EQ((int)s.dmr_id, 0);
        CHECK_EQ((int)s.p25_id, 0);
        CHECK_EQ((int)s.nxdn_id, 0);
        CHECK_EQ(s.rds_off, 0);
    }
    /* the layout before splash_off: 308 bytes, its padding 307 anything;
     * the start screen stays on, the default */
    {
        uint8_t old[308];
        struct settings s;

        memset(old, 0xFF, sizeof old);
        put_file("SETTINGS.BIN", 80, old, sizeof old, 1);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.rds_off, 0xFF);      /* ours, read from the file */
        CHECK_EQ(s.splash_off, 0);
        CHECK_EQ(s.pad309[0] | s.pad309[1] | s.pad309[2], 0);
        CHECK_EQ(s.ft8_bg, 0);
    }
    /* OFF saved and read back */
    {
        struct settings s;

        restart();
        settings_load();
        settings_get(&s);
        s.splash_off = 1;
        settings_set(&s);
        CHECK_EQ(settings_save(), 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.splash_off, 1);
    }
    /* the layout before ft8_bg: 312 bytes, splash_off its last field and
     * 309..311 padding (0 in the files that have it); FT8 in Background
     * stays OFF, the default */
    {
        uint8_t old[312];
        struct settings s;

        memset(old, 0xFF, sizeof old);
        old[309] = old[310] = old[311] = 0;
        put_file("SETTINGS.BIN", 90, old, sizeof old, 1);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.splash_off, 0xFF);   /* ours, read from the file */
        CHECK_EQ(s.ft8_bg, 0);
        CHECK_EQ(s.tx_region, 0);       /* no plan chosen: the radio's own (tx_guard_load_region; never wider than before) */
        CHECK_EQ(s.utc_auto, 0);        /* Manual, as before */
        CHECK_EQ(s.scope_labels, 0);    /* OFF, as before */
        CHECK_EQ(s.hw_wdt, 0);          /* the chip's watchdog off: the safe default */
        CHECK_EQ(s.replay_len | s.pad351, 0);
        CHECK_EQ(s.fpga_choice, FPGA_CHOICE_OURS); /* not in the file: the default */
    }
    /* ON saved and read back */
    {
        struct settings s;

        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.ft8_bg, 0);
        s.ft8_bg = 1;
        settings_set(&s);
        CHECK_EQ(settings_save(), 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.ft8_bg, 1);
    }
    test_late_fields();
    /* the layout before rx_soft: 316 bytes, scope_labels its last field
     * (313..315 the late fields, 0 here); the filters stay SHARP, the
     * default */
    {
        uint8_t old[316];
        struct settings s;

        memset(old, 0xFF, sizeof old);
        old[313] = old[314] = old[315] = 0;
        put_file("SETTINGS.BIN", 100, old, sizeof old, 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);     /* not a newer one from the tests above */
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.ft8_bg, 0xFF);       /* ours, read from the file */
        CHECK_EQ(s.rx_soft, 0);
        CHECK_EQ(s.scope_labels, 0);
        CHECK_EQ(s.pad317[0] | s.pad317[1] | s.pad317[2], 0);
    }
    /* every older size the tests know, the 316 included: rx_soft reads 0
     * (SHARP), and so do the padding after it, the FIL presets and PBT
     * (the 320 is below, with fil_preset) */
    {
        static const int sizes[] = { 0, 116, 272, 276, 280, 308, 312, 316 };

        for (int k = 0; k < (int)(sizeof sizes / sizeof sizes[0]); k++) {
            uint8_t old[316];
            struct settings s;

            memset(old, 0xFF, sizeof old);
            old[313] = old[314] = old[315] = 0;
            put_file("SETTINGS.BIN", 500 + k, old, sizes[k], 1);
            put_file("SETTINGS.BAK", 0, "", 0, 0);
            restart();
            settings_load();
            settings_get(&s);
            CHECK_EQ(s.rx_soft, 0);
            CHECK_EQ(s.pad317[0] | s.pad317[1] | s.pad317[2], 0);
            for (int m = 0; m < 6; m++)
                for (int f = 0; f < 3; f++)
                    CHECK_EQ(s.fil_preset[m][f], 0);
            for (int i = 0; i < 6; i++)
                CHECK_EQ(s.pbt[i], 0);
        }
    }
    /* SOFT saved and read back */
    {
        struct settings s;

        restart();
        settings_load();
        settings_get(&s);
        s.rx_soft = PASSBAND_SOFT_SSB | PASSBAND_SOFT_CW;
        settings_set(&s);
        CHECK_EQ(settings_save(), 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.rx_soft, PASSBAND_SOFT_SSB | PASSBAND_SOFT_CW);
    }
    /* the layout before fil_preset: 320 bytes, rx_soft its last field and
     * 317..319 padding; every FIL slot reads 0, the stock filter */
    {
        uint8_t old[320];
        struct settings s;

        memset(old, 0xFF, sizeof old);
        old[317] = old[318] = old[319] = 0;
        put_file("SETTINGS.BIN", 1000, old, sizeof old, 1);   /* newer than the save above */
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.rx_soft, 0xFF);      /* ours, read from the file */
        for (int m = 0; m < 6; m++)
            for (int f = 0; f < 3; f++)
                CHECK_EQ(s.fil_preset[m][f], 0);
        for (int i = 0; i < 6; i++)
            CHECK_EQ(s.pbt[i], 0);      /* no PBT shift */
    }
    /* FIL slots set, saved and read back */
    {
        struct settings s;

        restart();
        settings_load();
        settings_get(&s);
        s.fil_preset[RADIO_USB][0] = 7;         /* 4.5k */
        s.fil_preset[RADIO_CW][2] = 1;          /* 50 Hz */
        s.fil_preset[RADIO_AM][1] = 5;          /* +-6k */
        settings_set(&s);
        CHECK_EQ(settings_save(), 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.fil_preset[RADIO_USB][0], 7);
        CHECK_EQ(s.fil_preset[RADIO_CW][2], 1);
        CHECK_EQ(s.fil_preset[RADIO_AM][1], 5);
        CHECK_EQ(s.fil_preset[RADIO_LSB][0], 0);
        CHECK_EQ(filp_width(RADIO_USB, s.fil_preset[RADIO_USB][0] - 1), 4500);
        CHECK_EQ(filp_width(RADIO_CW, s.fil_preset[RADIO_CW][2] - 1), 50);
        CHECK(filp_slot_ok(RADIO_AM, s.fil_preset[RADIO_AM][1]));
    }
    /* PBT kept per mode, in 50 Hz steps, both ways */
    {
        struct settings s;

        restart();
        settings_load();
        settings_get(&s);
        s.pbt[RADIO_USB] = 150 / PASSBAND_SHIFT_STEP;
        s.pbt[RADIO_CW] = -PASSBAND_SHIFT_MAX / PASSBAND_SHIFT_STEP;
        settings_set(&s);
        CHECK_EQ(settings_save(), 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.pbt[RADIO_USB] * PASSBAND_SHIFT_STEP, 150);
        CHECK_EQ(s.pbt[RADIO_CW] * PASSBAND_SHIFT_STEP, -1200);
        CHECK_EQ(s.pbt[RADIO_LSB], 0);
        CHECK(passband_shift_ok(s.pbt[RADIO_CW] * PASSBAND_SHIFT_STEP));
        /* a byte the dial cannot give reads as none (main.c) */
        CHECK(!passband_shift_ok(100 * PASSBAND_SHIFT_STEP));
        CHECK(!passband_shift_ok(-25 * PASSBAND_SHIFT_STEP));
    }
    /* SET > Function > FPGA (byte 348): every older size, the 344 of the
     * filters and the 348 of the transmit switch included, has no byte
     * there and starts on the default, Open705's FPGA (FPGA_CHOICE_OURS);
     * 344..347 come back as the file has them */
    {
        static const int sizes[] = { 0, 116, 272, 276, 280, 308, 312, 316, 320, 344, 348 };

        for (int k = 0; k < (int)(sizeof sizes / sizeof sizes[0]); k++) {
            uint8_t old[348];
            struct settings s;

            memset(old, 0xFF, sizeof old);
            old[313] = old[314] = old[315] = 0;
            old[344] = 1;                       /* tx_enable ON */
            old[345] = 25;                      /* ... and tx_max_pct */
            old[346] = old[347] = 0;
            put_file("SETTINGS.BIN", 2000 + k, old, sizes[k], 1);
            put_file("SETTINGS.BAK", 0, "", 0, 0);
            restart();
            settings_load();
            settings_get(&s);
            CHECK_EQ(s.fpga_choice, FPGA_CHOICE_OURS);
            CHECK_EQ(fpga_choice_decode(s.fpga_choice), FPGA_OURS);
            CHECK_EQ(s.hw_wdt | s.replay_len | s.pad351, 0);
            if (sizes[k] == 348) {
                CHECK_EQ(s.tx_enable, 1);      /* kept, not ours to change */
                CHECK_EQ(s.tx_max_pct, 25);
            } else {
                CHECK_EQ(s.tx_enable | s.tx_max_pct | s.tx_auto_min | s.pad347, 0);
            }
        }
    }
    /* no settings file at all (a new card): Open705's FPGA, the default */
    {
        struct settings s;

        make_card();                    /* no SETTINGS.BIN, no SETTINGS.BAK */
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.fpga_choice, FPGA_CHOICE_OURS);
        CHECK_EQ(fpga_choice_decode(s.fpga_choice), FPGA_OURS);
    }
    /* Stock saved by an earlier build (a 352-byte file, 0 at 348) stays
     * Stock, in both files and after saving again */
    {
        uint8_t full[352];
        struct settings s;

        memset(full, 0, sizeof full);
        put_file("SETTINGS.BIN", 3001, full, sizeof full, 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.fpga_choice, 0);
        CHECK_EQ(fpga_choice_decode(s.fpga_choice), FPGA_STOCK);
        s.replay_len = 10;              /* any change, saved */
        settings_set(&s);
        CHECK_EQ(settings_save(), 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(fpga_choice_decode(s.fpga_choice), FPGA_STOCK);
        CHECK_EQ(s.replay_len, 10);
    }
    /* Stock chosen on the default and saved: Stock at the next start */
    {
        struct settings s;
        uint8_t saved;

        make_card();                    /* no SETTINGS.BIN, no SETTINGS.BAK */
        restart();
        settings_load();
        settings_get(&s);
        saved = s.fpga_choice;
        CHECK_EQ(fpga_choice_toggle(&saved), FPGA_STOCK);
        s.fpga_choice = saved;
        settings_set(&s);
        CHECK_EQ(settings_save(), 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.fpga_choice, 0);
        CHECK_EQ(fpga_choice_decode(s.fpga_choice), FPGA_STOCK);
    }
    /* a 352-byte file with something not 1 at 348: Stock */
    {
        uint8_t full[352];
        struct settings s;

        memset(full, 0, sizeof full);
        full[348] = 0xFF;
        put_file("SETTINGS.BIN", 3000, full, sizeof full, 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.fpga_choice, 0xFF);
        CHECK_EQ(fpga_choice_decode(s.fpga_choice), FPGA_STOCK);
    }
    /* Open705 (test) saved and read back */
    {
        struct settings s;

        restart();
        settings_load();
        settings_get(&s);
        s.fpga_choice = fpga_choice_encode(FPGA_OURS);
        settings_set(&s);
        CHECK_EQ(settings_save(), 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.fpga_choice, FPGA_CHOICE_OURS);
        CHECK_EQ(fpga_choice_decode(s.fpga_choice), FPGA_OURS);
    }
}

/* a change goes to the card SETTINGS_SAVE_DELAY_MS after the last one, once */
static void test_delayed_save(void)
{
    struct settings s;

    restart();
    settings_load();
    host_rtos_ticks = 1000;
    settings_poll();
    CHECK_EQ(from, -1);                 /* a start alone: no write */

    settings_get(&s);
    s.af = 40;
    s.rx_saved = 1;
    settings_set(&s);
    host_rtos_ticks = 1000 + SETTINGS_SAVE_DELAY_MS - 1;
    settings_poll();
    CHECK_EQ(from, -1);                 /* not yet */
    host_rtos_ticks++;
    settings_poll();
    CHECK_EQ(from, 0);
    CHECK_EQ(counts[0], 1);

    settings_set(&s);                   /* the same again: nothing to save */
    host_rtos_ticks += 2 * SETTINGS_SAVE_DELAY_MS;
    settings_poll();
    CHECK_EQ(counts[1], 0);

    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.af, 40);
    CHECK_EQ(s.rx_saved, 1);
}

/* SETBAK.BIN: saved when asked, loaded back over later changes, which the
 * running program then cannot undo; a stranger's file of that name left */
static void test_copy(void)
{
    struct settings s;
    uint32_t cluster, size;

    restart();
    CHECK_EQ(settings_copy_save(), E_NOCARD);   /* the card not read yet */
    CHECK_EQ(settings_copy_load(), E_NOCARD);
    settings_load();
    CHECK_EQ(settings_copy_load(), E_NOFILE);
    settings_get(&s);
    s.af = 11;
    settings_set(&s);
    CHECK_EQ(settings_copy_save(), 0);
    CHECK_EQ(fat_find_in(ic705_dir, SETTINGS_COPY, 0, &cluster, &size), 0);
    CHECK_EQ(size, HEADER + 972);        /* nothing of the jobs' block in use: test_job_block */

    s.af = 22;                          /* changed and saved after the copy */
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.af, 22);
    CHECK_EQ(s.starts, 2);
    CHECK_EQ(settings_held(), 0);

    CHECK_EQ(settings_copy_load(), 0);
    CHECK_EQ(settings_held(), 1);
    settings_get(&s);
    CHECK_EQ(s.af, 11);
    CHECK_EQ(s.starts, 2);              /* the card's count, not the copy's */
    s.af = 33;                          /* the running radio: not taken now */
    settings_set(&s);
    settings_get(&s);
    CHECK_EQ(s.af, 11);
    CHECK_EQ(settings_save(), 0);       /* switching off */
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.af, 11);                 /* the copy, at the next start */
    CHECK_EQ(s.starts, 3);

    /* SETBAK.BIN that is not a settings file: neither read nor written */
    memset(file, 'x', 100);
    CHECK_EQ(fat_write(ic705_dir, SETTINGS_COPY, file, 100, 0x5B87, 0), 0);
    CHECK_EQ(settings_copy_save(), E_UNUSABLE);
    CHECK_EQ(settings_copy_load(), E_UNUSABLE);
    CHECK_EQ(fat_find_in(ic705_dir, SETTINGS_COPY, 0, &cluster, &size), 0);
    CHECK_EQ(size, 100);
    CHECK_EQ(settings_held(), 0);
}

/* that error saving: the file is written, so it is a save like any
 * other (the newest file, its count), with a W line in the log; the
 * delayed save does not say "not saved"; the copy too */
static void test_not_freed(void)
{
    struct settings s;

    restart();
    settings_load();
    CHECK_EQ(settings_save(), 0);       /* SETTINGS.BIN 1 */
    CHECK_EQ(settings_save(), 0);       /* SETTINGS.BAK 2 */
    settings_get(&s);
    s.af = 55;
    settings_set(&s);
    CHECK(fail_freeing(ic705_dir, names[0]));
    host_text_clear();
    CHECK_EQ(settings_save(), 0);       /* SETTINGS.BIN 3, over 1 */
    CHECK(host_card_failed());
    CHECK(host_text_has("old space not freed; run a disk check"));
    CHECK_EQ(from, 0);
    CHECK_EQ(counts[0], 3);
    CHECK(host_same(info(), "settings: SETTINGS.BIN, saved 3 times, started 1 times\n"));
    CHECK_EQ(settings_save(), 0);       /* the next: over the older, BAK */
    CHECK_EQ(from, 1);
    CHECK_EQ(counts[1], 4);

    /* the delayed save (fat.c's dirty is settings.c's here, both included:
     * dir_slot first, then the change) */
    CHECK(fail_freeing(ic705_dir, names[0]));
    s.af = 66;
    settings_set(&s);
    host_text_clear();
    host_rtos_ticks += 2 * SETTINGS_SAVE_DELAY_MS;
    settings_poll();
    CHECK(host_card_failed());
    CHECK(!host_text_has("not saved"));
    CHECK_EQ(from, 0);
    CHECK_EQ(counts[0], 5);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.af, 66);
    CHECK_EQ(from, 0);
    CHECK_EQ(counts[0], 5);

    CHECK_EQ(settings_copy_save(), 0);  /* SETBAK.BIN, then over it */
    s.af = 77;
    settings_set(&s);
    CHECK(fail_freeing(ic705_dir, SETTINGS_COPY));
    CHECK_EQ(settings_copy_save(), 0);
    CHECK(host_card_failed());
    s.af = 1;
    settings_set(&s);
    CHECK_EQ(settings_copy_load(), 0);
    settings_get(&s);
    CHECK_EQ(s.af, 77);
    host_card_fail_after(0, 0);
}

/* Transmit as ShackBox's start has it from the settings, as main.c */
static int started_on(void)
{
    struct settings s;

    restart();
    settings_load();
    settings_get(&s);
    tx_guard_init();
    tx_enable_load(&s);
    tx_enable_remember(&s);
    return tx_guard_enabled();
}

/* SET > Function > Transmit remembered (Bruce, 2026-12-26): as left over a
 * power-off, OFF too; OFF with no file, with a damaged one (even when the
 * other of the two files, older, says ON), with a card that does not read,
 * and from a copy */
static int put_tx(struct settings *s, void *off)
{
    s->tx_enable = *(int *)off ? 0 : TXG_SAVED_ON;
    return 1;
}

static void test_transmit_left(void)
{
    struct settings s;
    uint8_t old[348], bad[400];

    make_card();
    CHECK_EQ(started_on(), 0);          /* a new install */
    settings_get(&s);
    tx_guard_operator();
    tx_enable_toggle(&s);               /* the menu row, once, by hand */
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    for (int k = 0; k < 4; k++) {       /* every start since, saved again or not */
        CHECK_EQ(started_on(), 1);
        if (k & 1)
            CHECK_EQ(settings_save(), 0);
    }
    settings_get(&s);
    tx_enable_toggle(&s);
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    CHECK_EQ(started_on(), 0);
    CHECK_EQ(started_on(), 0);

    /* one good file saying ON alone: OFF (until 2026-12-26's second review
       it was ON: test_transmit_files); the other there and not good,
       whichever it is: OFF */
    memset(old, 0, sizeof old);
    old[344] = TXG_SAVED_ON;
    memset(bad, 0xA7, sizeof bad);
    for (int other = 0; other < 2; other++) {
        const char *good = other ? "SETTINGS.BIN" : "SETTINGS.BAK", *broken = other ? "SETTINGS.BAK" : "SETTINGS.BIN";

        make_card();
        put_file(good, 40, old, 348, 1);
        CHECK_EQ(started_on(), 0);
        put_file(broken, 41, old, 348, 1);      /* both */
        CHECK_EQ(started_on(), 1);
        put_file(broken, 41, old, 348, 0);      /* a wrong CRC */
        CHECK_EQ(started_on(), 0);
        make_card();
        put_file(good, 40, old, 348, 1);
        put_file(broken, 0, "", 0, 0);          /* cut short */
        CHECK_EQ(started_on(), 0);
        make_card();
        put_file(good, 40, old, 348, 1);
        put_file(broken, 41, bad, 400, 0);
        CHECK_EQ(started_on(), 0);
        make_card();
        put_file(good, 40, old, 348, 0);        /* it alone, damaged */
        CHECK_EQ(started_on(), 0);
    }
    /* two good ones: ON only if both say so */
    old[344] = 0;
    make_card();
    put_file("SETTINGS.BIN", 51, old, 348, 1);
    old[344] = TXG_SAVED_ON;
    put_file("SETTINGS.BAK", 50, old, 348, 1);
    CHECK_EQ(started_on(), 0);
    put_file("SETTINGS.BAK", 52, old, 348, 1);
    CHECK_EQ(started_on(), 0);
    put_file("SETTINGS.BIN", 51, old, 348, 1);
    CHECK_EQ(started_on(), 1);
    /* a copy loaded (from another radio, from before): never ON by it */
    CHECK_EQ(settings_copy_save(), 0);
    CHECK_EQ(settings_copy_load(), 0);
    CHECK_EQ(started_on(), 0);
    /* files sent by put (settings_put): ON goes, the rest stays, good files
       still; a damaged one, another's, a short old one: left as they are */
    {
        uint8_t f[20 + 348], g[sizeof f];

        for (int i = 0; i < 348; i++)
            old[i] = (uint8_t)(i * 7);
        old[344] = TXG_SAVED_ON;
        make_card();
        put_file("SETTINGS.BAK", 59, old, 348, 1);
        put_file("SETTINGS.BIN", 60, old, 348, 1);
        memcpy(f, file, sizeof f);
        memcpy(g, f, sizeof f);
        CHECK_EQ(settings_put(g, sizeof g), 1);
        CHECK_EQ(g[20 + 344], 0);
        g[20 + 344] = TXG_SAVED_ON;
        CHECK(memcmp(f + 16, g + 16, 4) != 0);          /* only the byte and the CRC */
        memcpy(g + 16, f + 16, 4);
        CHECK(memcmp(f, g, sizeof f) == 0);
        CHECK_EQ(settings_put(g, sizeof g), 1);
        CHECK_EQ(settings_put(g, sizeof g), 0);         /* OFF already */
        put_file("SETTINGS.BIN", 61, g + 20, 348, 1);
        CHECK_EQ(started_on(), 0);
        settings_get(&s);
        CHECK_EQ(s.lcd_light, old[offsetof(struct settings, lcd_light)]);      /* the restore is one */
        memcpy(g, f, sizeof f);
        g[30] ^= 1;
        CHECK_EQ(settings_put(g, sizeof g), 0);
        CHECK_EQ(g[20 + 344], TXG_SAVED_ON);
        for (int n = 0; n < (int)sizeof f; n++) {       /* cut short: no such file */
            memcpy(g, f, sizeof f);
            CHECK_EQ(settings_put(g, (uint32_t)n), 0);
        }
    }
    /* Transmit's change to the card at the next poll, OFF or ON; another
       change after SETTINGS_SAVE_DELAY_MS as ever; a write refused is tried
       again, not for ever */
    make_card();
    CHECK_EQ(started_on(), 0);
    for (int k = 0; k < 6; k++) {
        settings_get(&s);
        tx_guard_operator();
        tx_enable_toggle(&s);
        settings_set(&s);
        settings_poll();                /* and the battery pulled */
        CHECK_EQ(started_on(), !(k & 1));
    }
    CHECK_EQ(started_on(), 0);
    for (int bad = 0; bad < 2; bad++) {     /* the card refuses the write: for a while, then for good */
        int n = 0;

        settings_get(&s);
        tx_guard_operator();
        tx_enable_toggle(&s);
        settings_set(&s);
        host_card_all_write_fail(1);
        settings_poll();
        CHECK_EQ(dirty, 1);
        if (!bad)
            host_card_all_write_fail(0);
        for (; dirty && n < 50; n++) {
            host_rtos_ticks += pdMS_TO_TICKS(SETTINGS_SAVE_DELAY_MS);
            settings_poll();
        }
        CHECK_EQ(n, bad ? TX_SAVE_TRIES - 1 : 1);
        host_card_all_write_fail(0);
        CHECK_EQ(started_on(), 1);      /* ON saved; then the OFF the card never took */
    }
    settings_get(&s);
    s.lcd_light ^= 1;
    settings_set(&s);
    settings_poll();
    CHECK_EQ(dirty, 1);                 /* not yet */
    CHECK_EQ(settings_save(), 0);
    /* no card, or none that reads: the defaults */
    restart();
    settings_get(&s);
    tx_guard_init();
    tx_enable_load(&s);
    tx_enable_remember(&s);
    CHECK_EQ(tx_guard_enabled(), 0);
    make_card();
}

/* the row touched, and the remote task's next turns */
static void tx_row(void)
{
    struct settings s;

    settings_get(&s);
    tx_guard_operator();
    tx_enable_toggle(&s);
    settings_set(&s);
    settings_poll();
}

/* the Transmit byte of \IC-705\@name; -1 none, or not a good file */
static int says(const char *name)
{
    static uint8_t f[2048] __attribute__((aligned(4)));
    uint32_t cluster, size;

    if (fat_find_in(ic705_dir, name, 0, &cluster, &size) || size > sizeof f || size <= HEADER + 344 ||
        fat_load(cluster, size, f, sizeof f) || crc32(f + HEADER, size - HEADER) != le(f + 16, 4))
        return -1;
    return f[HEADER + 344];
}

static const char *const both[2] = { "SETTINGS.BIN", "SETTINGS.BAK" };

/* the card as it is, then without either file, and with a file that says
 * OFF put over either (@count, a low one too): never ON by what is left.
 * @on: the start it gives untouched */
static void nothing_brings_it_back(int on)
{
    static uint8_t kept[sizeof image];
    static uint8_t off[348];

    memcpy(kept, image, sizeof image);
    for (int how = 0; how < 7; how++) {
        memcpy(image, kept, sizeof image);
        cache_valid = 0;
        if (how == 0)
            CHECK_EQ(started_on(), on);
        if (how == 1 || how == 2) {
            fat_delete(ic705_dir, both[how - 1]);
            CHECK_EQ(started_on(), 0);
        }
        if (how >= 3) {
            put_file(both[how & 1], how < 5 ? 1 : 1000000, off, sizeof off, 1);
            CHECK_EQ(started_on(), 0);
        }
    }
    memcpy(image, kept, sizeof image);
    cache_valid = 0;
}

/* The two files (the second review, 2026-12-26): the older one, written
 * before the operator turned Transmit OFF, must never bring it back ON,
 * whatever is deleted ("rm") or written ("put") on the card, and wherever
 * the power goes. */
static void test_transmit_files(void)
{
    static uint8_t before[sizeof image];
    struct settings s;

    /* ON by hand, OFF by hand: no file says ON; from either file's turn */
    for (int turn = 0; turn < 4; turn++) {
        make_card();
        CHECK_EQ(started_on(), 0);
        for (int k = 0; k < turn; k++)
            CHECK_EQ(settings_save(), 0);
        tx_row();
        nothing_brings_it_back(1);
        started_on();
        CHECK_EQ(settings_save(), 0);
        nothing_brings_it_back(1);
        started_on();
        tx_row();
        CHECK(says("SETTINGS.BIN") != TXG_SAVED_ON);
        CHECK(says("SETTINGS.BAK") != TXG_SAVED_ON);
        nothing_brings_it_back(0);
    }
    /* the power cut at each write of: 0 turning ON, 1 turning OFF, 2 and 3
       another setting's save with it ON and OFF */
    for (int what = 0; what < 4; what++) {
        long total = 0;
        int done = 0, ons = 0;

        make_card();
        started_on();
        CHECK_EQ(settings_save(), 0);
        CHECK_EQ(settings_save(), 0);
        if (what == 1 || what == 2)
            tx_row();
        memcpy(before, image, sizeof image);
        for (long k = 0; !done; k++) {
            int on;

            memcpy(image, before, sizeof image);
            cache_valid = 0;
            CHECK_EQ(started_on(), what == 1 || what == 2);
            host_card_cut_after(k);
            if (what < 2) {
                tx_row();
            } else {
                settings_get(&s);
                s.lcd_light ^= 1;
                settings_set(&s);
                settings_save();
            }
            total = host_card_writes();
            done = total <= k;
            host_card_cut_after(-1);
            cache_valid = 0;
            on = started_on();
            ons += on;
            if (what == 2)
                CHECK_EQ(on, 1);        /* left ON: stays, with no write of it */
            if (what == 3)
                CHECK_EQ(on, 0);
            if (done)
                CHECK_EQ(on, what == 0 || what == 2);
            nothing_brings_it_back(on);
        }
        printf("test_settings: a power cut at each of %ld writes of %s: ON after %d\n", total,
               what == 0 ? "Transmit turned ON" : what == 1 ? "Transmit turned OFF" :
               what == 2 ? "another change, Transmit ON" : "another change, Transmit OFF", ons);
    }
    /* no write more for the other settings: one file a save */
    for (int on = 0; on < 2; on++) {
        make_card();
        started_on();
        if (on)
            tx_row();
        for (int k = 0; k < 4; k++) {
            uint32_t was[2] = { counts[0], counts[1] };

            settings_get(&s);
            s.lcd_light ^= 1;
            settings_set(&s);
            CHECK_EQ(settings_save(), 0);
            CHECK_EQ((was[0] != counts[0]) + (was[1] != counts[1]), 1);
        }
        CHECK_EQ(started_on(), on);
    }
    /* the second file's write refused: OFF from the first on, the other
       tried again until no file says ON */
    make_card();
    started_on();
    tx_row();
    CHECK_EQ(started_on(), 1);
    settings_get(&s);
    tx_guard_operator();
    tx_enable_toggle(&s);
    settings_set(&s);
    {
        long one;

        memcpy(before, image, sizeof image);
        host_card_cut_after(-1);
        settings_poll();
        one = host_card_writes() / 2;
        memcpy(image, before, sizeof image);
        cache_valid = 0;
        started_on();
        tx_guard_operator();
        settings_get(&s);
        tx_enable_toggle(&s);
        settings_set(&s);
        host_card_cut_after(one);
        settings_poll();
        host_card_cut_after(-1);
        CHECK_EQ(says("SETTINGS.BIN") == TXG_SAVED_ON || says("SETTINGS.BAK") == TXG_SAVED_ON, 1);
        CHECK_EQ(dirty, 1);
        host_rtos_ticks += pdMS_TO_TICKS(SETTINGS_SAVE_DELAY_MS);
        settings_poll();
        CHECK(says("SETTINGS.BIN") != TXG_SAVED_ON && says("SETTINGS.BAK") != TXG_SAVED_ON);
        CHECK_EQ(dirty, 0);
    }
    /* settings_update (another task's one field) saves it at once too */
    for (int k = 0; k < 2; k++) {
        settings_update(put_tx, &k);
        CHECK_EQ(dirty, 1);
        settings_poll();
        CHECK_EQ(dirty, 0);
        CHECK_EQ(started_on(), !k);
    }
    make_card();
}

static void test_batt_power(void);

/* SET > Function > Transmit and Max TX Power (bytes 344, 345): every
 * file saved before them, of every size a layout has had (316, 320 and
 * 344 the layouts before rx_soft, fil_preset and Transmit), even with 0xFF
 * in every byte it holds, reads Transmit OFF and the default Max TX Power
 * (TX_GUARD_MAX_POWER_DEFAULT, 100 %); so does no file at all (a reset) */
static void test_transmit_off(void)
{
    static const int sizes[] = { 0, 4, 116, 272, 276, 280, 308, 312, 316, 320, 344 };
    struct settings s;
    uint8_t old[348];

    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        for (int fill = 0; fill < 2; fill++) {
            memset(old, fill ? 0xFF : 0, sizeof old);
            put_file("SETTINGS.BIN", 200 + 2 * i + fill, old, sizes[i], 1);
            put_file("SETTINGS.BAK", 0, "", 0, 0);
            restart();
            settings_load();
            settings_get(&s);
            CHECK_EQ(s.tx_enable, 0);
            CHECK_EQ(s.tx_max_pct, 0);
            tx_guard_init();
            tx_guard_set_enabled(1);        /* whatever was on before */
            tx_guard_set_max_power(1);      /* not the default: the load must set it */
            tx_enable_load(&s);
            if (tx_guard_enabled() || tx_guard_max_power() != TX_GUARD_MAX_POWER_DEFAULT)
                printf("  a %d-byte file read Transmit %d, %d%%\n", sizes[i], tx_guard_enabled(), tx_guard_max_power());
            CHECK_EQ(tx_guard_enabled(), 0);
            CHECK_EQ(tx_guard_max_power(), TX_GUARD_MAX_POWER_DEFAULT);
        }
    }
    /* a reset: no settings files, the defaults */
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    tx_guard_set_enabled(1);
    tx_guard_set_max_power(1);
    tx_enable_load(&s);
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(tx_guard_max_power(), TX_GUARD_MAX_POWER_DEFAULT);
    /* ON and 25 % saved by an older build (its byte 1) and read back: the
     * cap is kept, Transmit starts OFF, after tx_enable_remember too (that 1
     * was written while the switch started OFF); then a damaged byte: OFF,
     * the default */
    s.tx_enable = 1;
    s.tx_max_pct = 25;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.tx_enable, 1);
    tx_guard_set_enabled(1);
    tx_enable_load(&s);
    CHECK_EQ(tx_guard_enabled(), 0);
    tx_enable_remember(&s);
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(tx_guard_max_power(), 25);
    memset(old, 0, sizeof old);
    old[344] = 2;
    old[345] = 101;
    put_file("SETTINGS.BIN", 900, old, 348, 1);
    restart();
    settings_load();
    settings_get(&s);
    tx_guard_set_max_power(1);
    tx_enable_load(&s);
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(tx_guard_max_power(), TX_GUARD_MAX_POWER_DEFAULT);
    test_transmit_left();
    test_transmit_files();
    test_batt_power();
    put_version = 1;
    /* v0.6.0-beta.0's file (864 bytes): its 0 meant 1 %, and stays 1 %, as
     * a start's file and as a copy; what its owner chose is kept; a later
     * file's 0 (972 bytes, beta.2 and 3) is the default */
    put_version = 3;
    for (int k = 0; k < 6; k++) {
        static const int size[6] = { 864, 864, 864, 972, 864, 972 };
        static const uint8_t pct[6] = { 0, 1, 25, 0, 0, 0 }, want[6] = { 1, 1, 25, 0, 1, 0 };
        static uint8_t f[972];

        memset(f, 0, sizeof f);
        f[345] = pct[k];
        make_card();
        restart();
        if (k < 4) {
            put_file("SETTINGS.BIN", 7, f, size[k], 3);
            settings_load();
        } else {
            settings_load();
            put_file("SETBAK.BIN", 7, f, size[k], 3);
            CHECK_EQ(settings_copy_load(), 0);
        }
        settings_get(&s);
        CHECK_EQ(s.tx_max_pct, want[k]);
        tx_guard_set_enabled(1);
        tx_enable_load(&s);
        CHECK_EQ(tx_guard_enabled(), 0);
        CHECK_EQ(tx_guard_max_power(), want[k] ? want[k] : TX_GUARD_MAX_POWER_DEFAULT);
    }
    put_version = 1;
    /* the default itself: 100 % (Bruce, 2026-12-24: full power for the
     * v0.6.0 release; 1 % before) */
    CHECK_EQ(TX_GUARD_MAX_POWER_DEFAULT, 100);
}

/* SET > Others > Reset (settings_reset): every setting back to its
 * fresh-install default, Transmit OFF whatever it was, the start count
 * kept, and the defaults saved so they survive a restart. */
static void test_reset(void)
{
    struct settings s;
    uint32_t starts;

    make_card();
    restart();
    settings_load();
    settings_get(&s);
    starts = s.starts;
    /* set a spread of non-default values, Transmit ON, and save */
    s.tx_enable = TXG_SAVED_ON;
    s.tx_max_pct = 50;
    s.apo_min = 30;
    s.bt_af = 0x11;
    s.dial_fast_off = 1;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    settings_get(&s);
    CHECK_EQ(s.tx_enable, TXG_SAVED_ON);        /* it took */

    settings_reset();
    settings_get(&s);
    CHECK_EQ(s.tx_enable, 0);                    /* never left ON by a reset */
    CHECK_EQ(s.tx_max_pct, 0);
    CHECK_EQ(s.apo_min, 0);
    CHECK_EQ(s.bt_af, 0x33);                     /* the one non-zero default */
    CHECK_EQ(s.fpga_choice, FPGA_CHOICE_DEFAULT);
    CHECK_EQ(s.dial_fast_off, 0);
    CHECK_EQ(s.cp_ch, 0);
    CHECK_EQ(s.starts, starts);                  /* the start count is not a setting */
    CHECK(!settings_held());                     /* the running radio may change settings again */

    /* saved, and the defaults come back after a restart */
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.tx_enable, 0);
    CHECK_EQ(s.tx_max_pct, 0);
    CHECK_EQ(s.apo_min, 0);
    CHECK_EQ(s.bt_af, 0x33);
}

/* Max TX Power (Batt), byte 922: free and 0 in every file before it; those
 * shorter, of any size and fill, and a reset read the default, 5 W; a
 * damaged byte too; what was saved comes back from either file, and the DC
 * one's byte is not touched */
static void test_batt_power(void)
{
    static const int sizes[] = { 0, 344, 864, 896, 912, 920, 921, 922 };
    static uint8_t f[sizeof(struct settings)];
    struct settings s;

    put_version = 3;                    /* the layout that has the byte */
    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++)
        for (int fill = 0; fill < 2; fill++) {
            memset(f, fill ? 0xFF : 0, sizeof f);
            make_card();
            put_file("SETTINGS.BIN", 7, f, sizes[i], 3);
            restart();
            settings_load();
            settings_get(&s);
            CHECK_EQ(s.tx_max_batt_pct, 0);
            tx_guard_set_max_power_batt(3);
            tx_enable_load(&s);
            CHECK_EQ(tx_guard_max_power_batt(), 50);
        }
    for (int b = 0; b < 256; b++) {     /* every byte, in the start's file and in the copy */
        int want = b >= 1 && b <= 50 ? b : 50;

        memset(f, 0, sizeof f);
        f[922] = (uint8_t)b;
        f[921] = (uint8_t)~b;           /* the neighbours' bytes are never read as this one */
        f[923] = (uint8_t)(b + 7);
        f[345] = 25;
        make_card();
        put_file(b & 1 ? "SETTINGS.BIN" : "SETTINGS.BAK", 9, f, sizeof f, 3);
        restart();
        settings_load();
        settings_get(&s);
        tx_enable_load(&s);
        CHECK_EQ(tx_guard_max_power_batt(), want);
        CHECK_EQ(tx_guard_max_power(), 25);
        CHECK_EQ(tx_guard_tot_of(b), b >= 1 && b <= 30 ? b : 3);
    }
    for (int at = 921; at <= 923; at += 2)          /* 921 is LOG SEND's tag, 923 the Root certificates row's: no
                                                       value of either is a power, whether 922 is not set or set */
        for (int b = 0; b < 256; b++)
            for (int set = 0; set <= 5; set += 5) {
                memset(f, 0, sizeof f);
                f[at] = (uint8_t)b;
                f[922] = (uint8_t)set;
                make_card();
                put_file(b & 2 ? "SETTINGS.BIN" : "SETTINGS.BAK", 9, f, sizeof f, 3);
                restart();
                settings_load();
                settings_get(&s);
                CHECK_EQ(s.logsend_set, at == 921 ? b : 0);
                CHECK_EQ(s.wifi_roots, at == 923 ? b : 0);
                CHECK_EQ(s.tx_max_batt_pct, set);
                tx_enable_load(&s);
                CHECK_EQ(tx_guard_max_power_batt(), set ? 5 : 50);
                CHECK_EQ(tx_guard_max_power(), 100);
            }
    CHECK_EQ(tx_guard_max_power_batt_of(0x5a), 50);     /* and in 922 itself it is none */
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    tx_enable_load(&s);
    CHECK_EQ(tx_guard_max_power_batt(), 50);
    tx_enable_next_batt(&s);            /* chosen, saved, read back */
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    tx_enable_next_batt(&s);
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.tx_max_batt_pct, 2);
    CHECK_EQ(s.tx_max_pct, 0);
    tx_enable_load(&s);
    CHECK_EQ(tx_guard_max_power_batt(), 2);
    CHECK_EQ(tx_guard_max_power(), 100);
    make_card();
}

/* the chip's watchdog (byte 349): every file saved before it, of every
 * size a layout has had, even with 0xFF in every byte it holds, reads it
 * off; so does no file at all. Byte 313 (tx_region; sd-log's first place
 * for it) set does not turn it on. Byte 349 set to 1 does, and ON is saved
 * and read back; any other value there (a damaged byte) leaves it off. */
static void test_hw_wdt_off(void)
{
    static const int sizes[] = { 0, 4, 116, 272, 276, 280, 308, 312, 316, 320, 344, 348 };
    struct settings s;
    uint8_t old[352];

    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        for (int fill = 0; fill < 2; fill++) {
            memset(old, fill ? 0xFF : 0, sizeof old);
            put_file("SETTINGS.BIN", 300 + 2 * i + fill, old, sizes[i], 1);
            put_file("SETTINGS.BAK", 0, "", 0, 0);
            restart();
            settings_load();
            settings_get(&s);
            if (s.hw_wdt)
                printf("  a %d-byte file read the chip's watchdog %d\n", sizes[i], s.hw_wdt);
            CHECK_EQ(s.hw_wdt, 0);
        }
    }
    /* a 316-byte file with byte 313 set: the band plan, not the watchdog */
    memset(old, 0, sizeof old);
    old[313] = 1;
    put_file("SETTINGS.BIN", 400, old, 316, 1);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.tx_region, 1);
    CHECK_EQ(s.hw_wdt, 0);
    /* byte 349 set in a 352-byte file: on, and nothing round it */
    memset(old, 0, sizeof old);
    old[349] = 1;
    put_file("SETTINGS.BIN", 401, old, 352, 1);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.hw_wdt, 1);
    CHECK_EQ(s.tx_region, 0);
    CHECK_EQ(s.fpga_choice | s.replay_len | s.pad351, 0);
    CHECK_EQ(s.tx_enable | s.tx_max_pct, 0);
    CHECK_EQ(settings_hw_wdt_on(&s), 1);
    /* byte 349 neither 0 nor 1 (a damaged byte): off, like Transmit */
    {
        static const uint8_t damaged[] = { 0x02, 0x80, 0xFF };

        for (int i = 0; i < (int)sizeof damaged; i++) {
            memset(old, 0, sizeof old);
            old[349] = damaged[i];
            put_file("SETTINGS.BIN", 402 + i, old, 352, 1);
            put_file("SETTINGS.BAK", 0, "", 0, 0);
            restart();
            settings_load();
            settings_get(&s);
            if (settings_hw_wdt_on(&s))
                printf("  byte 349 = 0x%02X turned the chip's watchdog on\n", damaged[i]);
            CHECK_EQ(settings_hw_wdt_on(&s), 0);
        }
    }
    /* a reset: no settings files, off; then ON saved and read back */
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.hw_wdt, 0);
    s.hw_wdt = 1;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.hw_wdt, 1);
    CHECK_EQ(settings_hw_wdt_on(&s), 1);
}

/* Instant Replay (byte 350, was named padding saved as 0): every older
 * file reads it 0, OFF, even one full of 0xFF up to 350 bytes; 30 saved
 * and read back; nothing round it moved */
static void test_replay_len(void)
{
    static const int sizes[] = { 0, 4, 116, 316, 344, 348, 350 };
    struct settings s;
    uint8_t old[352];

    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        memset(old, 0xFF, sizeof old);
        put_file("SETTINGS.BIN", 500 + i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.replay_len, 0);
    }
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.replay_len, 0);
    s.replay_len = 30;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.replay_len, 30);
    CHECK_EQ(s.hw_wdt | s.pad351, 0);
    CHECK_EQ(s.fpga_choice, FPGA_CHOICE_OURS); /* the default, Open705's FPGA */
}

/* SCAN > SCANNER's groups and lockouts (bytes 352..381, after the 352 of
 * every file before them): an older file, even one full of 0xFF, reads
 * them 0, nothing saved (the scanner as its file says); saved and read
 * back; nothing round them moved */
static void test_scanner_saved(void)
{
    static const int sizes[] = { 0, 116, 316, 344, 348, 350, 352 };
    struct settings s;
    uint8_t old[352];

    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        memset(old, 0xFF, sizeof old);
        put_file("SETTINGS.BIN", 600 + i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.scan_lock_sig | s.scan_group_sig | s.scan_groups_off, 0);
        for (int k = 0; k < (int)sizeof s.scan_lock; k++)
            CHECK_EQ(s.scan_lock[k], 0);
        CHECK_EQ(s.emg_key | s.pad383, 0);
        if (sizes[i] == 352)
            CHECK_EQ(s.replay_len, 0xFF);   /* the file's own, read */
    }
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    s.scan_lock_sig = 0xBEEF;
    s.scan_group_sig = 0x1234;
    s.scan_groups_off = 0x05;
    s.scan_lock[0] = 0x02;
    s.scan_lock[24] = 0x80;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.scan_lock_sig, 0xBEEF);
    CHECK_EQ(s.scan_group_sig, 0x1234);
    CHECK_EQ(s.scan_groups_off, 0x05);
    CHECK_EQ(s.scan_lock[0], 0x02);
    CHECK_EQ(s.scan_lock[24], 0x80);
    CHECK_EQ(s.scan_lock[1] | s.scan_lock[23], 0);
    CHECK_EQ(s.replay_len | s.hw_wdt | s.pad351, 0);
    CHECK_EQ(s.fpga_choice, FPGA_CHOICE_OURS); /* the default, Open705's FPGA */
    CHECK_EQ(s.emg_key | s.pad383, 0);
}

/* SET > Function > Emergency Key (byte 382, named padding before): every
 * older file, even one full of 0xFF up to byte 381, reads it 0, OFF; saved
 * and read back; nothing round it moved */
static void test_emg_key(void)
{
    static const int sizes[] = { 0, 116, 316, 344, 352, 382 };
    struct settings s;
    uint8_t old[382];

    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        memset(old, 0xFF, sizeof old);
        put_file("SETTINGS.BIN", 700 + i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.emg_key, 0);
        CHECK_EQ(s.pad383, 0);
        if (sizes[i] == 382)
            CHECK_EQ(s.scan_lock[24], 0xFF);    /* the file's own, read */
    }
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.emg_key, 0);             /* no file: OFF */
    s.emg_key = 2;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.emg_key, 2);
    CHECK_EQ(s.pad383, 0);
    CHECK_EQ(s.scan_lock[24] | s.scan_groups_off | s.replay_len, 0);
}

/* SET > Function > CI-V USB and CI-V Address (bytes 384, 385, after the 384
 * of every file before them): an older file, even one full of 0xFF, reads
 * them 0: OFF, and the address A4 (civ.h civ_addr_of); saved and read
 * back; nothing round them moved */
static void test_civ_usb(void)
{
    static const int sizes[] = { 0, 116, 344, 352, 382, 384 };
    struct settings s;
    uint8_t old[384];

    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        memset(old, 0xFF, sizeof old);
        put_file("SETTINGS.BIN", 700 + i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.civ_usb | s.civ_addr | s.usb_audio | s.theme, 0);
        if (sizes[i] == 384)
            CHECK_EQ(s.pad383, 0xFF);       /* the file's own, read */
    }
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.civ_usb | s.civ_addr, 0);
    s.civ_usb = 1;
    s.civ_addr = 0x94;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.civ_usb, 1);
    CHECK_EQ(s.civ_addr, 0x94);
    CHECK_EQ(s.emg_key | s.pad383 | s.usb_audio | s.theme, 0);
    CHECK_EQ(s.scan_lock[24] | s.replay_len | s.tx_enable | s.tx_max_pct, 0);
}

/* SET > Function > USB Audio (byte 386, after the 386 of every file before
 * it): an older file, even one full of 0xFF, reads it 0: OFF; saved and
 * read back; nothing round it moved */
static void test_usb_audio(void)
{
    static const int sizes[] = { 0, 116, 344, 384, 386 };
    struct settings s;
    uint8_t old[386];

    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        memset(old, 0xFF, sizeof old);
        put_file("SETTINGS.BIN", 720 + i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.usb_audio | s.theme, 0);
        if (sizes[i] == 386)
            CHECK_EQ(s.civ_addr, 0xFF);     /* the file's own, read */
    }
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.usb_audio, 0);
    s.usb_audio = 1;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.usb_audio, 1);
    CHECK_EQ(s.theme, 0);
    CHECK_EQ(s.civ_usb | s.civ_addr | s.replay_len | s.tx_enable | s.tx_max_pct, 0);
}

/* SET > Display > Theme (byte 387, padding before it) and the card
 * theme's name (388..395): every older file, even one full of 0xFF, reads
 * Classic and no name; one of the USB-audio version (388 bytes, its
 * padding at 387 saved as 0) too; saved and read back; nothing round them
 * moved */
static void test_theme(void)
{
    static const int sizes[] = { 0, 116, 344, 384, 386, 387 };
    struct settings s;
    uint8_t old[388];

    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        memset(old, 0xFF, sizeof old);
        put_file("SETTINGS.BIN", 800 + i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.theme, 0);
        for (int k = 0; k < 8; k++)
            CHECK_EQ(s.theme_card[k], 0);
    }
    memset(old, 0xFF, sizeof old);      /* a 388-byte file of the USB-audio version: its padding 0 */
    old[387] = 0;
    put_file("SETTINGS.BIN", 900, old, 388, 1);
    put_file("SETTINGS.BAK", 0, "", 0, 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.theme, 0);
    CHECK_EQ(s.usb_audio, 0xFF);        /* the file's own, read */
    CHECK_EQ(s.theme_card[0] | s.theme_card[7], 0);
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    s.theme = 4;
    memcpy(s.theme_card, "MYTHEME", 7);
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.theme, 4);
    CHECK(!memcmp(s.theme_card, "MYTHEME\0", 8));
    CHECK_EQ(s.usb_audio | s.civ_usb | s.civ_addr, 0);
}

/* SET > Function > GPS Logger, Interval, Format (bytes 396..398, after the
 * 396 of every file before them, the theme's the last): an older file, even
 * one full of 0xFF, reads them 0: OFF, Auto, GPX; saved and read back;
 * nothing round them moved */
static void test_track(void)
{
    static const int sizes[] = { 0, 344, 386, 388, 396 };
    struct settings s;
    uint8_t old[396];

    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        memset(old, 0xFF, sizeof old);
        put_file("SETTINGS.BIN", 940 + i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.track_on | s.track_iv | s.track_fmt | s.web_ptt, 0);
        if (sizes[i] >= 388)
            CHECK_EQ(s.usb_audio, 0xFF);    /* the file's own, read */
        if (sizes[i] == 396)
            CHECK_EQ((uint8_t)s.theme_card[7], 0xFF);   /* the file's own, read */
    }
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.track_on | s.track_iv | s.track_fmt, 0);
    s.track_on = 1;
    s.track_iv = 3;
    s.track_fmt = 1;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.track_on, 1);
    CHECK_EQ(s.track_iv, 3);
    CHECK_EQ(s.track_fmt, 1);
    CHECK_EQ(s.web_ptt | s.theme | s.theme_card[7], 0);
    CHECK_EQ(s.usb_audio | s.civ_usb | s.replay_len | s.tx_enable | s.tx_max_pct, 0);
}

/* SET > Function > Web PTT (byte 399, where the GPS Logger's version had
 * its padding): every older file, even one full of 0xFF, reads it 0: OFF;
 * so does one of the GPS Logger's version (400 bytes, its padding at 399
 * saved as 0), and a reset; saved
 * and read back; nothing round it moved */
static void test_web_ptt(void)
{
    static const int sizes[] = { 0, 116, 344, 386, 388, 396, 399 };
    struct settings s;
    uint8_t old[400];

    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        memset(old, 0xFF, sizeof old);
        put_file("SETTINGS.BIN", 1000 + i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.web_ptt, 0);
        if (sizes[i] == 399)
            CHECK_EQ(s.track_fmt, 0xFF);    /* the file's own, read */
    }
    memset(old, 0xFF, sizeof old);      /* a 400-byte file of the GPS Logger's version: its padding 0 */
    old[399] = 0;
    put_file("SETTINGS.BIN", 1100, old, 400, 1);
    put_file("SETTINGS.BAK", 0, "", 0, 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.web_ptt, 0);
    CHECK_EQ(s.track_on, 0xFF);         /* the file's own, read */
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.web_ptt, 0);
    s.web_ptt = 1;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.web_ptt, 1);
    CHECK_EQ(s.track_on | s.track_iv | s.track_fmt | s.theme | s.theme_card[7], 0);
    CHECK_EQ(s.usb_audio | s.civ_usb | s.tx_enable | s.tx_max_pct, 0);
}

/* SET > Function "Needed marks" 901 and "Needed sound" 902 (needed.h):
 * exactly 0x5A (NEEDED_SAVED_ON) ON, anything else OFF. Both OFF for every
 * older file (the byte absent) and a reset; saved and read back. */
static void test_needed_bytes(void)
{
    static const int sizes[] = { 0, 344, 728, 860, 900, 901 };
    struct settings s;
    uint8_t old[904];

    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        memset(old, 0xFF, sizeof old);          /* bytes 901/902 not in such a file: read 0 */
        put_file("SETTINGS.BIN", 1200 + i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.needed_marks, 0);
        CHECK_EQ(s.needed_sound, 0);
    }
    make_card();                                /* a reset: both OFF */
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.needed_marks, 0);
    CHECK_EQ(s.needed_sound, 0);
    s.needed_marks = 0x5A;                       /* NEEDED_SAVED_ON */
    s.needed_sound = 0x5A;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.needed_marks, 0x5A);
    CHECK_EQ(s.needed_sound, 0x5A);
}

/* SET > Function's Call Alert (byte 932, app/call_alert.h): every older file
 * and a reset read ON; the three choices saved and read back; only its own
 * two values are not ON, whatever a damaged file has there; its neighbours
 * and Transmit untouched */
/* the antenna tuner's two (930, 931): OFF and 2 W for a file that ends before
 * them, one with 0 there, a reset and any value but their own; kept over a
 * restart; and neither is ever read as Transmit or as a power limit */
static void test_tuner_bytes(void)
{
    static const int sizes[] = { 0, 344, 864, 928, 930, 972 };
    static uint8_t f[sizeof(struct settings)];
    struct settings s;

    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        memset(f, sizes[i] <= 930 ? 0xFF : 0, sizeof f);
        put_version = 3;
        make_card();
        put_file("SETTINGS.BIN", 3400 + i, f, sizes[i], 3);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(tuner_type_of(s.tuner_type), TUNER_OFF);
        CHECK_EQ(tuner_watts_of(s.tuner_power), 2);
    }
    for (int b = 0; b < 256; b++) {     /* every value, in the start's file */
        memset(f, 0, sizeof f);
        f[930] = (uint8_t)b;
        f[931] = (uint8_t)b;
        make_card();
        put_file(b & 1 ? "SETTINGS.BIN" : "SETTINGS.BAK", 9, f, sizeof f, 3);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(tuner_type_of(s.tuner_type), b >= 0xC5 && b <= 0xC9 ? b - 0xC5 + TUNER_ATU10 : TUNER_OFF);
        CHECK_EQ(tuner_watts_of(s.tuner_power), b >= 0xE1 && b <= 0xE3 ? b - 0xE0 : 2);
        tx_enable_load(&s);
        CHECK_EQ(tx_guard_enabled(), 0);
        CHECK_EQ(tx_guard_max_power(), TX_GUARD_MAX_POWER_DEFAULT);
        CHECK_EQ(tx_guard_max_power_batt(), 50);
        CHECK_EQ(s.call_alert, 0);
        CHECK_EQ(s.cp_ch, 0);
    }
    s.tuner_type = (uint8_t)tuner_type_saved(TUNER_ATU10);
    s.tuner_power = (uint8_t)tuner_watts_saved(3);
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(tuner_type_of(s.tuner_type), TUNER_ATU10);
    CHECK_EQ(tuner_watts_of(s.tuner_power), 3);
    CHECK_EQ(settings_reset(), 0);
    settings_get(&s);
    CHECK_EQ(s.tuner_type, 0);
    CHECK_EQ(s.tuner_power, 0);
}

/* SET > Function's Picture Alert (byte 1001, app/pic_alert_ui.h): ON in
 * every older file; each value kept, the battery pack beside it untouched */
static void test_pic_alert_byte(void)
{
    static const uint8_t saved[] = { CA_SAVED_OFF, CA_SAVED_QUIET, 0, 0xFF };
    static const int read_as[] = { CA_SET_OFF, CA_SET_QUIET, CA_SET_ON, CA_SET_ON };
    struct settings s;

    CHECK_EQ((int)offsetof(struct settings, pic_alert), 1001);
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.pic_alert, 0);
    for (unsigned i = 0; i < sizeof saved; i++) {
        s.pic_alert = saved[i];
        s.batt_pack = 1;
        settings_set(&s);
        CHECK_EQ(settings_save(), 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.pic_alert, saved[i]);
        CHECK_EQ(ca_set_of(s.pic_alert), read_as[i]);
        CHECK_EQ(s.batt_pack, 1);
        CHECK(s.tx_enable != 0xA7);
    }
}

static void test_call_alert_byte(void)
{
    static const int sizes[] = { 0, 344, 728, 860, 930, 932, 933, 972 };
    static const uint8_t saved[] = { CA_SAVED_OFF, CA_SAVED_QUIET, 0, 1, 0xFF, 0x5A };
    static const int read_as[] = { CA_SET_OFF, CA_SET_QUIET, CA_SET_ON, CA_SET_ON, CA_SET_ON, CA_SET_ON };
    static uint8_t old[sizeof(struct settings)];
    struct settings s;

    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        memset(old, sizes[i] <= 932 ? 0xFF : 0, sizeof old);    /* a file that ends before it; one with 0 there */
        put_version = 3;
        put_file("SETTINGS.BIN", 3300 + i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(ca_set_of(s.call_alert), CA_SET_ON);
    }
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.call_alert, 0);
    for (unsigned i = 0; i < sizeof saved; i++) {
        int lang = s.lang_card, tx = s.tx_enable;

        s.call_alert = saved[i];
        settings_set(&s);
        CHECK_EQ(settings_save(), 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.call_alert, saved[i]);
        CHECK_EQ(ca_set_of(s.call_alert), read_as[i]);
        CHECK_EQ(s.lang_card, lang);
        CHECK_EQ(s.tx_enable, tx);
    }
}

/* MENU > FIELD > FIELD DAY's node and its last entry number (bytes
 * 400..407, past every older file): every older file, even one full of
 * 0xFF, reads them 0 (no node, nothing to number on from); so does a
 * reset; saved and read back; nothing round them moved */
static void test_fd_last(void)
{
    static const int sizes[] = { 0, 344, 396, 399, 400 };
    struct settings s;
    uint8_t old[400];

    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        memset(old, 0xFF, sizeof old);
        put_file("SETTINGS.BIN", 1200 + i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.fd_node, 0);
        CHECK_EQ(s.fd_last, 0u);
        if (sizes[i] == 400)
            CHECK_EQ(s.web_ptt, 0xFF);      /* the file's own, read */
    }
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.fd_node | s.pad401[0] | s.pad401[1] | s.pad401[2], 0);
    CHECK_EQ(s.fd_last, 0u);
    s.fd_node = 3;
    s.fd_last = 70000;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.fd_node, 3);
    CHECK_EQ(s.fd_last, 70000u);
    CHECK_EQ(s.web_ptt | s.track_on | s.theme | s.tx_enable | s.tx_max_pct, 0);
}

/* FUNCTION > COMP (byte 408, upstream's COMP switch, past Field Day's):
 * every older file, even one full of 0xFF, reads it 0: OFF; so does a
 * reset; saved and read back; nothing round it moved */
static void test_comp_on(void)
{
    static const int sizes[] = { 0, 116, 344, 399, 400, 404, 408 };
    struct settings s;
    uint8_t old[408];

    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        memset(old, 0xFF, sizeof old);
        put_file("SETTINGS.BIN", 1300 + i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.comp_on, 0);
        if (sizes[i] == 408) {
            CHECK_EQ(s.web_ptt, 0xFF);      /* the file's own, read */
            CHECK_EQ(s.fd_node, 0xFF);
            CHECK_EQ(s.fd_last, 0xFFFFFFFFu);
        }
    }
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.comp_on, 0);
    s.comp_on = 1;
    s.comp = 7;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.comp_on, 1);
    CHECK_EQ(s.comp, 7);
    CHECK_EQ(s.web_ptt | s.pad409[0] | s.pad409[1] | s.pad409[2], 0);
    CHECK_EQ(s.fd_node, 0);
    CHECK_EQ(s.fd_last, 0u);
    CHECK_EQ(s.tx_enable | s.tx_max_pct, 0);
}

/* Upstream's keyer and battery bytes (412..421): every older file (412
 * bytes or shorter, whatever it holds) reads them 0 (the keyer's defaults,
 * the battery as a percentage) and still loads; Transmit stays OFF and
 * Max TX Power the default (100 %), whatever the old file held at 344..345
 * but a percentage 1..100 (here 2, kept); the bytes
 * saved and read back. */
static void test_keyer_bytes(void)
{
    static const int sizes[] = { 0, 116, 344, 345, 408, 412 };
    struct settings s;
    uint8_t old[412];

    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        for (int fill = 0; fill < 3; fill++) {
            memset(old, fill == 0 ? 0 : fill == 1 ? 0xFF : 0x02, sizeof old);
            put_file("SETTINGS.BIN", 1400 + 3 * i + fill, old, sizes[i], 1);
            put_file("SETTINGS.BAK", 0, "", 0, 0);
            restart();
            settings_load();
            settings_get(&s);
            CHECK_EQ(s.keyer_saved | s.key_type | s.key_reverse | s.key_iambic_a | s.key_ratio, 0);
            CHECK_EQ(s.key_rise | s.key_side | s.key_bkin | s.key_delay | s.batt_bars, 0);
            CHECK_EQ(s.pad422[0] | s.pad422[1], 0);
            if (sizes[i] == 412)
                CHECK_EQ(s.comp_on, fill == 0 ? 0 : fill == 1 ? 0xFF : 0x02);    /* the file's own, read */
            tx_guard_init();
            tx_guard_set_enabled(1);    /* whatever was on before */
            tx_guard_set_max_power(50);     /* not the default, not 2: the load must set it */
            tx_enable_load(&s);
            CHECK_EQ(tx_guard_enabled(), 0);    /* 0x00, 0xFF, 0x02 at 344: OFF */
            CHECK_EQ(tx_guard_max_power(), sizes[i] > 345 && fill == 2 ? 2 : TX_GUARD_MAX_POWER_DEFAULT);
        }
    }
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    s.keyer_saved = 1;
    s.key_type = 2;
    s.key_ratio = 33;
    s.key_bkin = 1;
    s.key_delay = 75;
    s.batt_bars = 1;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.keyer_saved, 1);
    CHECK_EQ(s.key_type, 2);
    CHECK_EQ(s.key_ratio, 33);
    CHECK_EQ(s.key_bkin, 1);
    CHECK_EQ(s.key_delay, 75);
    CHECK_EQ(s.batt_bars, 1);
    CHECK_EQ(s.tx_enable | s.tx_max_pct, 0);    /* none of ours touched */
    CHECK_EQ(s.comp_on, 0);
}

/* SET > DV Modes' transmit settings (bytes 424..463, modes/dv_tx.h;
 * 412..451 on branch tx-dv):
 * every older file, even one full of 0xFF, reads them all 0, "not
 * saved" (the values upstream always sent); so does a reset; saved and
 * read back; nothing before them moved */
static int dvtx_zero(const struct settings *s)
{
    const uint8_t *p = (const uint8_t *)s;
    int z = 1;

    for (int i = (int)offsetof(struct settings, dvtx_dmr_tg); i < (int)offsetof(struct settings, hsx_net); i++)
        z &= p[i] == 0;
    return z;
}

static void test_dvtx(void)
{
    static const int sizes[] = { 0, 116, 344, 408, 409, 412, 424 };
    struct settings s;
    uint8_t old[424];

    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        memset(old, 0xFF, sizeof old);
        put_file("SETTINGS.BIN", 1450 + i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(dvtx_zero(&s), 1);
        if (sizes[i] >= 412)
            CHECK_EQ(s.comp_on, 0xFF);      /* the file's own, read */
        if (sizes[i] == 424)
            CHECK_EQ(s.batt_bars, 0xFF);    /* the keyer bytes the file's own too */
    }
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(dvtx_zero(&s), 1);
    s.dvtx_dmr_tg = 3100;
    s.dvtx_dmr_contact = 1234567;
    s.dvtx_p25_nac = 0x123 + 1;
    s.dvtx_p25_tg = 10100;
    s.dvtx_nxdn_grp = 65519;
    s.dvtx_dmr_cc = 7 + 1;
    s.dvtx_ysf_dgid = 99 + 1;
    s.dvtx_nxdn_ran = 63 + 1;
    s.dvtx_m17_can = 15 + 1;
    memcpy(s.dvtx_ysf_dst, "K1ABC", 5);
    memcpy(s.dvtx_m17_dst, "N0CALL", 6);
    s.comp_on = 1;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.dvtx_dmr_tg, 3100u);
    CHECK_EQ(s.dvtx_dmr_contact, 1234567u);
    CHECK_EQ(s.dvtx_p25_nac, 0x124);
    CHECK_EQ(s.dvtx_p25_tg, 10100);
    CHECK_EQ(s.dvtx_nxdn_grp, 65519);
    CHECK_EQ(s.dvtx_dmr_cc, 8);
    CHECK_EQ(s.dvtx_ysf_dgid, 100);
    CHECK_EQ(s.dvtx_nxdn_ran, 64);
    CHECK_EQ(s.dvtx_m17_can, 16);
    CHECK_STR(s.dvtx_ysf_dst, "K1ABC");
    CHECK_STR(s.dvtx_m17_dst, "N0CALL");
    CHECK_EQ(s.pad442[0] | s.pad442[1] | s.pad463, 0);
    CHECK_EQ(s.comp_on, 1);
    CHECK_EQ(s.keyer_saved | s.batt_bars, 0);   /* the bytes before them untouched */
    CHECK_EQ(s.tx_enable | s.tx_max_pct, 0);
}

/* the layout's version: a version 1 file (every build before int16, and
 * the test branches, each with its own fields from 412 or 424 on) is read
 * to byte 423 only; a version 2 file (int16's) whole; int16 saves 2 */
static void test_versions(void)
{
    static uint8_t old[sizeof(struct settings)];
    struct settings s;

    /* a cloud/settings-voice file (472 bytes, version 1): its dPMR bytes
       466..468 are 1 where int16 has the hotspot's RELAY and RF TX */
    memset(old, 0, sizeof old);
    old[412] = 1;                       /* (its padding) int16's keyer_saved: read, below 424 */
    old[466] = 1;
    old[467] = 1;
    old[468] = 7;
    put_version = 1;
    put_file("SETTINGS.BIN", 2100, old, 472, 1);
    put_file("SETTINGS.BAK", 0, "", 0, 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.keyer_saved, 1);         /* the common layout, upstream's keyer: read */
    CHECK_EQ(s.hsx_relay, 0);           /* past 424: defaults */
    CHECK_EQ(s.hsx_rf_tx, 0);
    CHECK_EQ((int)s.hsx_rx_hz, 0);
    CHECK_EQ(s.tx_enable | s.tx_max_pct, 0);

    /* a hotspot-branch file (564 bytes): hsx_rf_tx at its 415; int16's 415
       is key_iambic_a (the keyer): read as the file has it, transmit not on */
    memset(old, 0, sizeof old);
    old[415] = 1;
    memset(old + 424, 0x01, 564 - 424);
    put_file("SETTINGS.BIN", 2101, old, 564, 1);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.key_iambic_a, 1);
    CHECK_EQ((int)offsetof(struct settings, key_iambic_a), 415);
    for (int b = 424; b < (int)sizeof s; b++)
        CHECK_EQ(((uint8_t *)&s)[b], 0);
    CHECK_EQ(s.tx_enable, 0);

    /* version 2, int16's own (728 bytes): read whole */
    memset(old, 0, sizeof old);
    old[466] = 1;
    old[(int)offsetof(struct settings, hsx_hang_s)] = 9;
    old[(int)offsetof(struct settings, kmem_cut)] = 2;
    put_version = 2;
    put_file("SETTINGS.BIN", 2102, old, 728, 1);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.hsx_relay, 1);
    CHECK_EQ(s.hsx_hang_s, 9);
    CHECK_EQ(s.kmem_cut, 2);

    /* version 2 files of the branches that appended their own bytes after
       728 (cloud/settings-voice2 744, cloud/settings-digital2 884, and any
       other size but xmas-morse's 760), full of 0xFF, Transmit OFF in
       them: int16's 728 bytes read, every byte from 728 on the default
       (0), so none of their bytes lands in a field it never meant */
    {
        static const int sizes[] = { 729, 744, 759, 761, 776, 812, 856, 860, 884 };
        static uint8_t big[884];

        for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
            memset(big, 0xFF, sizeof big);
            big[344] = 0;               /* Transmit OFF, as the file has it */
            big[345] = 1;               /* Max TX Power 1 % */
            put_file("SETTINGS.BIN", 2110 + i, big, sizes[i], 1);
            put_file("SETTINGS.BAK", 0, "", 0, 0);
            restart();
            settings_load();
            settings_get(&s);
            CHECK_EQ(s.kmem_cut, 0xFF);         /* int16's last field: read */
            CHECK_EQ(s.tx_region, 0xFF);        /* byte 313 as the file has it (tx_guard: no choice) */
            for (int b = 728; b < (int)sizeof s; b++)
                CHECK_EQ(((uint8_t *)&s)[b], 0);
            CHECK_EQ(s.tx_enable, 0);
            CHECK_EQ(s.tx_max_pct, 1);
        }
    }

    /* version 2, the xmas-morse branch's 760 bytes: the Start-up Morse
       bytes are where they are here, so read; everything after them 0 */
    memset(old, 0xFF, sizeof old);
    old[344] = 0;
    old[728] = 1;                       /* Start-up Morse OFF */
    memcpy(old + 729, "CQ XMAS", 8);
    put_file("SETTINGS.BIN", 2120, old, 760, 1);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.startup_cw, 1);
    CHECK_STR(s.startup_cw_text, "CQ XMAS");
    for (int b = 760; b < (int)sizeof s; b++)
        CHECK_EQ(((uint8_t *)&s)[b], 0);
    CHECK_EQ(s.tx_enable, 0);

    /* version 3, int17's own: read whole, the last byte too */
    memset(old, 0, sizeof old);
    old[(int)offsetof(struct settings, kmem_cut)] = 2;
    old[(int)offsetof(struct settings, vs_wfm_mono)] = 1;
    old[(int)offsetof(struct settings, wlgw_fam)] = 2;
    put_version = 3;
    put_file("SETTINGS.BIN", 2121, old, (int)sizeof old, 1);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.kmem_cut, 2);
    CHECK_EQ(s.vs_wfm_mono, 1);
    CHECK_EQ(s.wlgw_fam, 2);
    CHECK_EQ(s.tx_enable, 0);

    /* version 3 of 864 bytes (before XCODE), full of 0xFF: read whole,
       XCODE (870) off as the default, Transmit as the file has it OFF */
    {
        static uint8_t v3[864];

        memset(v3, 0xFF, sizeof v3);
        v3[344] = 0;
        v3[345] = 1;
        put_file("SETTINGS.BIN", 2122, v3, (int)sizeof v3, 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.pskrep, 0xFF);       /* the old file's last field: read */
        CHECK_EQ(s.hsx_xcode, 0);
        CHECK_EQ(s.tx_enable, 0);
    }
    put_version = 1;

    /* saved: version 3 */
    make_card();
    restart();
    settings_load();
    CHECK_EQ(settings_save(), 0);
    CHECK_EQ(buf[8] | buf[9] << 8, 3);
}

/* SET > Function > PSKReporter (byte 861, app/pskrep.h): int17's own file
 * (860 bytes, version 3, from before it) and every older file read it 0,
 * OFF, Bruce's default since 2026-12-22 (pskrep_on_of, test_pskrep); a
 * full-size file's own byte is read as it is (0xFF: not ON); ON (2,
 * PSKREP_SAVED_ON) saved and read back; nothing round it
 * moved, Transmit untouched */
static void test_pskrep_byte(void)
{
    static uint8_t old[sizeof(struct settings)];
    static const int sizes[] = { 0, 344, 400, 728, 760, 776 };
    struct settings s;

    /* int17's file: version 3, 860 bytes, before the byte */
    memset(old, 0, sizeof old);
    old[(int)offsetof(struct settings, wlgw_fam)] = 3;
    old[(int)offsetof(struct settings, wlgw_band)] = 4;
    put_version = 3;
    put_file("SETTINGS.BIN", 2300, old, 860, 1);
    put_file("SETTINGS.BAK", 0, "", 0, 0);
    restart();
    settings_load();
    CHECK(from >= 0);
    settings_get(&s);
    CHECK_EQ(s.wlgw_fam, 3);            /* the file's own, read */
    CHECK_EQ(s.wlgw_band, 4);
    CHECK_EQ(s.pskrep, 0);              /* OFF */
    CHECK_EQ(s.wx_units, 0);            /* the US units */
    CHECK_EQ(s.dv_call_own, 0);         /* no byte 862: the DV call follows */
    CHECK_EQ(s.pad863, 0);
    CHECK_EQ(s.tx_enable, 0);
    /* a full-size version 3 file full of 0xFF: its byte as it is (not ON) */
    memset(old, 0xFF, sizeof old);
    old[344] = 0;
    put_file("SETTINGS.BIN", 2301, old, (int)sizeof old, 1);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.pskrep, 0xFF);
    CHECK_EQ(s.tx_enable, 0);
    /* older files, versions 1 and 2, full of 0xFF: 0 (the default) */
    for (int v = 1; v <= 2; v++)
        for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
            put_version = v;
            put_file("SETTINGS.BIN", 2310 + i + 10 * v, old, sizes[i], 1);
            restart();
            settings_load();
            settings_get(&s);
            CHECK_EQ(s.pskrep, 0);
            CHECK_EQ(s.tx_enable, 0);
        }
    put_version = 1;
    /* a reset: 0 (OFF); ON (PSKREP_SAVED_ON, 2) saved and read back */
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.pskrep, 0);
    s.pskrep = 2;
    s.wlgw_fam = 2;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.pskrep, 2);
    CHECK_EQ(s.wx_units, 0);            /* the byte before it untouched */
    CHECK_EQ(s.wlgw_fam, 2);
    CHECK_EQ(s.tx_enable | s.tx_max_pct | s.web_ptt, 0);
}

/* SET > Function > 800 MHz RX (byte 872, drivers/rx800.h): ON only as
 * exactly RX800_ON (0x5A). Files from master (864 bytes), from
 * hs-transcode and freedv-app (868, their own byte at 864) and from
 * sharc-rx (872, bytes 864..869 its own) read it OFF; a full-size file of
 * 0xFF keeps 0xFF, which is not ON; ON saved and read back; Transmit
 * untouched. */
static void test_rx800_byte(void)
{
    static uint8_t old[sizeof(struct settings)];
    static const struct { int size, at, val; } other[] = {
        { 864, -1, 0 },                 /* master today */
        { 868, 864, 1 },                /* hs-transcode: hsx_xcode on */
        { 868, 864, 2 },                /* freedv-app: fdv_mode */
        { 872, 864, 0xFF },             /* sharc-rx: 864..869 its own */
    };
    struct settings s;

    for (int i = 0; i < (int)(sizeof other / sizeof other[0]); i++) {
        memset(old, 0, sizeof old);
        if (other[i].at >= 0)
            memset(old + other[i].at, other[i].val, (size_t)(other[i].size - other[i].at));
        old[(int)offsetof(struct settings, wlgw_fam)] = 3;
        put_version = 3;
        put_file("SETTINGS.BIN", 2400 + i, old, other[i].size, 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        CHECK(from >= 0);
        settings_get(&s);
        CHECK_EQ(s.wlgw_fam, 3);        /* the file's own, read */
        CHECK_EQ(s.rx800_on, 0);
        CHECK(s.rx800_on != RX800_ON);
        CHECK_EQ(s.tx_enable, 0);
    }
    /* a full-size file of 0xFF: its byte as it is, not ON */
    memset(old, 0xFF, sizeof old);
    old[344] = 0;
    put_file("SETTINGS.BIN", 2410, old, (int)sizeof old, 1);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.rx800_on, 0xFF);
    CHECK(s.rx800_on != RX800_ON);
    CHECK_EQ(s.tx_enable, 0);
    /* a reset: OFF; ON saved and read back, the bytes round it untouched */
    put_version = 1;
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.rx800_on, 0);
    s.rx800_on = RX800_ON;
    s.pskrep = 2;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK(s.rx800_on == RX800_ON);
    CHECK_EQ(s.rx800_on, 0x5A);
    CHECK_EQ(s.pskrep, 2);
    CHECK_EQ(s.vs_wfm_deemph | s.vs_nb_level | s.vs_nb_width | s.vs_nb_depth, 0);   /* sharc-rx 864..869 untouched */
    CHECK_EQ(s.vs_nr_level | s.vs_monitor, 0);
    CHECK_EQ(s.hsx_xcode | s.fdv_mode, 0);
    CHECK_EQ(s.tx_enable | s.tx_max_pct | s.web_ptt, 0);
}

/* DV GW > SETUP > RF > XCODE (byte 870, settings_hsx_xcode_on): ON only as
 * exactly HSX_XCODE_ON (0x5A), because ON puts transcoded calls on the air
 * (through tx_guard). The hs-transcode branch's own files (868 bytes, its
 * XCODE at 864: 1 ON, and any other byte there), master's (864),
 * libs-1222's (876, 870 padding 0), freedv-app's (868, fdv_mode at 864)
 * and sharc-rx's (872, 864..869 its own) all read it OFF; only 0x5A at
 * 870 is ON; a full-size file of 0xFF or 1 at 870 is not ON; ON saved and
 * read back with the bytes round it untouched; Transmit untouched. */
static void test_xcode_byte(void)
{
    static uint8_t old[sizeof(struct settings)];
    static const struct { int size, at, val; } other[] = {
        { 864, -1, 0 },                 /* master before the merge */
        { 868, 864, 1 },                /* hs-transcode before the merge: XCODE ON (1 at 864) */
        { 868, 864, 0xFF },             /* ... and any other byte there */
        { 868, 864, 2 },                /* freedv-app: fdv_mode */
        { 872, 864, 0xFF },             /* sharc-rx: 864..869 its own */
        { 876, -1, 0 },                 /* libs-1222: 870 padding, 0 */
        { 876, 870, 1 },                /* a 1 at 870 (the old ON value, one byte on) */
        { 876, 864, 0x01 },             /* 864..875 all 1 */
    };
    struct settings s;

    for (int i = 0; i < (int)(sizeof other / sizeof other[0]); i++) {
        memset(old, 0, sizeof old);
        if (other[i].at >= 0)
            memset(old + other[i].at, other[i].val, (size_t)(other[i].size - other[i].at));
        old[(int)offsetof(struct settings, wlgw_fam)] = 3;
        put_version = 3;
        put_file("SETTINGS.BIN", 2420 + i, old, other[i].size, 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        CHECK(from >= 0);
        settings_get(&s);
        CHECK_EQ(s.wlgw_fam, 3);        /* the file's own, read */
        CHECK(!settings_hsx_xcode_on(&s));
        CHECK(s.hsx_xcode != HSX_XCODE_ON);
        CHECK_EQ(s.tx_enable, 0);
    }
    /* the same files with 0x5A at 870 (the only ON): ON, whatever 864..869 hold */
    for (int i = 0; i < 3; i++) {
        static const int fill[] = { 0, 1, 0xFF };

        memset(old, 0, sizeof old);
        memset(old + 864, fill[i], 6);
        old[870] = HSX_XCODE_ON;
        put_version = 3;
        put_file("SETTINGS.BIN", 2440 + i, old, (int)sizeof old, 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK(settings_hsx_xcode_on(&s));
        CHECK_EQ(s.hsx_xcode, 0x5A);
        CHECK_EQ(s.rx800_on, 0);        /* its neighbour not touched */
        CHECK_EQ(s.tx_enable, 0);
    }
    /* a full-size file of 0xFF: its byte as it is, not ON */
    memset(old, 0xFF, sizeof old);
    old[344] = 0;
    put_file("SETTINGS.BIN", 2450, old, (int)sizeof old, 1);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.hsx_xcode, 0xFF);
    CHECK(!settings_hsx_xcode_on(&s));
    CHECK_EQ(s.tx_enable, 0);
    /* a reset: OFF; ON saved and read back, the bytes round it untouched */
    put_version = 1;
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.hsx_xcode, 0);
    CHECK(!settings_hsx_xcode_on(&s));
    s.hsx_xcode = HSX_XCODE_ON;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK(settings_hsx_xcode_on(&s));
    CHECK_EQ(s.hsx_xcode, 0x5A);
    CHECK_EQ(s.vs_wfm_deemph | s.vs_nb_level | s.vs_nb_width | s.vs_nb_depth, 0);   /* sharc-rx 864..869 untouched */
    CHECK_EQ(s.vs_nr_level | s.vs_monitor, 0);
    CHECK_EQ(s.fdv_mode | s.rx800_on, 0);
    CHECK_EQ(s.tx_enable | s.tx_max_pct | s.web_ptt, 0);
}

/* FreeDV's sub-mode (byte 871, VA3BPF's #71 fdv_mode renumbered past
 * ours; 864 on the upstream-1222 branch; FIL in FreeDV, `voc fdv`): every
 * older file reads it 0, 700D, with Transmit as the file had it (OFF):
 * master's 864-byte layout, the 868- and 872-byte files of the branches
 * before it, and upstream-1222's own (868 bytes, its sub-mode at 864,
 * which lands on sharc-rx's WFM de-emphasis, receive only); a full-size
 * file's own byte is read as it is (radio_fdv_mode takes only 0..2,
 * anything else 700D); a sub-mode saved is read back with 870 and 872
 * untouched */
static void test_fdv_mode_byte(void)
{
    static const struct { int v, size, at864; } old_files[] = {
        { 1, 344, 0xFF }, { 2, 760, 0xFF }, { 3, 864, 0xFF }, { 3, 868, 0xFF },
        { 3, 872, 0 }, { 3, 868, 2 },   /* the last: upstream-1222's own, 1600 at 864 */
    };
    static uint8_t old[1024];
    struct settings s;

    for (int i = 0; i < (int)(sizeof old_files / sizeof old_files[0]); i++) {
        memset(old, 0xFF, sizeof old);
        old[344] = 0;                   /* Transmit as an older file saved it: OFF */
        if (old_files[i].size > 864)
            memset(old + 864, 0, (size_t)(old_files[i].size - 864));
        old[864] = (uint8_t)old_files[i].at864;
        put_version = old_files[i].v;
        put_file("SETTINGS.BIN", 2600 + i, old, old_files[i].size, 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        CHECK(from >= 0);
        settings_get(&s);
        CHECK_EQ(s.fdv_mode, 0);        /* 700D */
        CHECK_EQ(s.tx_enable, 0);
        CHECK_EQ(s.hsx_xcode | s.rx800_on | s.heard, 0);
    }
    /* a full-size version 3 file full of 0xFF: its byte as it is */
    memset(old, 0xFF, sizeof old);
    old[344] = 0;
    put_version = 3;
    put_file("SETTINGS.BIN", 2620, old, (int)sizeof(struct settings), 1);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.fdv_mode, 0xFF);
    CHECK_EQ(s.tx_enable, 0);
    put_version = 1;
    /* a reset: 0; 1600 saved and read back */
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.fdv_mode, 0);
    s.fdv_mode = 2;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    CHECK(from >= 0);
    settings_get(&s);
    CHECK_EQ(s.fdv_mode, 2);
    CHECK_EQ(s.hsx_xcode | s.rx800_on | s.heard, 0);   /* its neighbours untouched */
    CHECK_EQ(s.vs_monitor, 0);
    CHECK_EQ(s.tx_enable | s.tx_max_pct | s.web_ptt, 0);
}

/* VOX's settings (bytes 896..898, drivers/vox.h, #118; 874..876 on the
 * voxbk branch, moved at the integration): each saved as its value + 1,
 * 0 the default. Every file from before them (876, 888, 896 bytes, and
 * the xitbcl layout's 972 with 0 there) reads stock's defaults (50 %,
 * 50 %, 0.2 s), and so does a voxbk-branch file (880 bytes, its VOX
 * bytes at 874..876: 876 is duplex's DUP now, which reads SIMPLEX); a full-size file of
 * 0xFF reads the defaults too (out of range); the values saved and read
 * back with their neighbours untouched; and nothing in the file turns VOX
 * ON (it is not saved): OFF after loading whatever the bytes say. */
static void test_vox_bytes(void)
{
    static uint8_t old[sizeof(struct settings)];
    struct settings s;

    static const int sizes[] = { 876, 888, 896, 972 };

    CHECK_EQ((int)offsetof(struct settings, vox_gain), 896);
    CHECK_EQ((int)offsetof(struct settings, vox_anti), 897);
    CHECK_EQ((int)offsetof(struct settings, vox_delay), 898);
    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        memset(old, 0, sizeof old);
        old[(int)offsetof(struct settings, heard)] = 0x5A;
        put_version = 3;
        put_file("SETTINGS.BIN", 2430 + i, old, sizes[i], 1);   /* before VOX's bytes */
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        CHECK(from >= 0);
        settings_get(&s);
        CHECK_EQ(s.heard, 0x5A);        /* the file's own, read */
        CHECK_EQ(s.vox_gain | s.vox_anti | s.vox_delay, 0);
        CHECK_EQ(vox_gain_of(s.vox_gain), VOX_GAIN_DEFAULT);
        CHECK_EQ(vox_anti_of(s.vox_anti), VOX_ANTI_DEFAULT);
        CHECK_EQ(vox_delay_of(s.vox_delay), VOX_DELAY_DEFAULT);
        CHECK_EQ(s.tx_enable, 0);
    }
    /* the voxbk branch's own file: 880 bytes, VOX at 874..876 (60 %,
     * 40 %, 0.5 s there) */
    memset(old, 0, sizeof old);
    old[874] = 61;
    old[875] = 41;
    old[876] = 6;
    put_file("SETTINGS.BIN", 2432, old, 880, 1);
    restart();
    settings_load();
    CHECK(from >= 0);
    settings_get(&s);
    CHECK_EQ(vox_gain_of(s.vox_gain), VOX_GAIN_DEFAULT);
    CHECK_EQ(vox_anti_of(s.vox_anti), VOX_ANTI_DEFAULT);
    CHECK_EQ(vox_delay_of(s.vox_delay), VOX_DELAY_DEFAULT);
    CHECK(s.dup_dir != 0xD1 && s.dup_dir != 0xD2);     /* duplex's 876: SIMPLEX */
    CHECK_EQ(VOX_GAIN_DEFAULT, 50);
    CHECK_EQ(VOX_ANTI_DEFAULT, 50);
    CHECK_EQ(VOX_DELAY_DEFAULT, 2);
    CHECK_EQ(s.tx_enable, 0);
    /* a full-size file of 0xFF: out of range, the defaults */
    memset(old, 0xFF, sizeof old);
    old[344] = 0;
    put_file("SETTINGS.BIN", 2431, old, (int)sizeof old, 1);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(vox_gain_of(s.vox_gain), VOX_GAIN_DEFAULT);
    CHECK_EQ(vox_anti_of(s.vox_anti), VOX_ANTI_DEFAULT);
    CHECK_EQ(vox_delay_of(s.vox_delay), VOX_DELAY_DEFAULT);
    CHECK_EQ(s.tx_enable, 0);
    vox_init();                         /* as main.c at the start */
    vox_set_gain(vox_gain_of(s.vox_gain));
    CHECK(!vox_on());
    /* saved and read back: every value of each, the ends included */
    for (int v = 0; v <= 100; v += 25) {
        put_version = 1;
        make_card();
        restart();
        settings_load();
        settings_get(&s);
        s.vox_gain = (uint8_t)vox_saved(v);
        s.vox_anti = (uint8_t)vox_saved(100 - v);
        s.vox_delay = (uint8_t)vox_saved(v * VOX_DELAY_MAX / 100);
        settings_set(&s);
        CHECK_EQ(settings_save(), 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(vox_gain_of(s.vox_gain), v);
        CHECK_EQ(vox_anti_of(s.vox_anti), 100 - v);
        CHECK_EQ(vox_delay_of(s.vox_delay), v * VOX_DELAY_MAX / 100);
        CHECK_EQ(s.heard | s.rx800_on | s.pad874[0] | s.pad874[1] | s.pad899, 0);
        CHECK_EQ(s.tone_mode | s.dup_dir | s.dtx_on | cp_words(&s) | s.lang_card | s.sleep_code | s.nap_gps | s.setup_done, 0);  /* the neighbours untouched */
        CHECK_EQ(s.tx_enable | s.tx_max_pct | s.web_ptt, 0);
    }
    vox_init();
    CHECK(!vox_on());                   /* VOX is not in the file: OFF */
}

/* SET > Function > Heard Map (byte 873, app/heard.h): ON only as exactly
 * HEARD_SAVED_ON (0x5A). The heard-fetch branch's own file (868 bytes, its
 * Heard Map ON as 1 at byte 864) reads it OFF here, its 1 landing on
 * sharc-rx's de-emphasis (75 us, receive only); a full-size file of 0xFF
 * is not ON; ON saved and read back with 800 MHz RX (872) untouched;
 * Transmit untouched. */
static void test_heard_byte(void)
{
    static uint8_t old[sizeof(struct settings)];
    struct settings s;

    memset(old, 0, sizeof old);
    old[864] = 1;                       /* heard-fetch: Heard Map ON */
    old[(int)offsetof(struct settings, wlgw_fam)] = 3;
    put_version = 3;
    put_file("SETTINGS.BIN", 2420, old, 868, 1);
    put_file("SETTINGS.BAK", 0, "", 0, 0);
    restart();
    settings_load();
    CHECK(from >= 0);
    settings_get(&s);
    CHECK_EQ(s.wlgw_fam, 3);            /* the file's own, read */
    CHECK_EQ(s.heard, 0);
    CHECK(s.heard != 0x5A);
    CHECK_EQ(s.rx800_on, 0);
    CHECK_EQ(s.tx_enable, 0);
    /* a full-size file of 0xFF: its byte as it is, not ON */
    memset(old, 0xFF, sizeof old);
    old[344] = 0;
    put_file("SETTINGS.BIN", 2421, old, (int)sizeof old, 1);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.heard, 0xFF);
    CHECK(s.heard != 0x5A);
    CHECK_EQ(s.tx_enable, 0);
    /* a reset: OFF; ON saved and read back, its neighbours untouched */
    put_version = 1;
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.heard, 0);
    s.heard = 0x5A;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.heard, 0x5A);
    CHECK_EQ(s.rx800_on | s.pad874[0] | s.pad874[1], 0);
    CHECK_EQ(s.hsx_xcode | s.fdv_mode, 0);
    CHECK_EQ(s.tx_enable | s.tx_max_pct | s.web_ptt, 0);
}

/* FM/DV duplex (bytes 876..887, drivers/duplex.h): the file before them
 * (876 bytes, Heard Map ON in it) reads them 0 (SIMPLEX, the Auto
 * Repeater's default, the default offsets: duplex_load's to say, tested in
 * test_duplex) with its own bytes kept; DUP-, Auto OFF and the offsets
 * saved and read back where the map says, the bytes round them untouched,
 * Transmit still OFF */
static void test_dup_bytes(void)
{
    static uint8_t old[sizeof(struct settings)];
    struct settings s;

    memset(old, 0, sizeof old);
    old[873] = 0x5A;                    /* Heard Map ON in the older file */
    put_version = 3;
    put_file("SETTINGS.BIN", 2520, old, 876, 1);
    put_file("SETTINGS.BAK", 0, "", 0, 0);
    restart();
    settings_load();
    CHECK(from >= 0);
    settings_get(&s);
    CHECK_EQ(s.heard, 0x5A);            /* its own, read */
    CHECK_EQ(s.dup_dir | s.dup_auto, 0);
    for (int b = 0; b < 4; b++)
        CHECK_EQ(s.dup_offset_khz[b], 0);
    CHECK_EQ(s.pad886[0] | s.pad886[1], 0);
    CHECK_EQ(s.tx_enable, 0);
    /* saved and read back */
    s.dup_dir = 0xD1;                   /* DUP_SAVED_MINUS */
    s.dup_auto = 0xA0;                  /* DUP_AUTO_SAVED_OFF */
    s.dup_offset_khz[0] = 100;
    s.dup_offset_khz[1] = 500;
    s.dup_offset_khz[2] = 1600;
    s.dup_offset_khz[3] = 7600;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.dup_dir, 0xD1);
    CHECK_EQ(s.dup_auto, 0xA0);
    CHECK_EQ(s.dup_offset_khz[0], 100);
    CHECK_EQ(s.dup_offset_khz[1], 500);
    CHECK_EQ(s.dup_offset_khz[2], 1600);
    CHECK_EQ(s.dup_offset_khz[3], 7600);
    CHECK_EQ(s.heard, 0x5A);
    CHECK_EQ(s.pad874[0] | s.pad874[1] | s.pad886[0] | s.pad886[1], 0);
    CHECK_EQ(s.tx_enable, 0);
}

/* dTX 940, SPLIT 941, its frequency 944, Busy Lockout 948, D-STAR's TX
 * message 952..971 (xitbcl): every shorter file, and every branch that
 * wrote other bytes there, reads them OFF / none; only 0x5A is ON; ON
 * and the values saved read back with their neighbours untouched, and
 * Transmit stays OFF throughout */
static void test_xitbcl_bytes(void)
{
    static uint8_t old[sizeof(struct settings)];
    static const int sizes[] = { 728, 864, 876, 888, 940, 941, 948, 952 };
    struct settings s;

    for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        memset(old, 0, sizeof old);
        for (int k = 876; k < sizes[i]; k++)
            old[k] = 1;                 /* another branch's bytes, all 1 */
        old[(int)offsetof(struct settings, wlgw_fam)] = 3;
        put_version = 3;
        put_file("SETTINGS.BIN", 2500 + (int)i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        CHECK(from >= 0);
        settings_get(&s);
        CHECK_EQ(s.wlgw_fam, sizes[i] > 859 ? 3 : 0);
        CHECK(s.dtx_on != 0x5A);
        CHECK(s.split_on != 0x5A);
        CHECK(s.bcl_on != 0x5A);
        if (sizes[i] <= 944)            /* longer: its raw bytes, read only with SPLIT ON (test_txfreq) */
            CHECK_EQ(s.split_hz, 0u);
        CHECK_EQ(s.dstar_tx_msg[0], 0);
        CHECK_EQ(s.tx_enable, 0);
    }
    /* a reset: all OFF; ON saved and read back, neighbours untouched */
    put_version = 1;
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.dtx_on | s.split_on | s.bcl_on, 0);
    CHECK_EQ(s.split_hz, 0u);
    s.dtx_on = 0x5A;
    s.split_on = 0x5A;
    s.split_hz = 14195000u;
    s.bcl_on = 0x5A;
    memcpy(s.dstar_tx_msg, "73 DE N0CALL ON 705!", 20);
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.dtx_on, 0x5A);
    CHECK_EQ(s.split_on, 0x5A);
    CHECK_EQ(s.split_hz, 14195000u);
    CHECK_EQ(s.bcl_on, 0x5A);
    CHECK(!memcmp(s.dstar_tx_msg, "73 DE N0CALL ON 705!", 20));
    CHECK_EQ(cp_words(&s), 0);
    CHECK_EQ(s.vox_gain | s.vox_anti | s.vox_delay | s.pad899, 0);     /* VOX's bytes untouched */
    CHECK_EQ(s.tone_mode | s.tone_ctcss | s.tone_dcs | s.tone_dcs_inv, 0);     /* the tone bytes untouched */
    CHECK_EQ(s.pad942[0] | s.pad942[1] | s.m630_on | s.pad950[0] | s.pad950[1], 0);
    CHECK_EQ(s.heard | s.rx800_on, 0);
    CHECK_EQ(s.tx_enable | s.tx_max_pct | s.web_ptt, 0);
}

/* FM's tone squelch, bytes 888..895 (drivers/tone_sql.h; 952..959 on
 * the ctcss branch, moved after duplex's at the integration): where they
 * are; the file still fits the buffer; every older file (888 bytes,
 * duplex's, version 3, and shorter, and the xitbcl layout's 940 and 972,
 * whose 888..939 were saved 0), even with 0xFF in its bytes from 876 on
 * (another branch's), reads them OFF, 88.5 Hz, 023 N; a full-size file of 0xFF reads the same
 * defaults (no saved value); each setting saved and read back, and
 * Transmit stays OFF throughout */
static void test_tone_bytes(void)
{
    static uint8_t old[sizeof(struct settings)];
    static const int sizes[] = { 728, 860, 864, 868, 876, 888, 896, 940, 972 };
    struct settings s;
    struct tone_cfg c;

    CHECK_EQ((int)offsetof(struct settings, tone_mode), 888);
    CHECK_EQ((int)offsetof(struct settings, tone_ctcss), 889);
    CHECK_EQ((int)offsetof(struct settings, tone_dcs), 890);
    CHECK_EQ((int)offsetof(struct settings, tone_dcs_inv), 892);
    CHECK(HEADER + (int)sizeof(struct settings) <= (int)sizeof buf);       /* the file fits the buffer */
    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        memset(old, 0, sizeof old);
        memset(old + 876, 0xFF, sizeof old - 876);      /* what a longer file could hold past its own size */
        old[(int)offsetof(struct settings, wlgw_fam)] = 2;
        put_version = sizes[i] > 728 ? 3 : 2;
        put_file("SETTINGS.BIN", 2500 + i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        CHECK(from >= 0);
        settings_get(&s);
        if (sizes[i] > 728)
            CHECK_EQ(s.wlgw_fam, 2);        /* the file read */
        tone_cfg_load(&c, s.tone_mode, s.tone_ctcss, s.tone_dcs, s.tone_dcs_inv);
        CHECK_EQ(c.mode, TONE_OFF);
        CHECK_EQ(c.ctcss, TONE_CTCSS_DEFAULT);
        CHECK_EQ(c.dcs, 023);
        CHECK_EQ(c.dcs_inv, 0);
        CHECK_EQ(s.tx_enable, 0);
    }
    /* a full-size file of 0xFF: no saved value, so the defaults */
    memset(old, 0xFF, sizeof old);
    old[344] = 0;
    put_version = 3;
    put_file("SETTINGS.BIN", 2510, old, (int)sizeof old, 1);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.tone_mode, 0xFF);
    tone_cfg_load(&c, s.tone_mode, s.tone_ctcss, s.tone_dcs, s.tone_dcs_inv);
    CHECK_EQ(c.mode, TONE_OFF);
    CHECK_EQ(c.ctcss, TONE_CTCSS_DEFAULT);
    CHECK_EQ(c.dcs, 023);
    CHECK_EQ(c.dcs_inv, 0);
    CHECK_EQ(s.tx_enable, 0);
    /* a reset: OFF; then each setting saved and read back */
    put_version = 1;
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.tone_mode | s.tone_ctcss | s.tone_dcs | s.tone_dcs_inv, 0);
    for (int mode = TONE_TONE; mode < TONE_MODES; mode++) {
        struct tone_cfg w = { mode, 12 + mode, tone_dcs_codes[50 + mode], mode & 1 };

        settings_get(&s);
        tone_cfg_store(&w, &s.tone_mode, &s.tone_ctcss, &s.tone_dcs, &s.tone_dcs_inv);
        settings_set(&s);
        CHECK_EQ(settings_save(), 0);
        restart();
        settings_load();
        settings_get(&s);
        tone_cfg_load(&c, s.tone_mode, s.tone_ctcss, s.tone_dcs, s.tone_dcs_inv);
        CHECK_EQ(c.mode, mode);
        CHECK_EQ(c.ctcss, 12 + mode);
        CHECK_EQ(c.dcs, tone_dcs_codes[50 + mode]);
        CHECK_EQ(c.dcs_inv, mode & 1);
        CHECK_EQ(s.pad893[0] | s.pad893[1] | s.pad893[2], 0);
        CHECK_EQ(s.dtx_on | s.split_on | s.bcl_on | s.dup_dir, 0);       /* the neighbours untouched */
        CHECK_EQ(s.tx_enable | s.tx_max_pct, 0);
    }
}

/* the data pages' bytes 640..727 (600..687 on cloud/settings-digital,
 * app/dig_cfg.h): every older file, int16's layouts included, whatever it
 * holds, reads them 0, each page's default, and Transmit stays OFF; a full
 * 728-byte layout (748 with the header, more than the 512 the file buffer
 * held before) saves and reads back */
static void test_dig_bytes(void)
{
    static const int sizes[] = { 0, 344, 399, 400, 412, 424, 464, 616, 640 };
    struct settings s;
    uint8_t old[640];

    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        memset(old, 0xFF, sizeof old);
        old[344] = 0;                   /* Transmit as an older file saved it: OFF */
        put_file("SETTINGS.BIN", 1600 + i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        for (int b = DIG_FIRST; b < (int)sizeof s; b++)
            CHECK_EQ(((uint8_t *)&s)[b], 0);
        CHECK_EQ(s.tx_enable, 0);
        if (sizes[i] >= 400)
            CHECK_EQ(s.web_ptt, 0xFF);  /* the file's own, read */
        if (sizes[i] == 640)
            CHECK_EQ(s.pad635[4], 0);       /* version 1: nothing past 424 read */
    }
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    s.rtty_mark = 1275;
    s.rtty_shift = 3;
    s.psk_hz = 1500;
    s.navtex_su_off = 1u << 4;
    s.pocsag_ric = 1234567;
    memcpy(s.pota_summit, "W1/AA-001", 10);
    s.kmem_cut = 3;                     /* the last field */
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    CHECK_EQ(settings_save(), 0);       /* both files of the full size */
    restart();
    settings_load();
    CHECK(from >= 0);                   /* read from the card, not the defaults */
    settings_get(&s);
    CHECK_EQ(s.rtty_mark, 1275);
    CHECK_EQ(s.rtty_shift, 3);
    CHECK_EQ(s.psk_hz, 1500);
    CHECK_EQ((int)s.navtex_su_off, 1 << 4);
    CHECK_EQ((int)s.pocsag_ric, 1234567);
    CHECK_STR(s.pota_summit, "W1/AA-001");
    CHECK_EQ(s.kmem_cut, 3);
    CHECK_EQ(s.tx_enable | s.tx_max_pct | s.web_ptt, 0);
}

/* SET > Voice Modes' second pass (bytes 760..775 since int17; 728..743 on
 * cloud/settings-voice2, app/voice_set.h): every older file, int16's full
 * 728-byte version 2 layout and the 760-byte one with the Start-up Morse
 * bytes too, whatever it holds, reads them 0 (stereo, TBW MID, no extra
 * DMR talk groups) and Transmit stays as the file has it; values saved
 * are read back, and the int16 bytes before them are untouched */
static void test_voice2_fields(void)
{
    static const int sizes[] = { 0, 344, 640, 727, 728, 760 };
    static const int versions[] = { 1, 2 };
    struct settings s;
    uint8_t old[760];

    for (int v = 0; v < 2; v++)
        for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
            memset(old, 0xFF, sizeof old);
            old[344] = 0;               /* Transmit OFF, as such a file saved it */
            put_version = versions[v];
            put_file("SETTINGS.BIN", 1700 + v * 10 + i, old, sizes[i], 1);
            put_file("SETTINGS.BAK", 0, "", 0, 0);
            restart();
            settings_load();
            settings_get(&s);
            CHECK_EQ(s.vs_wfm_mono, 0);
            CHECK_EQ(s.vs_ssb_tbw, 0);
            CHECK_EQ(s.pad762[0] | s.pad762[1], 0);
            for (int k = 0; k < 3; k++)
                CHECK_EQ((int)s.dv_dmr_tg_more[k], 0);
            CHECK_EQ(s.tx_enable, 0);
            if (versions[v] == 2 && sizes[i] >= 728)
                CHECK_EQ(s.kmem_cut, 0xFF);     /* int16's own last byte, read */
        }
    put_version = 1;
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    s.kmem_cut = 2;
    s.vs_wfm_mono = 1;
    s.vs_ssb_tbw = 3;
    s.dv_dmr_tg_more[0] = 3100;
    s.dv_dmr_tg_more[2] = 16776415;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    CHECK(from >= 0);
    settings_get(&s);
    CHECK_EQ(s.kmem_cut, 2);
    CHECK_EQ(s.vs_wfm_mono, 1);
    CHECK_EQ(s.vs_ssb_tbw, 3);
    CHECK_EQ((int)s.dv_dmr_tg_more[0], 3100);
    CHECK_EQ((int)s.dv_dmr_tg_more[1], 0);
    CHECK_EQ((int)s.dv_dmr_tg_more[2], 16776415);
    CHECK_EQ(s.tx_enable | s.tx_max_pct, 0);
}

/* the second pass's data-page bytes 776..859 (app/dig_cfg2.h; 800..883 on
 * cloud/settings-digital2): every older file, int16's own 728-byte version
 * 2 file and the 760- and 776-byte layouts before them full of 0xFF
 * included, reads them 0, each page's default, and Transmit stays as the
 * file had it (OFF); values saved are read back */
static void test_dig2_bytes(void)
{
    static const int sizes[] = { 0, 344, 400, 640, 728, 760, 776 };
    static uint8_t old[sizeof(struct settings)];
    struct settings s;

    for (int v = 1; v <= 2; v++)
        for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
            memset(old, 0xFF, sizeof old);
            old[344] = 0;               /* Transmit as an older file saved it: OFF */
            put_version = v;
            put_file("SETTINGS.BIN", 2200 + i + 10 * v, old, sizes[i], 1);
            put_file("SETTINGS.BAK", 0, "", 0, 0);
            restart();
            settings_load();
            settings_get(&s);
            for (int b = (int)offsetof(struct settings, ft8_off); b < (int)sizeof s; b++)
                CHECK_EQ(((uint8_t *)&s)[b], 0);
            CHECK_EQ(s.tx_enable, 0);
            if (v == 2 && sizes[i] >= 728)
                CHECK_EQ(s.kmem_cut, 0xFF);     /* the file's own, read: 728 bytes of it */
        }
    put_version = 1;
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    s.ft8_off = 1800;
    s.olivia_centre = 2000;
    memcpy(s.ardop_target, "N0CALL", 7);
    memcpy(s.wl_gw, "N0GW-10", 8);
    s.aprs_min = 30;
    s.kmem_nr = 1234;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    CHECK_EQ(settings_save(), 0);       /* both files of the full size */
    restart();
    settings_load();
    CHECK(from >= 0);
    settings_get(&s);
    CHECK_EQ(s.ft8_off, 1800);
    CHECK_EQ(s.olivia_centre, 2000);
    CHECK_STR(s.ardop_target, "N0CALL");
    CHECK_STR(s.wl_gw, "N0GW-10");
    CHECK_EQ(s.aprs_min, 30);
    CHECK_EQ((int)s.kmem_nr, 1234);
    CHECK_EQ(s.tx_enable | s.tx_max_pct | s.web_ptt, 0);
}

/* MENU > MAPS > WEATHER's units (byte 860, app/wx.h): every older
 * file, int17's own 860-byte version 3 file full of 0xFF included, reads
 * it 0, the US units, with Transmit as the file had it (OFF); a unit saved
 * is read back, and padding is saved as 0 */
static void test_wx_units_byte(void)
{
    static const struct { int v, size; } old_files[] = {
        { 1, 344 }, { 1, 424 }, { 2, 728 }, { 2, 760 }, { 2, 884 }, { 3, 776 }, { 3, 856 }, { 3, 860 },
    };
    static uint8_t old[1024];
    struct settings s;

    for (int i = 0; i < (int)(sizeof old_files / sizeof old_files[0]); i++) {
        memset(old, 0xFF, sizeof old);
        old[344] = 0;                   /* Transmit as an older file saved it: OFF */
        put_version = old_files[i].v;
        put_file("SETTINGS.BIN", 2400 + i, old, old_files[i].size, 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.wx_units, 0);
        CHECK_EQ(s.pskrep, 0);          /* PSKReporter's byte, after the units: ON */
        CHECK_EQ(s.dv_call_own, 0);     /* no byte 862: the DV call follows */
        CHECK_EQ(s.pad863, 0);
        CHECK_EQ(s.tx_enable, 0);
    }
    put_version = 1;
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    s.wx_units = 0x05;                  /* C and hPa */
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    CHECK(from >= 0);
    settings_get(&s);
    CHECK_EQ(s.wx_units, 0x05);
    CHECK_EQ(s.pskrep, 0);              /* the byte after it untouched */
    CHECK_EQ(s.tx_enable | s.tx_max_pct | s.web_ptt, 0);
}

/* SET > Voice Modes, the SHARC's receive options (bytes 864..871, branch
 * sharc-rx, app/voice_set.h): every older file, int18's own 864-byte
 * version 3 file full of 0xFF included, reads them 0 (WFM de-emphasis by
 * the region, the NB's and NR's defaults, the monitor OFF), with Transmit as the file had it (OFF); values saved are
 * read back and the bytes before them stay as they were */
static void test_sharc_rx_bytes(void)
{
    static const struct { int v, size; } old_files[] = {
        { 1, 344 }, { 1, 424 }, { 2, 728 }, { 2, 760 }, { 2, 884 }, { 3, 776 }, { 3, 860 }, { 3, 864 }, { 3, 868 },
    };
    static uint8_t old[1024];
    struct settings s;

    for (int i = 0; i < (int)(sizeof old_files / sizeof old_files[0]); i++) {
        memset(old, 0xFF, sizeof old);
        old[344] = 0;                   /* Transmit as an older file saved it: OFF */
        put_version = old_files[i].v;
        put_file("SETTINGS.BIN", 2500 + i, old, old_files[i].size, 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        if (old_files[i].v < 3 || old_files[i].size <= 864) {
            CHECK_EQ(s.vs_wfm_deemph, 0);
            CHECK_EQ(s.vs_nb_level | s.vs_nb_width | s.vs_nb_depth, 0);
        }
        CHECK_EQ(s.vs_nr_level, 0);     /* the 868-byte files before it too */
        CHECK_EQ(s.vs_monitor, 0);       /* OFF */
        CHECK_EQ(s.hsx_xcode | s.fdv_mode, 0);   /* XCODE OFF, FreeDV 700D */
        CHECK_EQ(s.tx_enable, 0);
    }
    put_version = 1;
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    s.vs_wfm_deemph = 2;                /* 50 us */
    s.vs_nb_level = 61;                 /* NB LEVEL 60 %, WIDTH 10, DEPTH 3 */
    s.vs_nb_width = 11;
    s.vs_nb_depth = 3;
    s.vs_nr_level = 9;                  /* NR level 8 */
    s.vs_monitor = 1;                   /* the monitor ON */
    s.pskrep = 2;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    CHECK(from >= 0);
    settings_get(&s);
    CHECK_EQ(s.vs_wfm_deemph, 2);
    CHECK_EQ(s.vs_nb_level, 61);
    CHECK_EQ(s.vs_nb_width, 11);
    CHECK_EQ(s.vs_nb_depth, 3);
    CHECK_EQ(s.vs_nr_level, 9);
    CHECK_EQ(s.vs_monitor, 1);
    CHECK_EQ(s.pskrep, 2);              /* the byte before them untouched */
    CHECK_EQ(s.tx_enable | s.tx_max_pct | s.web_ptt, 0);
}

/* SET > Voice Modes (bytes 616..634; 450..468 on cloud/settings-voice,
 * app/voice_set.h): every older file, even one full of 0xFF, reads them 0,
 * each mode's default, and Transmit stays OFF; values saved are read back;
 * nothing round them moved */
static void test_voice_fields(void)
{
    /* int16's older layouts: before the keyer, DV TX, hotspot bytes, and
     * the hotspot's own end */
    static const int sizes[] = { 0, 116, 344, 400, 412, 424, 464, 616 };
    struct settings s;
    uint8_t old[616];

    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        memset(old, 0xFF, sizeof old);
        if (sizes[i] >= 400)
            old[399] = 0;               /* web_ptt OFF as such a file holds it */
        put_file("SETTINGS.BIN", 1500 + i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        for (int m = 0; m < 6; m++)
            CHECK_EQ(s.vs_agc[m], 0);
        for (int m = 0; m < 8; m++)
            CHECK_EQ(s.vs_filter[m], 0);
        CHECK_EQ(s.vs_funcs | s.vs_funcs_start, 0);
        CHECK_EQ(s.dpmr_voice_off | s.dpmr_invert | s.dpmr_chan, 0);
        for (int k = 0; k < 5; k++)
            CHECK_EQ(s.pad635[k], 0);
        CHECK(s.tx_enable != 1);        /* 0 (no byte) or the file's 0xFF: OFF either way */
        if (sizes[i] == 0)
            CHECK_EQ(s.tx_enable | s.tx_max_pct, 0);
        if (sizes[i] == 616) {
            CHECK_EQ(s.hsx_links, 0);       /* version 1: nothing past 424 read: one network, */
            CHECK_EQ(settings_hsx_rf_auto(&s), 0);  /* FIXED */
            CHECK(s.hsx_pos != 1);          /* no position sent */
            CHECK_EQ(s.hsx_hang_s, 0);
        }
    }
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    s.vs_agc[1] = 3;                    /* USB SLOW */
    s.vs_filter[5] = 2;                 /* AM: its second */
    s.vs_funcs = 5;                     /* NB and notch */
    s.vs_funcs_start = 1;
    s.dpmr_voice_off = 1;
    s.dpmr_invert = 1;
    s.dpmr_chan = 7;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.vs_agc[1], 3);
    CHECK_EQ(s.vs_filter[5], 2);
    CHECK_EQ(s.vs_funcs, 5);
    CHECK_EQ(s.vs_funcs_start, 1);
    CHECK_EQ(s.dpmr_voice_off, 1);
    CHECK_EQ(s.dpmr_invert, 1);
    CHECK_EQ(s.dpmr_chan, 7);
    CHECK_EQ(s.hsx_net | s.hsx_relay | s.hsx_rf_tx, 0);
    CHECK_EQ(s.tx_enable | s.tx_max_pct | s.web_ptt, 0);   /* none of it turned transmit on */
}

/* the hotspot's bytes (464..615; 412..563 on branch hotspot): an older
 * file reads them as 0, and they are saved and read back. Last: its
 * files are the newest. */
static void test_hotspot_bytes(void)
{
    /* a file from before the hotspot's bytes (412, 424 and 464 bytes,
     * every byte 0xFF): they read 0, so no RF mode, RELAY off and RF
     * transmit off; the file's own bytes kept */
    static const int sizes[] = { 412, 424, 464 };

    for (int i = 0; i < 3; i++) {
        uint8_t old[464];
        struct settings s;

        memset(old, 0xFF, sizeof old);
        put_file("SETTINGS.BIN", 71 + i, old, sizes[i], 1);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.comp_on, 0xFF);      /* the file's */
        if (sizes[i] == 464)
            CHECK_EQ(s.pad463, 0);      /* version 1: nothing past 424 read */
        CHECK_EQ(s.hsx_net, 0);
        CHECK_EQ(s.hsx_pos, 0);         /* no position to the DMR network */
        CHECK_EQ(s.hsx_rf_modes, 0);
        CHECK_EQ(s.hsx_relay, 0);
        CHECK_EQ(s.hsx_rf_tx, 0);
        CHECK_EQ((int)s.hsx_rx_hz, 0);
        CHECK_EQ(s.hsx_host[0], 0);
        CHECK_EQ(s.hsx_pass[0], 0);
        CHECK_EQ(s.hsx_opts[0], 0);
    }
    /* the hotspot's bytes saved and read back */
    {
        struct settings s;

        restart();
        settings_load();
        settings_get(&s);
        s.hsx_net = 1;
        s.hsx_rf_modes = 0x07;
        s.hsx_relay = 1;
        s.hsx_rx_hz = 446500000;
        s.hsx_tg = 91;
        memcpy(s.hsx_host, "dmr.example.net", 16);
        memcpy(s.hsx_pass, "passw0rd", 9);
        memcpy(s.hsx_opts, "TS2=91;", 8);
        s.hsx_hang_s = 5;
        settings_set(&s);
        CHECK_EQ(settings_save(), 0);
        restart();
        settings_load();
        memset(&s, 0, sizeof s);
        settings_get(&s);
        CHECK_EQ(s.hsx_net, 1);
        CHECK_EQ(s.hsx_rf_modes, 0x07);
        CHECK_EQ(s.hsx_relay, 1);
        CHECK_EQ((int)s.hsx_rx_hz, 446500000);
        CHECK_EQ((int)s.hsx_tg, 91);
        CHECK_STR(s.hsx_host, "dmr.example.net");
        CHECK_STR(s.hsx_pass, "passw0rd");
        CHECK_STR(s.hsx_opts, "TS2=91;");
        CHECK_EQ(s.hsx_hang_s, 5);
    }
}

/* SETTINGS.BIN good at the first read (the counts) and a card error at
 * the second (its data): read_file gave -1 and settings_load copied
 * (size_t)-1 bytes over its struct (review 2026-12-19). The defaults now. */
static void test_second_read_fails(void)
{
    uint32_t s7 = 7, cluster, size;

    restart();
    put_file("SETTINGS.BIN", 5, &s7, 4, 1);
    CHECK_EQ(fat_find_in(ic705_dir, "SETTINGS.BIN", 0, &cluster, &size), 0);
    host_card_fail_read(v.data_lba + (cluster - 2) * v.spc, 2);
    settings_load();
    CHECK(host_card_read_failed());
    CHECK_EQ(starts(), 8);              /* one error: read again (three tries) */
    restart();
    host_card_fail_read(v.data_lba + (cluster - 2) * v.spc, 2);
    host_card_fail_reads(3);
    settings_load();
    CHECK(host_card_read_failed());
    CHECK_EQ(starts(), 1);              /* the defaults' 0, this start counted */
    host_card_fail_read(0, 0);
}

/* SET > Display > Start-up Morse (bytes 728..759, app/startup_cw.h):
 * every older file, int16's layouts and the full 728-byte one included,
 * whatever it holds, does not have the bytes and reads them 0: ON (the
 * default) and the default text; Transmit stays as the file has it (OFF);
 * OFF and a text saved are read back */
static void test_startup_cw_bytes(void)
{
    static const int sizes[] = { 0, 344, 412, 424, 640, 727, 728 };
    struct settings s;
    uint8_t old[728];

    for (int v = 1; v <= 2; v++) {      /* the layout's version: 1 (read to 424), 2 (whole) */
        put_version = v;
        for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
            memset(old, 0xFF, sizeof old);
            old[344] = 0;               /* Transmit as an older file saved it: OFF */
            put_file("SETTINGS.BIN", 2600 + v * 10 + i, old, sizes[i], 1);
            put_file("SETTINGS.BAK", 0, "", 0, 0);
            restart();
            settings_load();
            settings_get(&s);
            CHECK_EQ(s.startup_cw, 0);
            for (int b = 0; b < (int)sizeof s.startup_cw_text; b++)
                CHECK_EQ(s.startup_cw_text[b], 0);
            CHECK_EQ(s.tx_enable, 0);
            if (sizes[i] == 728)
                CHECK_EQ(s.kmem_cut, v == 2 ? 0xFF : 0);    /* version 2: the file's own last byte, read */
        }
    }
    put_version = 1;
    /* a new card: the defaults, ON */
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.startup_cw, 0);
    CHECK_EQ(s.startup_cw_text[0], 0);
    /* OFF and a text saved, read back */
    s.startup_cw = 1;
    memcpy(s.startup_cw_text, "HO HO HO DE K1ABC", 17);
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    CHECK(from >= 0);
    settings_get(&s);
    CHECK_EQ(s.startup_cw, 1);
    CHECK_STR(s.startup_cw_text, "HO HO HO DE K1ABC");
    CHECK_EQ(s.tx_enable, 0);
}

/* One call for everything (byte 862, dv_call_own): DV My Station's call
 * (my_call, read by every DV mode) follows SET > My Station's call
 * (ft8_call) until the operator sets a DV call of their own, then follows
 * again when it is cleared. An older file's distinct DV call is kept. */
static void test_dv_call(void)
{
    struct settings s;

    /* fresh card: following, both calls empty (empty My Station) */
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.dv_call_own, 0);
    CHECK_EQ(s.my_call[0], 0);

    /* follow: setting My Station's call sets the DV call to match */
    memset(s.ft8_call, 0, sizeof s.ft8_call);
    memcpy(s.ft8_call, "W1BAW", 5);
    settings_set(&s);
    settings_get(&s);
    CHECK_EQ(s.dv_call_own, 0);
    CHECK_STR(s.my_call, "W1BAW");

    /* it keeps following when My Station's call changes */
    memset(s.ft8_call, 0, sizeof s.ft8_call);
    memcpy(s.ft8_call, "K1XYZ", 5);
    settings_set(&s);
    settings_get(&s);
    CHECK_STR(s.my_call, "K1XYZ");

    /* a My Station call too long for a DV call (over 8) leaves none */
    memset(s.ft8_call, 0, sizeof s.ft8_call);
    memcpy(s.ft8_call, "VE3/K1XYZ/P", 11);
    settings_set(&s);
    settings_get(&s);
    CHECK_EQ(s.my_call[0], 0);
    memset(s.ft8_call, 0, sizeof s.ft8_call);
    memcpy(s.ft8_call, "K1XYZ", 5);
    settings_set(&s);

    /* edit: an own DV call is kept and does not follow My Station */
    settings_get(&s);
    s.dv_call_own = 1;
    memset(s.my_call, 0, sizeof s.my_call);
    memcpy(s.my_call, "N0CALL", 6);
    settings_set(&s);
    settings_get(&s);
    CHECK_EQ(s.dv_call_own, 1);
    CHECK_STR(s.my_call, "N0CALL");
    memset(s.ft8_call, 0, sizeof s.ft8_call);
    memcpy(s.ft8_call, "W2AAA", 5);
    settings_set(&s);
    settings_get(&s);
    CHECK_STR(s.my_call, "N0CALL");    /* unchanged: the operator's own */

    /* an own call that happens to equal My Station's is still own */
    settings_get(&s);
    s.dv_call_own = 1;
    memset(s.my_call, 0, sizeof s.my_call);
    memcpy(s.my_call, "W2AAA", 5);     /* == ft8_call */
    settings_set(&s);
    memset(s.ft8_call, 0, sizeof s.ft8_call);
    memcpy(s.ft8_call, "K9QQQ", 5);
    settings_set(&s);
    settings_get(&s);
    CHECK_EQ(s.dv_call_own, 1);
    CHECK_STR(s.my_call, "W2AAA");     /* did not follow the change */

    /* an own call saved and read back stays own (the stored flag, not
     * re-derived from the calls matching or not) */
    CHECK_EQ(settings_save(), 0);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.dv_call_own, 1);
    CHECK_STR(s.my_call, "W2AAA");
    CHECK_STR(s.ft8_call, "K9QQQ");

    /* clear: an empty DV call follows My Station again */
    settings_get(&s);
    s.dv_call_own = 0;
    memset(s.my_call, 0, sizeof s.my_call);
    settings_set(&s);
    settings_get(&s);
    CHECK_EQ(s.dv_call_own, 0);
    CHECK_STR(s.my_call, "K9QQQ");     /* My Station's call */

    /* an own DV call with no My Station call is kept (empty My Station) */
    settings_get(&s);
    memset(s.ft8_call, 0, sizeof s.ft8_call);
    s.dv_call_own = 1;
    memset(s.my_call, 0, sizeof s.my_call);
    memcpy(s.my_call, "N0CALL", 6);
    settings_set(&s);
    settings_get(&s);
    CHECK_STR(s.my_call, "N0CALL");

    /* an older file (no dv_call_own byte): a DV call different from My
     * Station's was the operator's own, so it is kept */
    {
        static uint8_t old[sizeof(struct settings)];
        struct settings f;

        memset(&f, 0, sizeof f);
        memcpy(f.ft8_call, "W1BAW", 5);
        memcpy(f.my_call, "N0CALL", 6);
        memcpy(old, &f, sizeof f);
        put_version = 3;
        put_file("SETTINGS.BIN", 3000, old, 862, 1);   /* no byte 862 */
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.dv_call_own, 1);
        CHECK_STR(s.my_call, "N0CALL");

        /* a DV call equal to My Station's counts as following */
        memset(&f, 0, sizeof f);
        memcpy(f.ft8_call, "W1BAW", 5);
        memcpy(f.my_call, "W1BAW", 5);
        memcpy(old, &f, sizeof f);
        put_file("SETTINGS.BIN", 3001, old, 862, 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.dv_call_own, 0);
        CHECK_STR(s.my_call, "W1BAW");

        /* no DV call in the old file: it follows My Station */
        memset(&f, 0, sizeof f);
        memcpy(f.ft8_call, "W1BAW", 5);
        memcpy(old, &f, sizeof f);
        put_file("SETTINGS.BIN", 3002, old, 862, 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.dv_call_own, 0);
        CHECK_STR(s.my_call, "W1BAW");

        /* a full older file with byte 862 padding 0 and a distinct DV call
         * is still read as the operator's own */
        memset(&f, 0, sizeof f);
        memcpy(f.ft8_call, "W1BAW", 5);
        memcpy(f.my_call, "N0CALL", 6);
        f.dv_call_own = 0;              /* the byte was padding before */
        memcpy(old, &f, sizeof f);
        put_file("SETTINGS.BIN", 3003, old, sizeof f, 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.dv_call_own, 1);
        CHECK_STR(s.my_call, "N0CALL");
    }
    put_version = 1;
    make_card();
}

/* settings_read / SETTINGS_FIELD and settings_update (ramfree, 2026-12-23):
 * the pages' one-field reads and read-modify-writes without a whole struct
 * settings. A read gives what settings_get gives, the bytes past the struct
 * never; an update that changes nothing writes nothing, one that changes a
 * field is saved after the delay as settings_set's change is and reads back
 * after a restart; the DV call follows after it as after settings_set; and
 * while the copy is held the update is not even called, as settings_set
 * takes nothing then */
static int calls;

static int set_fd(struct settings *s, void *arg)
{
    const uint32_t *v = arg;

    calls++;
    if (s->fd_node == 7 && s->fd_last == *v)
        return 0;
    s->fd_node = 7;
    s->fd_last = *v;
    return 1;
}

static int set_ft8_call(struct settings *s, void *arg)
{
    calls++;
    memcpy(s->ft8_call, arg, sizeof s->ft8_call);
    return 1;
}

/* the settings file is shared by ShackBox and its card apps, not all of one
 * age: fields a newer one added at the end are kept by an older one's save
 * (each of the two files, the copy, and a load of it), never read by it */
static void test_newer_tail(void)
{
    static uint8_t d[sizeof(struct settings) + 24];
    static uint8_t old[sizeof(struct settings) + 24];
    uint32_t cluster, size;
    int big = sizeof d + HEADER <= sizeof buf ? (int)sizeof d : (int)(sizeof buf - HEADER);
    int more = big - (int)sizeof(struct settings), missing;
    struct settings s;

    CHECK(more > 0);
    restart();
    memcpy(d, &now, sizeof now);
    for (int i = 0; i < more; i++)
        d[sizeof(struct settings) + i] = (uint8_t)(0xA1 + i);
    put_version = VERSION;
    put_file("SETTINGS.BIN", 30, d, big, 1);
    restart();
    settings_load();
    for (int k = 0; k < 3; k++) {       /* BAK, BIN, BAK: every one whole */
        CHECK_EQ(settings_save(), 0);
        CHECK_EQ(fat_find_in(ic705_dir, k & 1 ? "SETTINGS.BIN" : "SETTINGS.BAK", 0, &cluster, &size), 0);
        CHECK_EQ((int)size, HEADER + big);
        CHECK_EQ(read_file(!(k & 1), &missing), big);
        CHECK(!memcmp(buf + HEADER + sizeof s, d + sizeof s, (size_t)more));
        restart();
        settings_load();
    }
    CHECK_EQ(settings_copy_save(), 0);
    /* an older, shorter file is the newest now: nothing made up after it */
    memcpy(old, &now, sizeof now);
    put_file("SETTINGS.BIN", 90, old, sizeof now, 1);
    restart();
    settings_load();
    CHECK_EQ(settings_save(), 0);
    CHECK_EQ(fat_find_in(ic705_dir, "SETTINGS.BAK", 0, &cluster, &size), 0);
    CHECK_EQ((int)size, HEADER + 972);  /* the jobs' block all 0: not written (test_job_block) */
    /* the copy brings its own back */
    CHECK_EQ(settings_copy_load(), 0);
    CHECK_EQ(read_file(from, &missing), big);
    CHECK(!memcmp(buf + HEADER + sizeof s, d + sizeof s, (size_t)more));
    put_version = 1;
}

/* the block kept for the jobs of docs/cloud/RC1_JOBS.md, 972..1035: 16
 * lines of 4 bytes. 0 from every shorter file and copy; any value in it is
 * harmless and kept; and while it is 0 from some line on, the file ends
 * there, so beta.2..4 (buffer 1024) and what they wrote stay usable */
static void test_job_block(void)
{
    enum { AT = 972, N = 16, OLD_BUF = 1024 };
    static const int sizes[] = { 728, 864, 940, 971, 972, 973, 976, 1000, 1032 };
    static uint8_t d[sizeof(struct settings)], copy[sizeof(struct settings)];
    uint32_t cluster, size;
    struct settings s;
    int missing;

#define AT_JOB(n) \
    CHECK_EQ((int)offsetof(struct settings, pad_j##n), AT + 4 * (1##n - 101)); \
    CHECK_EQ((int)sizeof ((struct settings *)0)->pad_j##n, 4)
    /* a job puts its own fields' checks in place of its line */
    /* job 01's line: the meters' peak and the beeps (app/beep.h) */
    CHECK_EQ((int)offsetof(struct settings, meter_hold_off), AT);
    CHECK_EQ((int)offsetof(struct settings, beep_level), AT + 1);
    CHECK_EQ((int)offsetof(struct settings, standby_beep), AT + 2);
    CHECK_EQ((int)offsetof(struct settings, needle_meter), AT + 3);
    CHECK_EQ((int)offsetof(struct settings, vfo_b_hz), AT + 4);         /* jobs 02 and 03's lines: VFO B */
    CHECK_EQ((int)offsetof(struct settings, vfo_b_mode), AT + 8);
    CHECK_EQ((int)offsetof(struct settings, vfo_sel), AT + 9);
    CHECK_EQ((int)offsetof(struct settings, dprs_tx), AT + 10);         /* app/dprs_tx.h */
    CHECK_EQ((int)offsetof(struct settings, pad_j03r), AT + 11);
    /* job 04 (app/lookup_net.h) took its line: LOOK UP online */
    CHECK_EQ((int)offsetof(struct settings, lookup_on), AT + 12);
    CHECK_EQ((int)offsetof(struct settings, pad_j04r), AT + 13);
    CHECK_EQ((int)sizeof ((struct settings *)0)->pad_j04r, 3);
    /* job 05 (app/dvref_cfg.h) took its line: the DVRef refresh */
    CHECK_EQ((int)offsetof(struct settings, dvref_auto), AT + 16);
    CHECK_EQ((int)offsetof(struct settings, dvref_lists), AT + 17);
    CHECK_EQ((int)offsetof(struct settings, pad_j05r), AT + 18);
    CHECK_EQ((int)sizeof ((struct settings *)0)->pad_j05r, 2);
    /* jobs 06 and 07's lines: SCOPE SET (ui/scope_look.h) */
    CHECK_EQ((int)offsetof(struct settings, scope_look), AT + 20);
    CHECK_EQ((int)sizeof ((struct settings *)0)->scope_look, 7);
    CHECK_EQ((int)offsetof(struct settings, split_xband), AT + 27);
    CHECK_EQ((int)offsetof(struct settings, batt_pack), AT + 28);
    /* job 09's line: the FILTERS page's (app/rx_filter.h) */
    CHECK_EQ((int)offsetof(struct settings, rxf_notch), AT + 32);
    CHECK_EQ((int)offsetof(struct settings, rxf_flags), AT + 33);
    CHECK_EQ((int)offsetof(struct settings, rxf_tone), AT + 34);
    CHECK_EQ((int)offsetof(struct settings, pad_j09r), AT + 35);
    /* job 10's line: our WWFF reference (app/dig_cfg.c) */
    CHECK_EQ((int)offsetof(struct settings, wwff_ref), AT + 36);
    /* job 11 (app/aprs_map_card.c) took its line: the map behind the radar */
    CHECK_EQ((int)offsetof(struct settings, aprs_map), AT + 40);
    CHECK_EQ((int)offsetof(struct settings, pad_j11r), AT + 41);
    CHECK_EQ((int)sizeof ((struct settings *)0)->pad_j11r, 3);
    AT_JOB(12);
    /* job 13 (app/mic_eq.c) took its line: the microphone equalizer */
    CHECK_EQ((int)offsetof(struct settings, mic_eq), AT + 48);
    CHECK_EQ((int)offsetof(struct settings, mod_in), AT + 49);  /* MOD Input (drivers/mod_in.h) */
    CHECK_EQ((int)offsetof(struct settings, pad_j13r), AT + 50);
    CHECK_EQ((int)sizeof ((struct settings *)0)->pad_j13r, 2);
    /* job 14's line: 4 m Transmit (drivers/tx_guard.h tx_guard_set_4m) */
    CHECK_EQ((int)offsetof(struct settings, m4_on), AT + 52);
    CHECK_EQ((int)offsetof(struct settings, upd_beta), AT + 53);
    CHECK_EQ((int)offsetof(struct settings, wspr_hop), AT + 54);
    CHECK_EQ((int)sizeof ((struct settings *)0)->wspr_hop, 2);
    AT_JOB(15);
    CHECK_EQ((int)offsetof(struct settings, tx_delay), AT + 4 * 15);    /* job 16: TX Delay */
    CHECK_EQ((int)sizeof ((struct settings *)0)->tx_delay, 3);
    CHECK_EQ((int)offsetof(struct settings, us_class), AT + 4 * 15 + 3);
    CHECK_EQ((int)sizeof ((struct settings *)0)->us_class, 1);
#undef AT_JOB
    CHECK_EQ((int)offsetof(struct settings, pad942), 942);      /* still free */
    CHECK_EQ((int)sizeof ((struct settings *)0)->pad942, 2);
    CHECK_EQ((int)offsetof(struct settings, tuner_type), 930);
    put_version = 3;
    /* every shorter file, and a copy of its size, with 0xFF to its own end:
       0 past it, also over a block in force */
    for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; i++)
        for (int by_copy = 0; by_copy < 2; by_copy++) {
            memset(d, 0, sizeof d);
            for (int k = AT; k < sizes[i]; k++)
                d[k] = 0xFF;
            make_card();
            restart();
            if (!by_copy) {
                put_file("SETTINGS.BIN", 40, d, sizes[i], 1);
                settings_load();
            } else {
                settings_load();
                settings_get(&s);
                memset((uint8_t *)&s + AT, 0x77, sizeof s - AT);
                settings_set(&s);
                put_file(SETTINGS_COPY, 40, d, sizes[i], 1);
                CHECK_EQ(settings_copy_load(), 0);
            }
            settings_get(&s);
            for (int k = AT; k < (int)sizeof s; k++)
                CHECK_EQ(((const uint8_t *)&s)[k], k < sizes[i] ? 0xFF : by_copy && sizes[i] < AT ? 0x77 : 0);
            CHECK_EQ(s.tx_enable | s.web_ptt, 0);
            CHECK_EQ(s.tx_max_pct, sizes[i] == 864);     /* beta.0's 0 is 1 % */
        }
    /* the last line in use @last (0 none): the file ends after it, both
       files and the copy; what is in it comes back, damaged or not */
    for (int last = 0; last <= N; last++)
        for (int v = 1; v < 256; v += 127) {
            make_card();
            restart();
            settings_load();
            settings_get(&s);
            s.af = 0x42;
            if (last)
                ((uint8_t *)&s)[AT + 4 * last - 1 - v % 4] = (uint8_t)v;
            memcpy(copy, &s, sizeof s);
            settings_set(&s);
            CHECK_EQ(settings_save(), 0);
            CHECK_EQ(settings_save(), 0);
            CHECK_EQ(settings_copy_save(), 0);
            for (int k = 0; k < 3; k++) {
                CHECK_EQ(fat_find_in(ic705_dir, k == 2 ? SETTINGS_COPY : both[k], 0, &cluster, &size), 0);
                CHECK_EQ((int)size, HEADER + AT + 4 * last);
                if (last <= 8)
                    CHECK(size <= OLD_BUF);         /* beta.2..4 read it whole */
            }
            restart();
            settings_load();
            settings_get(&s);
            s.starts--;                 /* this start's */
            CHECK(!memcmp(&s, copy, sizeof s));
            /* the copy over a full block: the block as it was when copied */
            memset((uint8_t *)&s + AT, 0x77, sizeof s - AT);
            settings_set(&s);
            CHECK_EQ(settings_copy_load(), 0);
            settings_get(&s);
            CHECK(!memcmp((uint8_t *)&s + AT, copy + AT, sizeof s - AT));
            CHECK_EQ(read_file(from, &missing), AT + 4 * last);
        }
    put_version = 1;
}

/* an app going back (apps/kit): a change not yet written is, and nothing
 * is written without one */
static void test_flush(void)
{
    struct settings s;
    uint32_t n;

    restart();
    CHECK_EQ(settings_flush(), 0);              /* the card not read yet: nothing to do */
    settings_load();
    CHECK_EQ(settings_flush(), 0);
    CHECK_EQ(counts[0] + counts[1], 0);
    settings_get(&s);
    s.fd_node = 7;
    settings_set(&s);
    CHECK_EQ(settings_flush(), 0);
    n = counts[0] + counts[1];
    CHECK_EQ(n, 1);
    CHECK_EQ(settings_flush(), 0);              /* written: not again */
    CHECK_EQ(counts[0] + counts[1], n);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.fd_node, 7);
}

static void test_field_access(void)
{
    struct settings s, g;
    uint8_t node = 0xEE, fpga = 0xEE;
    char call[sizeof s.ft8_call], grid[sizeof s.ft8_grid];
    uint8_t tail[8];
    uint32_t v = 1234;
    static const char k1abc[12] = "K1ABC";

    restart();
    settings_load();
    host_rtos_ticks = 1000;
    settings_get(&s);
    s.fd_node = 3;
    s.fd_last = 99;
    memcpy(s.ft8_call, "W1AW", 5);
    memcpy(s.ft8_grid, "FN31", 5);
    settings_set(&s);
    settings_get(&g);
    SETTINGS_FIELD(fd_node, &node);
    SETTINGS_FIELD(fpga_choice, &fpga);
    SETTINGS_FIELD(ft8_call, &call);
    SETTINGS_FIELD(ft8_grid, &grid);
    CHECK_EQ(node, g.fd_node);
    CHECK_EQ(node, 3);
    CHECK_EQ(fpga, g.fpga_choice);
    CHECK(!memcmp(call, g.ft8_call, sizeof call));
    CHECK(!memcmp(grid, g.ft8_grid, sizeof grid));
    {
        uint32_t last = 0;

        settings_read(offsetof(struct settings, fd_last), &last, sizeof last);
        CHECK_EQ(last, 99);
    }
    /* never past the struct: the last bytes only, then nothing */
    memset(tail, 0xA5, sizeof tail);
    settings_read(sizeof(struct settings) - 2, tail, sizeof tail);
    CHECK(!memcmp(tail, (const uint8_t *)&g + sizeof g - 2, 2));
    CHECK_EQ(tail[2], 0xA5);
    memset(tail, 0xA5, sizeof tail);
    settings_read(sizeof(struct settings), tail, sizeof tail);
    CHECK_EQ(tail[0], 0xA5);

    /* saved as settings_set's change is: after the delay, then nothing more */
    host_rtos_ticks = 1000 + 2 * SETTINGS_SAVE_DELAY_MS;
    settings_poll();
    CHECK_EQ(from, 0);
    CHECK_EQ(counts[0], 1);
    calls = 0;
    settings_update(set_fd, &v);
    CHECK_EQ(calls, 1);
    settings_get(&s);
    CHECK_EQ(s.fd_node, 7);
    CHECK_EQ(s.fd_last, 1234);
    g.fd_node = 7;
    g.fd_last = 1234;
    CHECK(!memcmp(&s, &g, sizeof s));   /* those two fields, nothing else */
    host_rtos_ticks += SETTINGS_SAVE_DELAY_MS - 1;
    settings_poll();
    CHECK_EQ(counts[1], 0);             /* not yet */
    host_rtos_ticks++;
    settings_poll();
    CHECK_EQ(counts[1], 2);             /* the other file, counted on */
    settings_update(set_fd, &v);        /* the same again: nothing to save */
    CHECK_EQ(calls, 2);
    host_rtos_ticks += 2 * SETTINGS_SAVE_DELAY_MS;
    settings_poll();
    CHECK_EQ(counts[0], 1);
    CHECK_EQ(counts[1], 2);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.fd_node, 7);
    CHECK_EQ(s.fd_last, 1234);

    /* the DV call follows ft8_call after an update, as after settings_set */
    settings_get(&s);
    CHECK_EQ(s.dv_call_own, 0);
    settings_update(set_ft8_call, (void *)k1abc);
    settings_get(&g);
    memcpy(s.ft8_call, k1abc, sizeof s.ft8_call);
    settings_set(&s);
    settings_get(&s);
    CHECK(!memcmp(&s, &g, sizeof s));
    CHECK(!strcmp(g.my_call, "K1ABC"));

    /* held (the copy loaded): not called, nothing taken */
    held = 1;
    calls = 0;
    v = 777;
    settings_update(set_fd, &v);
    CHECK_EQ(calls, 0);
    settings_get(&s);
    CHECK_EQ(s.fd_last, 1234);
    held = 0;
}

/* the code plug channel the radio is on, its number at 928 and its CRC at
 * 924 (app/cp_tune.h; what it does with them: tests/test_cp_tune.c): 0 from
 * an older file; the file has the operator's own VFO's values, the image of
 * settings_card, never what a channel put in force; a page's settings_set
 * with an older copy, a reset's zeros or a loaded settings copy never
 * changes them, and a copy never has them */
static void own_values(struct settings *s)
{
    s->tone_ctcss = 9;
    s->af = 31;
}

static int cp_put(struct settings *s, void *ctx)
{
    s->cp_ch = *(const uint16_t *)ctx;
    s->cp_crc = s->cp_ch ? 0x01020304 : 0;
    return 1;
}

static int cp_left(struct settings *s, void *ctx)       /* cp_tune.c left(): the operator's own back */
{
    s->tone_ctcss = 9;
    s->dvtx_dmr_cc = 0;
    memset(s->dv_ur, 0, sizeof s->dv_ur);
    return cp_put(s, ctx);
}

static void test_cp_bytes(void)
{
    static uint8_t old[sizeof(struct settings)];
    static const int lens[] = { 876, 900, 960, 972 };
    struct settings s, t;
    uint16_t n = 300;

    for (int k = 0; k < 4; k++) {
        memset(old, 0, sizeof old);
        old[873] = 0x5A;                /* Heard Map ON in it */
        if (lens[k] >= 960) {
            old[933] = LANG_SAVED_CARD;
            old[934] = 0xB2;            /* Sleep: 2 min */
            old[939] = SETUP_DONE_SAVED;
        }
        put_version = 3;
        put_file("SETTINGS.BIN", 2600 + k, old, lens[k], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        CHECK(from >= 0);
        settings_get(&s);
        CHECK_EQ(s.heard, 0x5A);
        CHECK_EQ(cp_words(&s), 0);
        CHECK_EQ(s.setup_done, lens[k] >= 960 ? SETUP_DONE_SAVED : 0);
        CHECK_EQ(s.lang_card, lens[k] >= 960 ? LANG_SAVED_CARD : 0);
        CHECK_EQ(s.sleep_code, lens[k] >= 960 ? 0xB2 : 0);
        CHECK_EQ(s.tx_enable | s.tx_max_pct | s.web_ptt, 0);
    }
    s.tone_ctcss = 20;                  /* the channel's, in force */
    s.af = 77;
    settings_set(&s);
    settings_update(cp_put, &n);        /* on channel 300 */
    settings_card = own_values;
    settings_get(&t);
    CHECK_EQ(t.tone_ctcss, 20);
    CHECK_EQ(t.cp_ch, 300);
    CHECK_EQ(settings_save(), 0);
    CHECK_EQ(settings_copy_save(), 0);
    {
        int missing;

        CHECK(read_named(SETTINGS_COPY, &missing) > 0);
        memcpy(&t, buf + HEADER, sizeof t);     /* the copy: the operator's own as well */
        CHECK_EQ(t.tone_ctcss, 9);
        CHECK_EQ(t.af, 31);
    }
    settings_get(&t);
    CHECK_EQ(t.tone_ctcss, 20);         /* only the file */
    CHECK_EQ(t.af, 77);
    settings_card = 0;
    restart();
    settings_load();
    settings_get(&t);
    CHECK_EQ(t.tone_ctcss, 9);
    CHECK_EQ(t.af, 31);
    CHECK_EQ(t.cp_ch, 300);
    CHECK_EQ(t.cp_crc, 0x01020304);
    CHECK_EQ(((const uint8_t *)&t)[924], 0x04);
    CHECK_EQ(((const uint8_t *)&t)[928], 300 & 0xFF);
    CHECK_EQ(((const uint8_t *)&t)[929], 300 >> 8);
    CHECK_EQ(t.lang_card, LANG_SAVED_CARD);
    CHECK_EQ(t.sleep_code, 0xB2);
    CHECK_EQ(t.setup_done, SETUP_DONE_SAVED);
    CHECK_EQ(t.tx_enable | t.tx_max_pct | t.web_ptt, 0);
    s.af = 78;                          /* @s: a copy from before the channel */
    CHECK_EQ(s.cp_ch, 0);
    settings_set(&s);
    settings_get(&t);
    CHECK_EQ(t.af, 78);                 /* the page's own change taken */
    CHECK_EQ(t.cp_ch, 300);             /* the channel as it is */
    CHECK_EQ(t.cp_crc, 0x01020304);
    CHECK_EQ(s.tone_ctcss, 20);         /* what a pick sets: the pick's, not the older copy's */
    CHECK_EQ(t.tone_ctcss, 9);
    t.tone_ctcss = 21;                  /* by hand on the channel, a copy from it: taken */
    t.dvtx_dmr_cc = 5;
    memcpy(t.dv_ur, "Q1AAA   ", 8);
    settings_set(&t);
    settings_get(&t);
    CHECK_EQ(t.tone_ctcss, 21);
    t.cp_crc = 0x55;                    /* the same number, picked from an older code plug: not its CRC */
    settings_set(&t);
    settings_get(&t);
    CHECK_EQ(t.cp_ch, 300);
    CHECK_EQ(t.cp_crc, 0x01020304);
    n = 0;                              /* left since; @t a copy from when on it (a console command's, between
                                           its get and its set): nothing of the channel's comes back */
    settings_update(cp_left, &n);
    t.af = 80;
    settings_set(&t);
    settings_get(&t);
    CHECK_EQ(cp_words(&t), 0);
    CHECK_EQ(t.tone_ctcss, 9);
    CHECK_EQ(t.dvtx_dmr_cc, 0);
    CHECK_EQ(t.dv_ur[0], 0);
    CHECK_EQ(t.af, 80);                 /* the command's own is saved */
    t.tone_ctcss = 22;                  /* on the VFO, a copy from it: taken */
    t.af = 78;
    settings_set(&t);
    settings_get(&t);
    CHECK_EQ(t.tone_ctcss, 22);
    /* the settings copy (SET > SD Card) saved on the channel: loaded, none */
    n = 300;
    settings_update(cp_put, &n);
    CHECK_EQ(settings_copy_save(), 0);
    {
        int missing;

        CHECK(read_named(SETTINGS_COPY, &missing) > 929);
        for (int k = 924; k < 930; k++)
            CHECK_EQ(buf[HEADER + k], 0);       /* none in the copy itself */
    }
    CHECK_EQ(settings_copy_load(), 0);
    CHECK_EQ(settings_held(), 1);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&t);
    CHECK_EQ(t.af, 78);
    CHECK_EQ(cp_words(&t), 0);
    /* and a copy that has one (a file of the settings copied by hand): none */
    t.af = 79;
    t.cp_ch = 300;
    t.cp_crc = 0x01020304;
    put_version = VERSION;
    put_file(SETTINGS_COPY, 1, &t, sizeof t, 1);
    CHECK_EQ(settings_copy_load(), 0);
    restart();
    settings_load();
    settings_get(&t);
    CHECK_EQ(t.af, 79);
    CHECK_EQ(cp_words(&t), 0);
}

/* The setup wizard's byte 939 (setup_done, app/setup_wiz.h): taken from
 * the end of the free range 900..939, so the bytes from 900 stay free for
 * the branch that takes them (dsbsq). Every file before it (shorter, or
 * 940 and 972 bytes with 0 there), a reset and any other value read "not
 * seen" (the wizard shown once); exactly SETUP_DONE_SAVED (0x5A) saved
 * reads back seen, its neighbours untouched; Transmit stays OFF
 * throughout. settings_ready(): 0 until settings_load has read the card,
 * 1 after (the wizard waits for it). */
static void test_setup_done_byte(void)
{
    static uint8_t old[sizeof(struct settings)];
    static const int sizes[] = { 728, 899, 900, 939, 940, 972 };
    struct settings s;

    for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        memset(old, 0, sizeof old);
        for (int k = 900; k < sizes[i] && k < 939; k++)
            old[k] = 1;                 /* another branch's bytes in 900..938 */
        put_version = 3;
        put_file("SETTINGS.BIN", 2700 + (int)i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        CHECK_EQ(settings_ready(), 0);
        settings_load();
        CHECK_EQ(settings_ready(), 1);
        CHECK(from >= 0);
        settings_get(&s);
        CHECK(s.setup_done != SETUP_DONE_SAVED);
        CHECK_EQ(s.setup_done, 0);
        CHECK_EQ(s.tx_enable, 0);
    }
    /* a byte there that is not exactly 0x5A: not seen either */
    memset(old, 0, sizeof old);
    old[939] = 1;
    put_file("SETTINGS.BIN", 2800, old, sizeof old, 1);
    restart();
    settings_load();
    settings_get(&s);
    CHECK(s.setup_done != SETUP_DONE_SAVED);
    /* a reset: not seen; seen saved and read back, neighbours untouched */
    put_version = 1;
    make_card();
    restart();
    CHECK_EQ(settings_ready(), 0);
    settings_load();
    CHECK_EQ(settings_ready(), 1);
    settings_get(&s);
    CHECK_EQ(s.setup_done, 0);
    s.setup_done = SETUP_DONE_SAVED;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.setup_done, SETUP_DONE_SAVED);
    CHECK_EQ(cp_words(&s), 0);
    CHECK_EQ(s.dtx_on | s.split_on | s.vox_gain | s.vox_anti | s.vox_delay | s.pad899, 0);
    CHECK_EQ(s.tx_enable | s.tx_max_pct | s.web_ptt, 0);
}

/* SET > Function's power save bytes 934..938 (app/sleep.h): taken from the end of
 * the free range, next to the setup wizard's 939, so 900..933 stay free
 * for the branch that takes them (dsbsq). Every file before them is
 * shorter or has 0 there, so they read 0 (sleep_cfg_load: all OFF); each
 * saved and read back; the free bytes, the wizard's byte and Transmit
 * untouched */
static void test_sleep_bytes(void)
{
    static uint8_t old[sizeof(struct settings)];
    static const int sizes[] = { 728, 900, 934, 939, 940, 972 };
    struct settings s;

    CHECK(offsetof(struct settings, tuner_power) + 1 == offsetof(struct settings, call_alert));
    CHECK(offsetof(struct settings, call_alert) + 1 == offsetof(struct settings, lang_card));
    CHECK(offsetof(struct settings, lang_card) + 1 == offsetof(struct settings, sleep_code));
    CHECK(offsetof(struct settings, nap_gps) + 1 == offsetof(struct settings, setup_done));
    for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        memset(old, 0, sizeof old);
        put_version = 3;
        put_file("SETTINGS.BIN", 2900 + (int)i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK_EQ(s.sleep_code | s.dim_code | s.nap_wifi | s.nap_bt | s.nap_gps, 0);
        CHECK_EQ(s.tx_enable, 0);
    }
    put_version = 1;
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.sleep_code | s.dim_code | s.nap_wifi | s.nap_bt | s.nap_gps, 0);   /* a reset: OFF */
    s.sleep_code = 0xB3;
    s.dim_code = 0xD2;
    s.nap_wifi = 0x5A;
    s.nap_bt = 0x5A;
    s.nap_gps = 0x5A;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.sleep_code, 0xB3);
    CHECK_EQ(s.dim_code, 0xD2);
    CHECK_EQ(s.nap_wifi & s.nap_bt & s.nap_gps, 0x5A);
    CHECK_EQ(cp_words(&s), 0);
    CHECK_EQ(s.lang_card | s.setup_done | s.dtx_on | s.vox_gain | s.pad899, 0);
    CHECK_EQ(s.tx_enable | s.tx_max_pct | s.web_ptt, 0);
}

/* SET > Display > Language's byte 933 (lang_card, app/lang_card.h):
 * taken from the end of the free range 900..938, below the sleep
 * branch's 934..938. Every file before it (shorter, or longer with 0
 * there), a reset, another branch's byte and any value but exactly
 * LANG_SAVED_CARD (0x5A) read English; the card's language saved reads
 * back, its neighbours untouched; Transmit stays OFF throughout. */
static void test_lang_byte(void)
{
    static uint8_t old[sizeof(struct settings)];
    static const int sizes[] = { 728, 900, 933, 934, 939, 972 };
    struct settings s;

    for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        memset(old, 0, sizeof old);
        put_version = 3;
        put_file("SETTINGS.BIN", 2900 + (int)i, old, sizes[i], 1);
        put_file("SETTINGS.BAK", 0, "", 0, 0);
        restart();
        settings_load();
        settings_get(&s);
        CHECK(s.lang_card != LANG_SAVED_CARD);
        CHECK_EQ(s.tx_enable, 0);
    }
    for (int v = 1; v < 256; v++) {     /* only 0x5A is the card's language */
        if (v == LANG_SAVED_CARD)
            continue;
        memset(old, 0, sizeof old);
        old[933] = (uint8_t)v;
        put_file("SETTINGS.BIN", 3000 + v, old, sizeof old, 1);
        restart();
        settings_load();
        settings_get(&s);
        CHECK(s.lang_card != LANG_SAVED_CARD);
    }
    put_version = 1;
    make_card();
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.lang_card, 0);           /* a reset: English */
    s.lang_card = LANG_SAVED_CARD;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.lang_card, LANG_SAVED_CARD);
    CHECK_EQ(cp_words(&s), 0);
    CHECK_EQ(s.sleep_code | s.dim_code | s.nap_wifi | s.nap_bt | s.nap_gps, 0);   /* the sleep branch's 934..938 */
    CHECK_EQ(s.setup_done | s.tx_enable, 0);
}

/* A card from Open705 (or its Sebradio fork): the same names, mark and
 * version 1, but its own fields from byte 130 on. Its call, IDs and keyer
 * are kept, the rest is at the defaults: no field of ours reads a byte
 * that means something else there. */
static void test_open705_file(void)
{
    static const int sizes[] = { 156, 212, 216, 224, 240, 260, 292, 312, 316, 332 };

    for (int call = 0; call < 2; call++)
        for (int k = 0; k < (int)(sizeof sizes / sizeof sizes[0]); k++) {
            static uint8_t old[332];
            struct settings s, d;
            int n = sizes[k];

            if (!call && n == 312)
                continue;                       /* nothing in it says whose it is: read as ours */
            restart();
            settings_get(&d);
            memset(old, 0, sizeof old);
            old[121] = (uint8_t)-20;            /* shared: the UTC offset */
            if (call) {
                memcpy(old + 130, "K1ABC", 6);
                memcpy(old + 139, "705", 4);
                put_le(old + 144, 1234567, 4);
                put_le(old + 148, 7654321, 4);
                put_le(old + 152, 4321, 2);
                old[154] = 1;                   /* RDS off */
            }
            old[213] = 1;                       /* the keyer: reversed, 3.5, bars */
            old[215] = 1;
            old[217] = 35;
            old[222] = 1;
            memset(old + 256, 2, sizeof old - 256);     /* the fork's: P.AMP by band, offsets, talk groups */
            old[313] = 3;                       /* the fork's CTCSS, TX+RX: our band plan choice */
            put_version = 1;
            put_file("SETTINGS.BIN", 900 + k, old, n, 1);
            put_file("SETTINGS.BAK", 0, "", 0, 0);
            settings_load();
            settings_get(&s);
            CHECK_EQ(s.utc_offset_q, -20);
            CHECK_STR(s.my_call, call ? "K1ABC" : "");
            CHECK_STR(s.my_note, call ? "705" : "");
            CHECK_EQ(s.dmr_id, call ? 1234567u : 0u);
            CHECK_EQ(s.p25_id, call ? 7654321u : 0u);
            CHECK_EQ(s.nxdn_id, call ? 4321 : 0);
            CHECK_EQ(s.rds_off, call);
            CHECK_EQ(s.keyer_saved, n > 213);
            CHECK_EQ(s.key_reverse, n > 215);
            CHECK_EQ(s.key_ratio, n > 217 ? 35 : 0);
            CHECK_EQ(s.batt_bars, n > 222);
            CHECK_EQ(s.tx_region, 0);           /* no band plan chosen */
            CHECK_EQ(s.tx_enable, 0);
            CHECK_STR(s.ft8_call, d.ft8_call);
            CHECK_EQ(s.scope_ref, d.scope_ref);
            CHECK_EQ(s.scope_db_row, d.scope_db_row);
            CHECK_EQ(s.lcd_light, d.lcd_light);
            CHECK_EQ(s.tx_tot_min, d.tx_tot_min);
            CHECK_EQ(s.tx_max_pct, d.tx_max_pct);
            CHECK_EQ(s.comp_on, d.comp_on);
            /* saved as ours, and read back the same */
            CHECK_EQ(settings_save(), 0);
            restart();
            settings_load();
            settings_get(&d);
            CHECK_STR(d.my_call, s.my_call);
            CHECK_EQ(d.dmr_id, s.dmr_id);
            CHECK_EQ(d.tx_region, 0);
        }
    put_version = 1;
}

int main(void)
{
    make_card();
    test_open705_file();
    make_card();
    test_no_card();
    make_card();
    test_in_turn();
    test_damaged();
    test_layouts();
    make_card();
    test_delayed_save();
    make_card();
    test_copy();
    make_card();
    test_not_freed();
    make_card();
    test_transmit_off();
    make_card();
    test_reset();
    make_card();
    test_hw_wdt_off();
    make_card();
    test_replay_len();
    make_card();
    test_scanner_saved();
    make_card();
    test_emg_key();
    make_card();
    test_civ_usb();
    test_usb_audio();
    make_card();
    test_theme();
    make_card();
    test_track();
    make_card();
    test_web_ptt();
    make_card();
    test_needed_bytes();
    test_call_alert_byte();
    test_pic_alert_byte();
    make_card();
    test_tuner_bytes();
    make_card();
    test_fd_last();
    make_card();
    test_pskrep_byte();
    test_rx800_byte();
    test_heard_byte();
    test_vox_bytes();
    test_dup_bytes();
    make_card();
    test_tone_bytes();
    test_fdv_mode_byte();
    make_card();
    test_xitbcl_bytes();
    make_card();
    test_setup_done_byte();
    test_cp_bytes();
    make_card();
    test_lang_byte();
    make_card();
    test_sleep_bytes();
    make_card();
    test_xcode_byte();
    make_card();
    test_comp_on();
    make_card();
    test_keyer_bytes();
    make_card();
    test_dvtx();
    make_card();
    test_hotspot_bytes();
    make_card();
    test_voice_fields();
    make_card();
    test_dig_bytes();
    test_voice2_fields();
    make_card();
    test_startup_cw_bytes();
    make_card();
    test_dig2_bytes();
    test_wx_units_byte();
    make_card();
    test_sharc_rx_bytes();
    make_card();
    test_versions();
    make_card();
    test_dv_call();
    make_card();
    test_second_read_fails();
    make_card();
    test_newer_tail();
    make_card();
    test_job_block();
    make_card();
    test_flush();
    make_card();
    test_field_access();
    return check_done("test_settings");
}
