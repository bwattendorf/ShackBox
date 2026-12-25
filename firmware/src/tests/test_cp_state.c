/* A code plug's receive-only locks and channels on the card
 * (app/cp_state.c) with settings.c and fat.c on a FAT16 card image in RAM,
 * and tx_guard.c deciding the key-ups: ShackBox's start and the app kit's
 * (tx_enable_load_carried). Written as soon as they change, again until
 * the card takes it, all of them back after a start; a file damaged,
 * unreadable, or missing where the settings say one was, older than the
 * last change, unreadable settings with no file, or no card: every key-up
 * refused, and said, until UNLOCK; a write the card refuses said until it
 * is there, and at the next start. */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "../fs/fat.c"
#include "fat_fail.h"

/* a write of the one or the other file the card refuses */
static int refuse_locks, refuse_settings;
static int locks_write(uint32_t dir, const char *name, const uint8_t *d, uint32_t n, uint16_t date, uint16_t time)
{
    return refuse_locks ? E_CARD : fat_write(dir, name, d, n, date, time);
}
static int settings_write(uint32_t dir, const char *name, const uint8_t *d, uint32_t n, uint16_t date, uint16_t time)
{
    return refuse_settings ? E_CARD : fat_write(dir, name, d, n, date, time);
}

#define fat_write settings_write
#include "../rtos/settings.c"
#undef fat_write
#include "radio.h"
#include "../drivers/tx_guard.c"
#include "../app/tx_enable.c"
#define fat_write locks_write
#include "../app/cp_state.c"
#undef fat_write

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

static uint8_t image[16 << 20];         /* mkfs.vfat writes it, 16 MB */
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static uint8_t file[32768] __attribute__((aligned(4)));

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
    cp_soon = failing = 0;
    memset(cp_in, 0, sizeof cp_in);
    cps_loaded = cps_failing = 0;
    tx_guard_init();
    tx_guard_set_ptt_lock(0);
    settings_load();
    settings_get(&s);
    r = cp_state_load(&s);
    CHECK_EQ(tx_guard_enabled(), 0);    /* Transmit OFF at every start, whatever the card says */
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

static const struct tx_guard_cp_saved empty;

/* UNLOCK's two touches, at @hz: what it let go */
static int unlock_at(uint32_t hz)
{
    uint32_t lo, hi;
    int what;

    tx_guard_set_dial(hz);
    what = tx_guard_cp_unlocks(&lo, &hi);
    CHECK_EQ(tx_guard_cp_unlock(lo, hi), 0);
    return what;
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
        channel(MHZ(442.0) + (uint32_t)i * 12500u, MHZ(443.6) + (uint32_t)i * 12500u);
    turns(10);
    CHECK(cluster_of(SDP_CP_STATE, &n) != 0);
    CHECK_EQ(n, CPS_SIZE);
    CHECK_EQ(start(), 0);
    CHECK_EQ(key_at(MHZ(146.58), MHZ(146.58)), TXG_CP_RX_ONLY);
    for (int i = 0; i < TXG_CP_CHANS; i++) {
        uint32_t hz = MHZ(442.0) + (uint32_t)i * 12500u;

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
    tx_guard_cp_put(&empty);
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
    tx_guard_cp_put(&empty);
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
    /* a restart while the file is still the one before: the last pick's
     * lock is not in it, so everything refused (A) */
    refuse_locks = 1;
    tx_guard_cp_deny(MHZ(146.58), RADIO_FM);
    turns(100);
    refuse_locks = 0;                   /* the card well again at the start */
    CHECK_EQ(start(), 1);
    CHECK_EQ(key_at(MHZ(146.58), MHZ(146.58)), TXG_CP_RX_ONLY);
    CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_CP_RX_ONLY);
    CHECK_EQ(start(), 1);               /* and every one after it, until UNLOCK */
    CHECK_EQ(unlock_at(MHZ(146.52)), TXG_CP_U_ALL);
    CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_OK);
    CHECK_EQ(key_at(MHZ(147.0), MHZ(147.0)), TXG_CP_RX_ONLY);   /* the one the file has: stays */
    turns(10);
    CHECK_EQ(start(), 0);
    CHECK_EQ(key_at(MHZ(147.0), MHZ(147.0)), TXG_CP_RX_ONLY);
}

/* A: the card refuses CPLOCKS.BIN: said until it is there; the settings
 * refused as well: said, and once either is taken the next start knows */
