/* A code plug's receive-only locks and channels on the card
 * (app/cp_state.c) with settings.c and fat.c on a FAT16 card image in RAM,
 * and tx_guard.c deciding the key-ups: ShackBox's start and the app kit's
 * (tx_enable_load_carried). Written as soon as they change, again until
 * the card takes it, all of them back after a start; a file damaged,
 * unreadable, or missing where the settings say one was, unreadable
 * settings with no file, or no card: every key-up refused, and said, until
 * UNLOCK. */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "../fs/fat.c"
#include "fat_fail.h"
#include "../rtos/settings.c"
#include "radio.h"
#include "../drivers/tx_guard.c"
#include "../app/tx_enable.c"
#include "../app/cp_state.c"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

static uint8_t image[16 << 20];         /* mkfs.vfat writes it, 16 MB */
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static uint8_t file[4096] __attribute__((aligned(4)));

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f cps.img; mkfs.vfat -C -F 16 cps.img 16384 >/dev/null") || !(fp = fopen("cps.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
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

static uint32_t tone_id;                /* what an FM key-up sends: any one number */

static int key_at(uint32_t hz, uint32_t tx)
{
    tx_guard_set_dial(hz);
    tx_guard_cp_sends(tone_id);
    return tx_guard_may_key(TXG_SRC_ASKED, tx, RADIO_FM, 0);
}

/* a power-on up to main.c card_ready: 1 every key-up refused */
static int start(void)
{
    struct settings s;
    int r;

    memset(&now, 0, sizeof now);
    from = -1;
    counts[0] = counts[1] = 0;
    loaded = ready = held = dirty = unread = 0;
    cps_loaded = 0;
    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    settings_load();
    settings_get(&s);
    r = cp_state_load(&s);
    tx_guard_set_enabled(1);
    tx_guard_operator();
    return r;
}

static void channel(uint32_t hz, uint32_t tx)
{
    tx_guard_cp_channel(&(struct tx_guard_cp_ch){ hz, tx, tone_id, RADIO_FM });
}

/* the remote task's turns for @ms */
static void turns(uint32_t ms)
{
    for (uint32_t i = 0; i < ms; i += 10) {
        host_rtos_ticks += 10;
        cp_state_poll();
        settings_poll();
    }
}

static uint32_t cluster_of(const char *name, uint32_t *size)
{
    uint32_t cl = 0;

    *size = 0;
    return fat_find_in(ic705_dir, name, 0, &cl, size) ? 0 : cl;
}

/* a new card, nothing on it: nothing refused, nothing written */
static void nothing(void)
{
    uint32_t n;

    CHECK_EQ(start(), 0);
    CHECK_EQ(tx_guard_cp_any(), 0);
    CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_OK);
    turns(10000);
    CHECK_EQ(cluster_of(SDP_CP_STATE, &n), 0);
    CHECK(!cp_state_trouble());
    CHECK_EQ(cp_state_saved(), 1);
}

/* every lock and channel back after a start; on the card in one turn */
static void all_back(void)
{
    uint32_t n;

    start();
    tx_guard_cp_deny(MHZ(146.58), RADIO_FM);
    for (int i = 0; i < TXG_CP_CHANS; i++)
        channel(MHZ(442.0) + (uint32_t)i * 25000u, MHZ(443.6) + (uint32_t)i * 25000u);
    turns(10);
    CHECK(cluster_of(SDP_CP_STATE, &n) != 0);
    CHECK_EQ(n, CPS_SIZE);
    CHECK_EQ(start(), 0);
    CHECK_EQ(key_at(MHZ(146.58), MHZ(146.58)), TXG_CP_RX_ONLY);
    for (int i = 0; i < TXG_CP_CHANS; i++) {
        uint32_t hz = MHZ(442.0) + (uint32_t)i * 25000u;

        CHECK_EQ(key_at(hz, hz + 1600000u), TXG_OK);
        CHECK_EQ(key_at(hz, hz + 5000000u), TXG_CP_RX_ONLY);
    }
}

