/* test_upgrade: an owner's SETTINGS.BIN, written by each released version
 * (v0.6.0-beta.0, beta.2, beta.3) and by the older int16/int15 layouts,
 * loaded by this (beta.4) code. It proves the data survives the update:
 *
 *   - the common fields (0..863) are read in place, not shifted or given a
 *     surprising value;
 *   - Transmit comes up OFF whatever the file says, and Max TX Power never
 *     rises above the build ceiling;
 *   - no byte an older file holds (or a shorter file lacks) turns on a
 *     transmit or network feature that is OFF by default;
 *   - a damaged, empty, half-written, wrong-version or oversize file falls
 *     back to safe defaults and never crashes;
 *   - the other way (a beta.4 file read by beta.0's smaller struct) is
 *     characterised: what the newer tail holds and what an older reader
 *     would drop.
 *
 * Built on the same harness as test_settings.c (settings.c with fat.c on a
 * FAT16 card image in RAM). It reads settings.c and tx_guard.c but changes
 * neither: a finding in either is reported in docs/cloud/b4-upgrade.md.
 *
 * The on-card format of the other files the firmware keeps (MEMORY.CSV,
 * KEYER.TXT, voice memories, themes, the language file, call/track/scanner
 * logs, HOME.CSV, the packet config) has not changed since v0.6.0-beta.0
 * (git shows the modules unchanged; MEMORY.CSV added one mode name, covered
 * by test_memory), so for those a beta.0 file is byte-for-byte a beta.4
 * file and their own tests already load and fuzz them. The code plug is new
 * in beta.4 (no older file exists). See the report. */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "../fs/fat.c"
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
#include "../drivers/tone_sql.c"
#include "heard.h"
#include "web_ptt.h"
#include "rx800.h"
#include "duplex.h"
#include "txfreq.h"
#include "pskrep.h"

/* the released layouts' data sizes (docs/SETTINGS_MAP.md and the tags) */
#define SZ_BETA0  864           /* v0.6.0-beta.0: version 3, before 864..971 */
#define SZ_BETA2  972           /* v0.6.0-beta.2 and beta.3: the full version 3 */
#define SZ_INT16  728           /* int16: version 2 */
#define SZ_V1KEEP 424           /* the layout every build before int16 shared */