static void not_taken(void)
{
    struct settings s;

    /* the last test's start refused everything: still so after a restart,
     * a pick's lock saved meanwhile or not */
    tx_guard_cp_deny(MHZ(147.0), RADIO_FM);
    turns(20000);
    CHECK_EQ(start(), 1);
    CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_CP_RX_ONLY);
    CHECK_EQ(unlock_at(MHZ(146.52)), TXG_CP_U_ALL);
    turns(20000);
    CHECK_EQ(start(), 0);
    CHECK_EQ(cp_state_unsaved(), 0);
    /* it goes through later: nothing left of it */
    refuse_locks = 1;
    tx_guard_cp_deny(MHZ(146.61), RADIO_FM);
    turns(20000);
    CHECK_EQ(cp_state_unsaved(), 1);
    tx_guard_cp_deny(MHZ(146.64), RADIO_FM);    /* and one more meanwhile */
    turns(20000);
    CHECK_EQ(cp_state_unsaved(), 1);
    refuse_locks = 0;
    turns(CP_STATE_RETRY_MS + 10);
    CHECK_EQ(cp_state_unsaved(), 0);
    CHECK_EQ(start(), 0);
    CHECK_EQ(key_at(MHZ(146.61), MHZ(146.61)), TXG_CP_RX_ONLY);
    CHECK_EQ(key_at(MHZ(146.64), MHZ(146.64)), TXG_CP_RX_ONLY);
    CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_OK);
    turns(20000);
    CHECK_EQ(start(), 0);
    /* a page's save with an older copy of the settings over it: still known */
    settings_get(&s);
    refuse_locks = 1;
    tx_guard_cp_deny(MHZ(146.67), RADIO_FM);
    turns(10);
    s.af++;
    settings_set(&s);
    turns(20000);
    refuse_locks = 0;
    CHECK_EQ(start(), 1);
    CHECK_EQ(unlock_at(MHZ(146.52)), TXG_CP_U_ALL);
    turns(20000);
    CHECK_EQ(start(), 0);
    /* an UNLOCK that is not there: refused too, not half known */
    refuse_locks = 1;
    CHECK_EQ(unlock_at(MHZ(146.61)), TXG_CP_U_LOCK);
    turns(100);
    refuse_locks = 0;
    CHECK_EQ(start(), 1);
    CHECK_EQ(unlock_at(MHZ(146.52)), TXG_CP_U_ALL);
    turns(20000);
    /* "restart", switching off: cp_state_saved(), then settings_save() */
    refuse_locks = 1;
    tx_guard_cp_deny(MHZ(146.70), RADIO_FM);
    CHECK_EQ(cp_state_saved(), 0);
    CHECK_EQ(settings_save(), 0);
    refuse_locks = 0;
    CHECK_EQ(start(), 1);
    CHECK_EQ(unlock_at(MHZ(146.52)), TXG_CP_U_ALL);
    turns(20000);
    /* neither file taken: said as long as the radio is on; the settings
     * tried again too, so the next start knows once they are taken */
    refuse_locks = refuse_settings = 1;
    tx_guard_cp_deny(MHZ(146.73), RADIO_FM);
    turns(60000);
    CHECK_EQ(cp_state_unsaved(), 1);
    CHECK_EQ(settings_cp_unsaved(), 1);
    refuse_settings = 0;
    turns(SETTINGS_SAVE_DELAY_MS + 10);
    CHECK_EQ(settings_cp_unsaved(), 0);
    CHECK_EQ(cp_state_unsaved(), 1);
    refuse_locks = 0;
    CHECK_EQ(start(), 1);
    CHECK_EQ(unlock_at(MHZ(146.52)), TXG_CP_U_ALL);
    turns(20000);
    /* the first pick ever, no file at all yet, and its write refused */
    make_card();
    CHECK_EQ(start(), 0);
    refuse_locks = 1;
    tx_guard_cp_deny(MHZ(146.58), RADIO_FM);
    turns(100);
    refuse_locks = 0;
    CHECK_EQ(start(), 1);
    CHECK_EQ(key_at(MHZ(146.58), MHZ(146.58)), TXG_CP_RX_ONLY);
    CHECK_EQ(unlock_at(MHZ(146.52)), TXG_CP_U_ALL);
    tx_guard_cp_deny(MHZ(146.64), RADIO_FM);
    turns(20000);
    /* neither, until it is switched off: nothing on the card can say so.
     * What is left is what was there before, and Transmit OFF (start()) */
    refuse_locks = refuse_settings = 1;
    tx_guard_cp_deny(MHZ(146.76), RADIO_FM);
    turns(60000);
    CHECK_EQ(cp_state_unsaved(), 1);
    refuse_locks = refuse_settings = 0;
    CHECK_EQ(start(), 0);
    CHECK_EQ(key_at(MHZ(146.76), MHZ(146.76)), TXG_OK);
    CHECK_EQ(key_at(MHZ(146.64), MHZ(146.64)), TXG_CP_RX_ONLY);
}

/* the file as it is on the card, and put back */
static uint32_t take_file(uint8_t *to, uint32_t room)
{
    uint32_t n, cl = cluster_of(SDP_CP_STATE, &n);

    CHECK_EQ(fat_load(cl, n, to, room), 0);
    return n;
}