/* the settings' mark: set with the file's first write, off with nothing left */
static void marked(void)
{
    struct settings s;
    uint32_t lo, hi;

    start();
    while (tx_guard_cp_unlocks(&lo, &hi) != TXG_CP_U_NONE && !tx_guard_cp_unlock(lo, hi))
        ;
    tx_guard_cp_put(&(struct tx_guard_cp_saved){ { 0 }, { { 0 } } });
    turns(10);
    settings_get(&s);
    CHECK_EQ(s.cp_mark, 0);
    tx_guard_cp_deny(MHZ(146.58), RADIO_FM);
    settings_get(&s);
    CHECK_EQ(s.cp_mark, 0);             /* never one without the file */
    turns(10);
    settings_get(&s);
    CHECK_EQ(s.cp_mark, CP_MARK_SAVED);
}

/* a channel's mode is part of what it sends, the codes the same or not */
static void other_mode(void)
{
    start();
    tx_guard_cp_channel(&(struct tx_guard_cp_ch){ MHZ(445.0), MHZ(445.0), 77, RADIO_DMR });
    tx_guard_set_dial(MHZ(445.0));
    tx_guard_cp_sends(77);
    CHECK_EQ(tx_guard_cp_refuses(MHZ(445.0), RADIO_DMR, 0), 0);
    CHECK(tx_guard_cp_refuses(MHZ(445.0), RADIO_P25, 0) != 0);
    CHECK(tx_guard_cp_refuses(MHZ(445.0), RADIO_FM, 0) != 0);
    tx_guard_cp_sends(78);
    CHECK(tx_guard_cp_refuses(MHZ(445.0), RADIO_DMR, 0) != 0);
    tx_guard_cp_put(&(struct tx_guard_cp_saved){ { 0 }, { { 0 } } });
    turns(10);
}

/* a write the card does not take: said once, again every 2 s till it does */
static void retried(void)
{
    uint32_t dir = ic705_dir;

    start();
    turns(10);
    tx_guard_cp_deny(MHZ(147.0), RADIO_FM);
    host_text_clear();
    ic705_dir = 0;                      /* the card does not answer */
    turns(6000);
    CHECK_EQ(cp_state_saved(), 0);
    CHECK(host_text_has("code plug locks: not saved"));
    ic705_dir = dir;
    turns(CP_STATE_RETRY_MS + 10);
    CHECK_EQ(start(), 0);
    CHECK_EQ(key_at(MHZ(147.0), MHZ(147.0)), TXG_CP_RX_ONLY);
    CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_OK);
}

/* the state's file damaged: each way refused, until UNLOCK */
static void damaged(void)
{
    uint32_t cl, n, good_n, lo, hi;
    static uint8_t good[4096] __attribute__((aligned(4)));

    cl = cluster_of(SDP_CP_STATE, &good_n);
    CHECK_EQ(fat_load(cl, good_n, good, sizeof good), 0);
    for (int k = 0; k < 5; k++) {
        memcpy(file, good, sizeof good);
        n = good_n;
        if (k == 0)
            file[40] ^= 1;              /* a lock's bit */
        else if (k == 1)
            n -= 4;                     /* cut short */
        else if (k == 2)
            file[0] ^= 1;               /* another file */
        else if (k == 3)
            n = 1;
        else
            memset(file, 0, n);
        CHECK_EQ(fat_write(ic705_dir, SDP_CP_STATE, file, n, 0x5B87, 0), 0);
        host_text_clear();
        CHECK_EQ(start(), 1);
        CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_CP_RX_ONLY);
        CHECK_EQ(key_at(MHZ(14.2), MHZ(14.2)), TXG_CP_RX_ONLY);
        CHECK(cp_state_trouble() != 0);
        CHECK(host_text_has("every key-up refused"));
        turns(6000);                    /* not written over while nothing changes */
        CHECK(cluster_of(SDP_CP_STATE, &cl) != 0);
        CHECK_EQ(cl, n);
        CHECK_EQ(start(), 1);
    }
    /* an app too, whatever ShackBox carried */
    {
        struct settings s;

        settings_get(&s);
        tx_enable_load_carried(&s, TX_CARRY_ON);
        CHECK_EQ(tx_guard_enabled(), 1);
        CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_CP_RX_ONLY);
    }
    /* UNLOCK: let go, and a good file with nothing in it */
    CHECK_EQ(tx_guard_cp_unlocks(&lo, &hi), TXG_CP_U_ALL);
    CHECK_EQ(tx_guard_cp_unlock(lo, hi), 0);
    turns(10);
    CHECK_EQ(start(), 0);
    CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_OK);
    CHECK(!cp_state_trouble());
    /* the good one back: as it was (a read error that passed) */
    CHECK_EQ(fat_write(ic705_dir, SDP_CP_STATE, good, good_n, 0x5B87, 0), 0);
    CHECK_EQ(start(), 0);
    CHECK_EQ(key_at(MHZ(147.0), MHZ(147.0)), TXG_CP_RX_ONLY);
    CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_OK);
}