static uint8_t image[16 << 20];                 /* mkfs.vfat writes it, 16 MB */
static uint8_t file[1024] __attribute__((aligned(4)));

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;
    static uint8_t zeros[64 * 512] __attribute__((aligned(4)));

    if (system("rm -f up.img; mkfs.vfat -C -F 16 up.img 16384 >/dev/null") ||
        !(fp = fopen("up.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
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

/* as after a restart: nothing read, the defaults in RAM */
static void restart(void)
{
    static struct settings defaults;
    static int kept;

    if (!kept) {
        defaults = now;
        kept = 1;
    }
    now = defaults;
    loaded = 0;
    from = -1;
    counts[0] = counts[1] = 0;
    more_n = 0;
    dirty = 0;
    held = 0;
    ready = 0;
}

/* a settings file of @version with @n data bytes (@data), good magic/CRC
 * unless @good is 0; the BAK made empty so this one wins */
static void put_file(int version, uint32_t count, const void *data, int n, int good)
{
    memcpy(file, good ? "IC705SET" : "IC705SEX", 8);
    put_le(file + 8, version, 2);
    put_le(file + 10, n, 2);
    put_le(file + 12, count, 4);
    memcpy(file + HEADER, data, n);
    put_le(file + 16, crc32(file + HEADER, n), 4);
    CHECK_EQ(fat_write(ic705_dir, "SETTINGS.BIN", file, HEADER + n, 0x5B87, 0), 0);
    CHECK_EQ(fat_write(ic705_dir, "SETTINGS.BAK", file, HEADER, 0x5B87, 0), 0);  /* bad: header only */
}

static struct settings load_of(int version, const void *data, int n, int good)
{
    struct settings s;

    put_file(version, 100, data, n, good);
    restart();
    settings_load();
    settings_get(&s);
    return s;
}

/* ---- 1: the common fields read in place, not shifted ---- */

/* a beta.0 (864-byte version 3) file with chosen values at known offsets;
 * every value is in range so none is reset. ft8_call/my_call left empty so
 * the DV-call migration does not touch my_call */
static void test_common_fields_in_place(void)
{
    uint8_t d[SZ_BETA0];
    struct settings s;

    memset(d, 0, sizeof d);
    d[offsetof(struct settings, af)] = 0x11;
    d[offsetof(struct settings, rf)] = 0x22;
    d[offsetof(struct settings, sql)] = 0x33;
    d[offsetof(struct settings, rx_saved)] = 1;
    d[offsetof(struct settings, utc_offset_q)] = (uint8_t)-20;   /* UTC-05:00 */
    d[offsetof(struct settings, tx_region)] = 2;                 /* US plan, in range */
    d[offsetof(struct settings, web_ptt)] = WEB_PTT_ON;          /* the user's own, carried */

    s = load_of(3, d, sizeof d, 1);
    CHECK_EQ(s.af, 0x11);
    CHECK_EQ(s.rf, 0x22);
    CHECK_EQ(s.sql, 0x33);
    CHECK_EQ(s.rx_saved, 1);
    CHECK_EQ(s.utc_offset_q, -20);
    CHECK_EQ(s.tx_region, 2);
    CHECK_EQ(s.web_ptt, WEB_PTT_ON);     /* read in place at 399, not shifted */
    CHECK_EQ(s.starts, 1);               /* a start counted, nothing else surprising */

    /* byte 346 was padding in beta.0; beta.4 reads it as Auto TX minutes.
     * A beta.0 file holds 0 there, which is the safe default (10 min), not
     * a surprising value */
    CHECK_EQ(s.tx_auto_min, 0);
    CHECK_EQ(tx_enable_auto_of(s.tx_auto_min), TX_GUARD_AUTO_MIN_DEFAULT);
    /* byte 862 was padding in beta.0; beta.4 reads it as dv_call_own. 0
     * means the DV call follows My Station: the default, not a surprise */
    CHECK_EQ(s.dv_call_own, 0);
}

/* ---- 2: Transmit OFF and the power ceiling, every version ---- */

/* every released and older layout, even with Transmit ON and a high power
 * byte, comes up with Transmit OFF and Max TX Power within [1, ceiling] */
static void test_transmit_off_every_version(void)
{
    static const struct { int ver, n; const char *name; } L[] = {
        { 1, SZ_V1KEEP, "int15 (v1, 424)" },
        { 2, SZ_INT16,  "int16 (v2, 728)" },
        { 3, SZ_BETA0,  "v0.6.0-beta.0 (v3, 864)" },
        { 3, SZ_BETA2,  "v0.6.0-beta.2/3 (v3, 972)" },
    };
    uint8_t d[SZ_BETA2];
    struct settings s;

    for (int i = 0; i < (int)(sizeof L / sizeof L[0]); i++) {
        memset(d, 0, sizeof d);
        d[offsetof(struct settings, tx_enable)] = TXG_ENABLE_ON;     /* "on" in the file */
        d[offsetof(struct settings, tx_max_pct)] = 100;              /* high but legal */
        s = load_of(L[i].ver, d, L[i].n, 1);
        CHECK_EQ(s.tx_enable, TXG_ENABLE_ON);   /* the byte is kept ... */

        tx_guard_init();
        tx_guard_set_enabled(1);                /* as if the last session had it on */
        tx_guard_set_max_power(1);
        tx_enable_load(&s);
        if (tx_guard_enabled())
            printf("  %s: Transmit came up ON\n", L[i].name);
        CHECK_EQ(tx_guard_enabled(), 0);        /* ... but transmit is OFF at power-on */
        CHECK(tx_guard_max_power() >= 1 && tx_guard_max_power() <= 100);
        CHECK(tx_guard_max_power() <= tx_guard_ceiling());
    }
}

/* FINDING (reported, not fixed; tx_guard/settings are do-not-touch): a
 * v0.6.0-beta.0 file written when the owner never opened SET > Function >
 * Max TX Power holds tx_max_pct == 0. beta.0's tx_guard_max_power_of(0)
 * meant 1 % (its TX_GUARD_MAX_POWER_DEFAULT was 1); beta.4's means 100 %.
 * So the 1 % limit the owner had on beta.0 becomes 100 % after the update.
 * Transmit still starts OFF and tx_guard still clamps to the build ceiling,
 * so nothing transmits above spec, but the limit is raised. This test
 * records the current behaviour so a change to it is visible; the proposed
 * migration (treat a 864-byte beta.0 file's 0 as 1 %) is in the report. */
static void test_max_power_beta0_zero(void)
{
    uint8_t d[SZ_BETA0];
    struct settings s;

    memset(d, 0, sizeof d);                      /* tx_max_pct == 0, as beta.0 saved it */
    s = load_of(3, d, sizeof d, 1);
    CHECK_EQ(s.tx_max_pct, 0);
    tx_guard_init();
    tx_enable_load(&s);
    printf("  FINDING: a beta.0 file (tx_max_pct=0) loads Max TX Power %d%% "
           "(beta.0 meant 1%%)\n", tx_guard_max_power());
    /* the safety invariants still hold whatever Bruce decides about the limit */
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK(tx_guard_max_power() <= tx_guard_ceiling());
    /* a beta.0 file that DID hold a chosen limit keeps it exactly */
    memset(d, 0, sizeof d);
    d[offsetof(struct settings, tx_max_pct)] = 1;
    s = load_of(3, d, sizeof d, 1);
    tx_enable_load(&s);
    CHECK_EQ(tx_guard_max_power(), 1);           /* 1 % set on beta.0 survives as 1 % */
    memset(d, 0, sizeof d);
    d[offsetof(struct settings, tx_max_pct)] = 25;
    s = load_of(3, d, sizeof d, 1);
    tx_enable_load(&s);
    CHECK_EQ(tx_guard_max_power(), 25);
}

/* ---- 3: no old/short file turns on a transmit or network feature ---- */

/* the feature bytes that are OFF by default and sit in the tail an older
 * file does not have (>= 864): beta.0 (864), int16 (728) and int15 (424)
 * all lack them, so they must read their safe default whatever junk fills
 * the region the file does have */
static const struct { size_t at; uint8_t on; const char *name; } FEAT[] = {
    { offsetof(struct settings, hsx_xcode), HSX_XCODE_ON, "hotspot XCODE (on-air transcode)" },
    { offsetof(struct settings, rx800_on), RX800_ON, "800 MHz RX" },
    { offsetof(struct settings, heard), HEARD_SAVED_ON, "Heard Map (Wi-Fi fetch)" },
    { offsetof(struct settings, dup_dir), DUP_SAVED_PLUS, "FM/DV duplex" },
    { offsetof(struct settings, dtx_on), TXF_SAVED_ON, "dTX/XIT" },
    { offsetof(struct settings, split_on), TXF_SAVED_ON, "SPLIT" },
    { offsetof(struct settings, bcl_on), TXG_BCL_SAVED_ON, "Busy Lockout" },
};
#define NFEAT (int)(sizeof FEAT / sizeof FEAT[0])

static void check_tail_features_off(const struct settings *s, const char *layout)
{
    for (int k = 0; k < NFEAT; k++) {
        uint8_t v = ((const uint8_t *)s)[FEAT[k].at];

        if (v == FEAT[k].on)
            printf("  %s: %s came up ON (byte %u = 0x%02x)\n",
                   layout, FEAT[k].name, (unsigned)FEAT[k].at, v);
        CHECK(v != FEAT[k].on);
    }
}

static void test_tail_features_default_off(void)
{
    uint8_t d[SZ_BETA2];
    struct settings s;

    /* beta.0 (864): the tail 864..971 is simply not in the file */
    memset(d, 0xAA, SZ_BETA0);           /* junk in everything beta.0 does have */
    d[offsetof(struct settings, tx_region)] = 0;     /* keep tx_region legal (0: radio's own) */
    s = load_of(3, d, SZ_BETA0, 1);
    check_tail_features_off(&s, "beta.0 (864)");

    /* int16 (v2, 728): the version-2 cap already stops at 728 */
    memset(d, 0x5A, SZ_INT16);
    s = load_of(2, d, SZ_INT16, 1);
    check_tail_features_off(&s, "int16 (728)");

    /* a version-1 file (a pre-int16 build or an old test branch) sprayed
     * with the ON magic everywhere: V1_KEEP stops reading at 424, so even
     * the hotspot's own RF-TX/RELAY bytes (464, 466, 467) read OFF */
    memset(d, 0x5A, sizeof d);
    s = load_of(1, d, sizeof d, 1);
    check_tail_features_off(&s, "v1 all-0x5A (cap 424)");
    CHECK(s.hsx_rf_tx != 1);             /* 467 >= 424: dropped by the cap */
    CHECK(s.hsx_relay != 1);             /* 466 >= 424 */
    CHECK_EQ(s.hsx_net, 0);              /* 464 >= 424 */
    CHECK(s.pskrep != PSKREP_SAVED_ON);  /* 861 >= 424 */
    CHECK(s.heard != HEARD_SAVED_ON);    /* 873 >= 424 */
}

/* PSKReporter (byte 861) is inside beta.0's 864 bytes, so it is read; its
 * magic is 2 (ON), every other value OFF, and 0 (the default and every
 * older padding byte) is OFF */
static void test_pskreporter_off(void)
{
    uint8_t d[SZ_BETA0];
    struct settings s;

    memset(d, 0, sizeof d);
    s = load_of(3, d, sizeof d, 1);
    CHECK(s.pskrep != PSKREP_SAVED_ON);  /* 0: OFF */

    d[offsetof(struct settings, pskrep)] = 1;
    s = load_of(3, d, sizeof d, 1);
    CHECK(s.pskrep != PSKREP_SAVED_ON);  /* 1 is not the ON magic: OFF */

    d[offsetof(struct settings, pskrep)] = PSKREP_SAVED_ON;
    s = load_of(3, d, sizeof d, 1);
    CHECK_EQ(s.pskrep, PSKREP_SAVED_ON); /* only an owner who chose it is ON */
}

/* ---- 4: damaged, empty, half-written, wrong version, oversize ---- */

static void test_damaged_and_short(void)
{
    uint8_t d[SZ_BETA2];
    struct settings s;

    /* empty file (0 data bytes): the defaults, no crash */
    s = load_of(3, "", 0, 1);
    CHECK_EQ(s.starts, 1);
    CHECK_EQ(s.tx_enable, 0);

    /* bad magic: ignored, the defaults */
    memset(d, 0xFF, sizeof d);
    d[offsetof(struct settings, tx_enable)] = TXG_ENABLE_ON;
    s = load_of(3, d, sizeof d, 0);
    CHECK_EQ(s.tx_enable, 0);            /* not read: the default */
    CHECK_EQ(s.starts, 1);

    /* good header/CRC but a bad data byte: read_named rejects it on the CRC */
    memset(d, 0, sizeof d);
    d[offsetof(struct settings, tx_enable)] = TXG_ENABLE_ON;
    put_file(3, 200, d, sizeof d, 1);
    file[HEADER + 50] ^= 1;             /* the data no longer fits its CRC */
    CHECK_EQ(fat_write(ic705_dir, "SETTINGS.BIN", file, HEADER + sizeof d, 0x5B87, 0), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.tx_enable, 0);

    /* half-written: the header says 972 but only 500 bytes follow
     * (HEADER + n != size) -> rejected, the defaults */
    memcpy(file, "IC705SET", 8);
    put_le(file + 8, 3, 2);
    put_le(file + 10, sizeof d, 2);     /* claims the full struct */
    put_le(file + 12, 300, 4);
    memset(file + HEADER, 0x5A, 500);
    put_le(file + 16, crc32(file + HEADER, 500), 4);
    CHECK_EQ(fat_write(ic705_dir, "SETTINGS.BIN", file, HEADER + 500, 0x5B87, 0), 0);
    CHECK_EQ(fat_write(ic705_dir, "SETTINGS.BAK", file, HEADER, 0x5B87, 0), 0);
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.starts, 1);              /* no file accepted: the defaults */
    check_tail_features_off(&s, "half-written");

    /* a shorter but self-consistent file (520 bytes of version 3): read as
     * far as it goes, the rest default, no crash, transmit OFF */
    memset(d, 0x5A, 500);
    d[offsetof(struct settings, tx_region)] = 0;
    s = load_of(3, d, 500, 1);
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_enable_load(&s);
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK(tx_guard_max_power() <= tx_guard_ceiling());
    check_tail_features_off(&s, "short 500-byte v3");

    /* oversize (over the 1024-byte buffer): rejected, the defaults */
    memcpy(file, "IC705SET", 8);
    put_le(file + 8, 3, 2);
    put_le(file + 10, 2000, 2);
    put_le(file + 12, 400, 4);
    /* fat_write of 20 + 2000 bytes; read_named sees size > sizeof buf */
    {
        static uint8_t big[20 + 2000];
        memcpy(big, file, HEADER);
        memset(big + HEADER, 0x5A, 2000);
        put_le(big + 16, crc32(big + HEADER, 2000), 4);
        CHECK_EQ(fat_write(ic705_dir, "SETTINGS.BIN", big, sizeof big, 0x5B87, 0), 0);
        CHECK_EQ(fat_write(ic705_dir, "SETTINGS.BAK", big, HEADER, 0x5B87, 0), 0);
    }
    restart();
    settings_load();
    settings_get(&s);
    CHECK_EQ(s.starts, 1);
    CHECK_EQ(s.tx_enable, 0);
}

/* ---- 5: the other way round (a beta.4 file read by beta.0) ---- */

/* beta.0's struct settings is 864 bytes; it reads min(file, 864) and (it
 * has no "more" tail) writes only 864 bytes back. So a beta.4 (972) file
 * read and re-saved by beta.0 keeps 0..863 exactly and drops 864..971: the
 * WFM de-emphasis, NB/NR, hotspot XCODE, FreeDV sub-mode, 800 MHz RX, Heard
 * Map, FM/DV duplex, FM tone squelch, VOX, the card-language flag, the
 * sleep and dim timers, the setup-wizard-seen flag, dTX/SPLIT/Busy Lockout
 * and the D-STAR TX message. This test records that boundary from the live
 * struct: everything the newer tail holds is at or past 864, and nothing a
 * beta.0 reader keeps (0..863) overlaps it. */
static void test_reverse_loss_boundary(void)
{
    static const struct { size_t at; const char *name; } TAIL[] = {
        { offsetof(struct settings, vs_wfm_deemph), "WFM de-emphasis" },
        { offsetof(struct settings, vs_nb_level), "NB level" },
        { offsetof(struct settings, vs_nr_level), "NR level" },
        { offsetof(struct settings, vs_monitor), "TX monitor" },
        { offsetof(struct settings, hsx_xcode), "hotspot XCODE" },
        { offsetof(struct settings, fdv_mode), "FreeDV sub-mode" },
        { offsetof(struct settings, rx800_on), "800 MHz RX" },
        { offsetof(struct settings, heard), "Heard Map" },
        { offsetof(struct settings, dup_dir), "FM/DV duplex" },
        { offsetof(struct settings, tone_mode), "FM tone squelch" },
        { offsetof(struct settings, vox_gain), "VOX" },
        { offsetof(struct settings, lang_card), "card language" },
        { offsetof(struct settings, sleep_code), "sleep timer" },
        { offsetof(struct settings, setup_done), "setup wizard seen" },
        { offsetof(struct settings, dtx_on), "dTX/XIT" },
        { offsetof(struct settings, split_on), "SPLIT" },
        { offsetof(struct settings, bcl_on), "Busy Lockout" },
        { offsetof(struct settings, dstar_tx_msg), "D-STAR TX message" },
    };
    uint8_t d[SZ_BETA2], back[SZ_BETA0];
    struct settings s;

    /* a beta.4 file with a distinctive value in every tail byte */
    memset(d, 0, sizeof d);
    for (int k = 0; k < (int)(sizeof TAIL / sizeof TAIL[0]); k++) {
        CHECK(TAIL[k].at >= SZ_BETA0);           /* every tail field is in 864..971 */
        d[TAIL[k].at] = 0x5A;
    }
    d[offsetof(struct settings, af)] = 0x42;     /* a 0..863 value that must survive */

    /* this (beta.4) code reads the whole 972 and sees the tail */
    s = load_of(3, d, sizeof d, 1);
    CHECK_EQ(((const uint8_t *)&s)[offsetof(struct settings, hsx_xcode)], 0x5A);
    CHECK_EQ(s.af, 0x42);

    /* an older (beta.0) reader keeps only the first 864 bytes */
    memcpy(back, d, SZ_BETA0);
    CHECK_EQ(back[offsetof(struct settings, af)], 0x42);   /* 0..863: kept */
    for (int k = 0; k < (int)(sizeof TAIL / sizeof TAIL[0]); k++)
        CHECK(TAIL[k].at >= (size_t)SZ_BETA0);             /* 864..971: dropped on a beta.0 save */
    printf("  reverse: a beta.0 downgrade keeps bytes 0..863 and drops the "
           "%d newer settings in 864..971 (listed in the report)\n",
           (int)(sizeof TAIL / sizeof TAIL[0]));
}

int main(void)
{
    make_card();
    test_common_fields_in_place();
    make_card();
    test_transmit_off_every_version();
    make_card();
    test_max_power_beta0_zero();
    make_card();
    test_tail_features_default_off();
    make_card();
    test_pskreporter_off();
    make_card();
    test_damaged_and_short();
    make_card();
    test_reverse_loss_boundary();
    return check_done("test_upgrade");
}