/* E: an older CPLOCKS.BIN over a newer one is refused; the power going
 * between the two saves, or older settings, refuse nothing */
static void older(void)
{
    static uint8_t was[32768] __attribute__((aligned(4)));
    static uint8_t set0[1024] __attribute__((aligned(4))), set1[1024] __attribute__((aligned(4)));
    uint32_t n, n0, n1, cl;
    struct settings s;

    start();
    turns(20000);
    n = take_file(was, sizeof was);
    cl = cluster_of(SDP_SETTINGS, &n0);
    CHECK_EQ(fat_load(cl, n0, set0, sizeof set0), 0);
    cl = cluster_of(SDP_SETTINGS_B, &n1);
    CHECK_EQ(fat_load(cl, n1, set1, sizeof set1), 0);
    tx_guard_cp_deny(MHZ(147.3), RADIO_FM);
    cp_state_poll();                    /* the file; the power goes before the settings */
    CHECK_EQ(start(), 0);
    CHECK_EQ(key_at(MHZ(147.3), MHZ(147.3)), TXG_CP_RX_ONLY);
    CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_OK);
    turns(20000);
    CHECK_EQ(fat_write(ic705_dir, SDP_CP_STATE, was, n, 0x5B87, 0), 0);
    CHECK_EQ(start(), 1);
    CHECK_STR(cp_state_trouble() ? cp_state_trouble() : "", SDP_CP_STATE " is older than the last pick or UNLOCK");
    CHECK_EQ(key_at(MHZ(147.3), MHZ(147.3)), TXG_CP_RX_ONLY);
    CHECK_EQ(unlock_at(MHZ(146.52)), TXG_CP_U_ALL);
    turns(20000);
    CHECK_EQ(start(), 0);
    /* both settings files older: the locks' file newer than they say */
    CHECK_EQ(fat_write(ic705_dir, SDP_SETTINGS, set0, n0, 0x5B87, 0), 0);
    CHECK_EQ(fat_write(ic705_dir, SDP_SETTINGS_B, set1, n1, 0x5B87, 0), 0);
    CHECK_EQ(start(), 0);
    CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_OK);
    /* the count past its end */
    settings_cp_seq(0xFFFFFFFEu, 0);
    cps_seq = 0xFFFFFFFEu;
    tx_guard_cp_deny(MHZ(147.33), RADIO_FM);
    turns(20000);
    CHECK_EQ(start(), 0);
    CHECK_EQ(key_at(MHZ(147.33), MHZ(147.33)), TXG_CP_RX_ONLY);
    settings_get(&s);
    CHECK_EQ(s.cp_seq, 0xFFFFFFFFu);
    tx_guard_cp_deny(MHZ(147.36), RADIO_FM);
    cp_state_poll();                    /* number 0; the settings not saved yet */
    CHECK_EQ(start(), 0);
    CHECK_EQ(key_at(MHZ(147.36), MHZ(147.36)), TXG_CP_RX_ONLY);
    CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_OK);
}

/* D: one settings file not good: the other one says there never was a
 * code plug: nothing refused; or that there was: refused without its file */