/* one read error: read again, nothing refused that was not */
static void read_error(void)
{
    uint32_t n, cl = cluster_of(SDP_CP_STATE, &n), sector = v.data_lba + (cl - 2) * v.spc;

    settings_load();
    host_card_fail_read(sector, 1);
    CHECK_EQ(start(), 0);
    CHECK_EQ(host_card_read_failed(), 1);
    CHECK_EQ(key_at(MHZ(147.0), MHZ(147.0)), TXG_CP_RX_ONLY);
    CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_OK);
    host_card_fail_read(0, 0);
}

/* the file gone: refused where the settings say it held something */
static void missing(void)
{
    struct settings s;
    uint32_t n, dir = ic705_dir;

    start();
    turns(6000);                        /* the mark, in the settings, saved */
    settings_get(&s);
    CHECK_EQ(s.cp_mark, CP_MARK_SAVED);
    CHECK_EQ(fat_delete(ic705_dir, SDP_CP_STATE), 0);
    CHECK_EQ(start(), 1);
    CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_CP_RX_ONLY);
    /* a page's save, a settings copy loaded, a reset's zeros: the mark stays */
    memset(&s, 0, sizeof s);
    s.af = 9;
    settings_set(&s);
    CHECK_EQ(settings_save(), 0);
    CHECK_EQ(start(), 1);
    /* the settings both damaged and no file: not known, refused; with the
     * file, the file's */
    memset(file, 0x55, 600);
    CHECK_EQ(fat_write(ic705_dir, SDP_SETTINGS, file, 600, 0x5B87, 0), 0);
    CHECK_EQ(fat_write(ic705_dir, SDP_SETTINGS_B, file, 600, 0x5B87, 0), 0);
    CHECK_EQ(start(), 1);
    CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_CP_RX_ONLY);
    CHECK_EQ(tx_guard_cp_unlock(0, 0xFFFFFFFFu), 0);
    tx_guard_cp_deny(MHZ(146.58), RADIO_FM);
    turns(10);
    CHECK(cluster_of(SDP_CP_STATE, &n) != 0);
    CHECK_EQ(fat_write(ic705_dir, SDP_SETTINGS, file, 600, 0x5B87, 0), 0);
    CHECK_EQ(fat_write(ic705_dir, SDP_SETTINGS_B, file, 600, 0x5B87, 0), 0);
    CHECK_EQ(start(), 0);
    CHECK_EQ(key_at(MHZ(146.58), MHZ(146.58)), TXG_CP_RX_ONLY);
    CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_OK);
    /* no card */
    ic705_dir = 0;
    CHECK_EQ(start(), 1);
    CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_CP_RX_ONLY);
    ic705_dir = dir;
}

int main(void)
{
    tone_id = 0x80000000u;
    make_card();
    nothing();
    all_back();
    marked();
    other_mode();
    retried();
    damaged();
    read_error();
    missing();
    return check_done("cp_state");
}