static void one_bad(void)
{
    static const char *const names2[2] = { SDP_SETTINGS, SDP_SETTINGS_B };
    static uint8_t keep[2][1024] __attribute__((aligned(4)));
    struct settings s;
    uint32_t n, cl;

    make_card();
    start();
    for (int i = 0; i < 3; i++) {
        settings_get(&s);
        s.af = 20 + i;
        settings_set(&s);
        turns(10000);
    }
    for (int i = 0; i < 2; i++) {
        cl = cluster_of(names2[i], &n);
        CHECK_EQ(fat_load(cl, n, keep[i], sizeof keep[i]), 0);
        memset(file, 0x55, 600);
        CHECK_EQ(fat_write(ic705_dir, names2[i], file, 600, 0x5B87, 0), 0);
        CHECK_EQ(start(), 0);
        CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_OK);
        settings_get(&s);
        CHECK(s.af == 21 || s.af == 22);
        CHECK_EQ(fat_write(ic705_dir, names2[i], keep[i], n, 0x5B87, 0), 0);
    }
    /* one read error in a settings file: read again */
    cl = cluster_of(SDP_SETTINGS, &n);
    host_card_fail_read(v.data_lba + (cl - 2) * v.spc, 1);
    CHECK_EQ(fat_delete(ic705_dir, SDP_SETTINGS_B), 0);
    CHECK_EQ(start(), 0);
    CHECK_EQ(host_card_read_failed(), 1);
    CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_OK);
    host_card_fail_read(0, 0);
    /* a code plug used: both files say so, 15 s after the pick at most, so
     * either one alone does. Not lost by one bad file */
    tx_guard_cp_deny(MHZ(146.58), RADIO_FM);
    turns(15000);
    for (int i = 0; i < 2; i++) {
        cl = cluster_of(names2[i], &n);
        CHECK(cl != 0);
        CHECK_EQ(fat_load(cl, n, keep[i], sizeof keep[i]), 0);
        CHECK_EQ(keep[i][HEADER + offsetof(struct settings, cp_mark)], CP_MARK_SAVED);
    }
    n = take_file(file, sizeof file);
    CHECK_EQ(fat_delete(ic705_dir, SDP_CP_STATE), 0);
    for (int i = 0; i < 2; i++) {
        static uint8_t junk[600] __attribute__((aligned(4)));

        CHECK_EQ(fat_write(ic705_dir, names2[i], junk, 600, 0x5B87, 0), 0);
        CHECK_EQ(start(), 1);
        CHECK_EQ(key_at(MHZ(146.52), MHZ(146.52)), TXG_CP_RX_ONLY);
        CHECK_EQ(fat_write(ic705_dir, names2[i], keep[i], HEADER + sizeof s, 0x5B87, 0), 0);
    }
    /* a bad one put right by itself where a code plug is used */
    CHECK_EQ(fat_write(ic705_dir, SDP_CP_STATE, file, n, 0x5B87, 0), 0);
    CHECK_EQ(fat_write(ic705_dir, SDP_SETTINGS, zeros, 600, 0x5B87, 0), 0);
    CHECK_EQ(start(), 0);
    turns(15000);
    CHECK_EQ(fat_write(ic705_dir, SDP_SETTINGS_B, zeros, 600, 0x5B87, 0), 0);
    CHECK_EQ(fat_delete(ic705_dir, SDP_CP_STATE), 0);
    CHECK_EQ(start(), 1);
}

/* the old channels' marks: a place, its own, for every frequency some
 * region's plan has, and 4 m, and none past the list's end */
static void old_marks(void)
{
    int top = -1;

    for (int r = 0; r <= TXG_REGION_N; r++) {
        static const struct tx_guard_band m4 = { 69900000, 70500000, "4 m" };
        const struct tx_guard_band *b = &m4;
        int n = 1, bad = 0;

        if (r < TXG_REGION_N)
            b = tx_guard_plan(r, &n);
        for (int i = 0; i < n; i++)
            for (uint32_t f = b[i].lo; f <= b[i].hi; f += 500) {
                int k = cp_old_bit(f);

                bad += k < 0;
                if (f >= b[i].lo + CP_ON_HZ)
                    bad += cp_old_bit(f - CP_ON_HZ) != k - 1;
                if (k > top)
                    top = k;
            }
        CHECK_EQ(bad, 0);
    }
    CHECK(top < TXG_CP_OLD_WORDS * 32);
    CHECK_EQ(cp_old_bit(155000000), -1);
    CHECK(cp_old_bit(2000000) != cp_old_bit(3500000));
}

/* before the card is read, and in BOOT.BIN: no place to keep one, so
 * everything refused, and none of it read or written */
static void no_room(void)
{
    struct tx_guard_cp_saved *room = cpl;
    static struct tx_guard_cp_saved got;
    struct tx_guard_cp_ch c;

    for (int k = 0; k < 3; k++) {
        tx_guard_init();
        cpl = 0;
        CHECK_EQ(tx_guard_cp_any(), 0);
        CHECK_EQ(tx_guard_cp_locked(MHZ(146.52), RADIO_FM), 0);
        CHECK_EQ(tx_guard_cp_at(MHZ(146.52), &c), TXG_CP_OFF);
        CHECK_EQ(tx_guard_cp_room_for(MHZ(146.52), RADIO_FM), 0);
        if (k == 0)
            tx_guard_cp_deny(MHZ(146.58), RADIO_FM);
        else if (k == 1)
            channel(MHZ(146.8), MHZ(146.2));
        else
            tx_guard_cp_put(&empty);
        CHECK_EQ(tx_guard_cp_held(), 1);
        CHECK_EQ(tx_guard_cp_lock(), TXG_CP_HOLD);
        CHECK(tx_guard_cp_refuses(MHZ(146.52), RADIO_FM, 0) != 0);
        tx_guard_cp_get(&got);
        CHECK_EQ(got.hold, 1);
        CHECK_EQ(unlock_at(MHZ(146.52)), TXG_CP_U_ALL);
        CHECK_EQ(tx_guard_cp_any(), 0);
    }
    cpl = room;
}

/* the state's file damaged: each way refused, until UNLOCK */
static void damaged(void)
{
    uint32_t cl, n, good_n, lo, hi;
    static uint8_t good[32768] __attribute__((aligned(4)));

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
    old_marks();
    no_room();
    one_bad();
    not_taken();
    older();
    return check_done("cp_state");
}
