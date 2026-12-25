/* The online update as the radio runs it: app/upd_run.c's starts, its trial
 * of a new version and its page's jobs, over app/update.c, app/upd_net.c
 * and shackbox-modes' planner, on test_update.c's card images and releases
 * (signed with the TEST ONLY key).
 *
 * What must hold (docs/UPDATE_MANIFEST.md "Trial", "Going back"):
 *  - a new version whose starts end badly UPD_TRIAL_BOOTS times in a row is
 *    put back by itself, with the battery not measured yet, from a radio's
 *    first online update on (no INSTALLD.TXT before it);
 *  - ordinary use never puts a good version back: switching off, a restart
 *    or an app, however soon after the start and however often;
 *  - files the owner copied by hand are never replaced by a start;
 *  - no count is left over for the next install;
 *  - a power cut or a failed write at every write of it, and a kept copy
 *    gone bad: APP.BIN always there and whole, and the old version back
 *    after the next starts, or nothing changed;
 *  - a version is confirmed only with the screen and the radio running,
 *    without the work memory and without touching what the page holds. */
#define main test_update_main
int test_update_main(int argc, char **argv);
#include "test_update.c"
#undef main
#include "upd_run.h"

extern uint8_t *unit_keys;
extern uint32_t unit_seq;
extern int unit_tx_on, unit_restarts, unit_heap_short;
void unit_power_off(void);
int unit_holds_work(void);

/* the TEST key the radio trusts: 0 if tools/upd_testsign.py did not run */
static int test_key(void)
{
    char cmd[200], pub[100];
    FILE *fp;

    format(cmd, sizeof cmd, "python3 %s/upd_testsign.py pub test > pub.txt", tools);
    if (system(cmd) || !(fp = fopen("pub.txt", "r")))
        return 0;
    if (!fgets(pub, sizeof pub, fp))
        pub[0] = 0;
    fclose(fp);
    for (int i = 0; i < 32; i++) {
        unsigned b;

        if (sscanf(pub + 2 * i, "%2x", &b) != 1)
            return 0;
        keys[i] = (uint8_t)b;
    }
    nkeys = 1;
    return 1;
}

static int upd_run_result(void)
{
    struct upd_run_status s;

    upd_run_status(&s);
    return s.result;
}

static uint8_t *clean;                  /* R1 on the card, its INSTALLD.TXT there */

static int on_card(const char *name)
{
    char p[UPD_PATH];

    bookkeeping_path(p, sizeof p, name);
    return exists(p);
}

static void take_off(const char *name)
{
    char p[UPD_PATH];

    bookkeeping_path(p, sizeof p, name);
    CHECK_EQ(delete_path(p), 0);
}

/* the count on the card, 0 none */
static int count(void)
{
    char p[UPD_PATH];

    bookkeeping_path(p, sizeof p, SDP_UPD_TRYCNT);
    return get_file(p) > 0 ? back[0] - '0' : 0;
}

/* a copy with a card reader: a real date */
static int by_hand(const char *path, struct rel *r, int i)
{
    static uint8_t al[BIG] __attribute__((aligned(4)));
    char name[13];
    uint32_t dir;

    memcpy(al, r->data[i], r->size[i]);
    return resolve(path, 0, &dir, name) || fat_write(dir, name, al, r->size[i], 0x5B99, 0x6123);
}

/* switched on: as far as card_ready goes. The battery is not measured yet
 * (drivers/radio.c). With @cut or @fail >= 0 that write is lost. */
static void start_with(long cut, long fail)
{
    power_on();
    unit_power_off();
    changed = 0;
    radio_vd_mv = -1;
    host_rtos_ticks = 1000;
    writes = 0;
    cut_at = cut;
    fail_one = fail;
    upd_run_start();
}

static void start(void)
{
    start_with(-1, -1);
}

/* the program up for @s seconds, both tasks running */
static void up(int s, int screen, int radio)
{
    radio_vd_mv = 7400;
    for (int i = 0; i < s; i++) {
        host_rtos_ticks += 1000;
        if (screen)
            upd_run_alive(UPD_ALIVE_SCREEN);
        if (radio)
            upd_run_alive(UPD_ALIVE_RADIO);
        upd_run_confirm_tick();
    }
}

/* R1 on the card, updated to R2; @record 0: a radio's first online update,
 * no INSTALLD.TXT before it */
static void updated(int record)
{
    memcpy(image, clean, image_size);
    power_on();
    no_faults();
    unit_power_off();
    unit_seq = 2;
    if (!record)
        take_off(SDP_UPD_INSTALL);
    CHECK_EQ(install(&r2, 1, 0), 0);
    CHECK_EQ(which_set(&r1, &r2), 2);
    CHECK_EQ(on_card(SDP_UPD_TRIAL), 1);
    CHECK_EQ(count(), 0);
}

/* the old version whole, nothing of the update left. (KEPT.TXT, deleted last,
 * may be left by a cut or a write error just there: it names a version that
 * is not installed any more, so nothing uses it.) */
static int back_to_r1(int record)
{
    return which_set(&r1, &r2) == 1 && no_leftovers() && users_intact() && !on_card(SDP_UPD_TRIAL) &&
           !on_card(SDP_UPD_TRYCNT) && !on_card(SDP_UPD_PREV) &&
           (record ? installed_is(&r1) : !on_card(SDP_UPD_INSTALL));
}

/* C1, C2: crash after crash, the battery not measured at any start */
static void test_crash_loop(void)
{
    for (int record = 0; record < 2; record++) {
        updated(record);
        for (int i = 0; i < UPD_TRIAL_BOOTS; i++) {
            start();
            CHECK_EQ(unit_restarts, 0);
            CHECK_EQ(which_set(&r1, &r2), 2);
            CHECK_EQ(count(), i + 1);   /* and it crashes, or the power is pulled */
        }
        start();
        CHECK_EQ(unit_restarts, 1);
        CHECK(back_to_r1(record));
        CHECK(!on_card(SDP_UPD_KEPT));
        CHECK(fsck());
        upd_run_leaving();
        unit_seq = 1;
        start();                        /* the old version runs: nothing to do */
        CHECK_EQ(unit_restarts, 0);
        CHECK_EQ(writes, 0);
        CHECK(back_to_r1(record));
    }
}

/* C1: GO BACK from the page after the first online update; C2: it keeps
 * its battery check, and a measured low battery puts the start's own
 * rollback off without giving it up */
static void test_go_back(void)
{
    struct upd_run_status s;

    updated(0);
    start();
    CHECK_EQ(upd_run_ask(UPR_ROLLBACK, 0), 0);
    upd_run_poll();
    upd_run_status(&s);
    CHECK_EQ(s.result, -6);             /* not measured: not known to be enough */
    CHECK_EQ(which_set(&r1, &r2), 2);
    radio_vd_mv = 7400;
    unit_tx_on = 1;
    CHECK_EQ(upd_run_ask(UPR_ROLLBACK, 0), 0);
    upd_run_poll();
    upd_run_status(&s);
    CHECK_EQ(s.result, -7);
    unit_tx_on = 0;
    CHECK_EQ(upd_run_ask(UPR_ROLLBACK, 0), 0);
    upd_run_poll();
    upd_run_status(&s);
    CHECK_EQ(s.result, 0);
    CHECK_EQ(unit_restarts, 1);
    CHECK(back_to_r1(0));
    CHECK(fsck());
    CHECK_EQ(upd_run_ask(UPR_ROLLBACK, 0), 0);
    upd_run_poll();
    upd_run_status(&s);
    CHECK_EQ(s.result, -8);             /* nothing more to go back to */

    updated(1);
    for (int i = 0; i < UPD_TRIAL_BOOTS; i++)
        start();
    for (int i = 0; i < 3; i++) {
        power_on();
        unit_power_off();
        radio_vd_mv = 6000;             /* measured, and low */
        upd_run_start();
        upd_run_status(&s);
        CHECK_EQ(s.trial_err, -6);
        CHECK_EQ(which_set(&r1, &r2), 2);
        CHECK_EQ(count(), UPD_TRIAL_BOOTS);
    }
    start();
    CHECK(back_to_r1(1));
}

/* H-A: ordinary use, all of it within the first minute */
static void test_ordinary_use(void)
{
    updated(1);
    for (int i = 0; i < 40; i++) {
        start();
        CHECK_EQ(unit_restarts, 0);
        up(i % 5, 1, 1);
        upd_run_leaving();              /* POWER held, "restart", an app started: main.c */
        CHECK_EQ(count(), 0);
        CHECK_EQ(which_set(&r1, &r2), 2);
    }
    /* the power pulled now and then */
    for (int i = 0; i < 20; i++) {
        for (int k = 0; k < UPD_TRIAL_BOOTS - 1; k++)
            start();
        start();
        CHECK_EQ(unit_restarts, 0);
        CHECK_EQ(which_set(&r1, &r2), 2);
        upd_run_leaving();
    }
    CHECK_EQ(on_card(SDP_UPD_TRIAL), 1);
    /* and once it has run a minute, never again */
    start();
    up(70, 1, 1);
    CHECK_EQ(on_card(SDP_UPD_TRIAL), 0);
    CHECK_EQ(on_card(SDP_UPD_TRYCNT), 0);
    for (int i = 0; i < 8; i++) {
        start();
        CHECK_EQ(writes, 0);
        CHECK_EQ(unit_restarts, 0);
    }
    CHECK_EQ(which_set(&r1, &r2), 2);
    /* a bad end after it left the count: the way out of a normal end */
    updated(1);
    start();
    upd_run_leaving();
    for (int i = 0; i < UPD_TRIAL_BOOTS; i++)
        start();
    CHECK_EQ(which_set(&r1, &r2), 2);
    start();
    CHECK(back_to_r1(1));
}

/* H-B: the owner's own files, copied with a card reader */
static void test_by_hand(void)
{
    long k, tried = 0;
    int done = 0;

    for (int bad = 0; bad <= UPD_TRIAL_BOOTS; bad++)
        for (int f = 0; f < 3; f += 2) {        /* APP.BIN, DSPPROG.BIN */
            updated(1);
            for (int i = 0; i < bad; i++)
                start();
            CHECK_EQ(by_hand(paths[f], &r3, f), 0);
            for (int i = 0; i < 6; i++) {
                start();
                CHECK_EQ(unit_restarts, 0);
                CHECK(holds(paths[f], r3.data[f], r3.size[f]));
                CHECK(holds(paths[1], r2.data[1], r2.size[1]));
                CHECK_EQ(on_card(SDP_UPD_TRIAL), 0);
                CHECK_EQ(count(), 0);
            }
        }
    /* an app of his own: the rest goes back, his stays */
    updated(1);
    for (int i = 0; i < UPD_TRIAL_BOOTS; i++)
        start();
    CHECK_EQ(by_hand(paths[3], &r3, 3), 0);
    start();
    CHECK_EQ(unit_restarts, 1);
    CHECK(holds(paths[3], r3.data[3], r3.size[3]));
    for (int i = 0; i < 3; i++)
        CHECK(holds(paths[i], r1.data[i], r1.size[i]));

    /* a swap cut at each write, then his APP.BIN: it stays, with or without
     * a record of what was there before */
    for (int record = 0; record < 2; record++)
        for (k = done = 0; !done; k++) {
            memcpy(image, clean, image_size);
            power_on();
            unit_power_off();
            if (!record)
                take_off(SDP_UPD_INSTALL);
            writes = 0;
            cut_at = k;
            install(&r2, 1, 0);
            done = writes <= k;
            power_on();
            if (!on_card(SDP_UPD_PENDING))
                continue;
            CHECK_EQ(by_hand(paths[0], &r3, 0), 0);
            for (int i = 0; i < 3; i++) {
                start();
                CHECK_EQ(unit_restarts, 0);
            }
            if (!holds(paths[0], r3.data[0], r3.size[0]) || !no_leftovers() || !fsck_q(1)) {
                printf("test_upd_run: cut at write %ld, then APP.BIN by hand: not left alone\n", k);
                CHECK(!"left alone");
            }
            tried++;
        }
    CHECK(tried > 20);
}

/* H-C: a count left by an earlier trial, whatever ended it */
static void test_count_left(void)
{
    char p[UPD_PATH];

    updated(1);
    start();
    start();
    CHECK_EQ(count(), 2);
    radio_vd_mv = 7400;
    CHECK_EQ(upd_run_ask(UPR_ROLLBACK, 0), 0);
    upd_run_poll();
    CHECK(back_to_r1(1));
    /* and one from an older program: gone before the next trial begins */
    bookkeeping_path(p, sizeof p, SDP_UPD_TRYCNT);
    CHECK_EQ(put_file(p, (const uint8_t *)"9", 1), 0);
    unit_power_off();
    CHECK_EQ(install(&r2, 1, 0), 0);
    CHECK_EQ(on_card(SDP_UPD_TRYCNT), 0);
    start();
    CHECK_EQ(unit_restarts, 0);
    CHECK_EQ(which_set(&r1, &r2), 2);
    CHECK_EQ(count(), 1);
}

/* H-D: confirmed whatever the heap and the page hold, and tried again */
static void test_confirm(void)
{
    struct upd_run_status s;

    updated(1);
    start();
    radio_vd_mv = 7400;
    heap_short = unit_heap_short = 1;
    up(70, 1, 1);
    CHECK_EQ(on_card(SDP_UPD_TRIAL), 0);
    CHECK_EQ(on_card(SDP_UPD_TRYCNT), 0);
    heap_short = 0;

    /* an offer, then a download, held by the page over the wire */
    for (int get = 0; get < 2; get++) {
        updated(1);
        start();
        radio_vd_mv = 7400;
        net_serve(&r3);
        upd_end();                      /* net_serve's own session */
        CHECK_EQ(upd_run_ask(UPR_CHECK, 0), 0);
        upd_run_poll();
        if (get) {
            CHECK_EQ(upd_run_ask(UPR_GET, 0), 0);
            upd_run_poll();
        }
        upd_run_status(&s);
        CHECK_EQ(s.result, 0);
        CHECK_EQ(s.offered, 1);
        CHECK_EQ(s.downloaded, get);
        up(70, 1, 1);
        CHECK_EQ(on_card(SDP_UPD_TRIAL), 0);
        CHECK(unit_holds_work());
        CHECK_EQ(upd_downloaded(), get);
        CHECK_EQ(upd_run_ask(UPR_INSTALL, 0), 0);
        upd_run_poll();
        upd_run_status(&s);
        CHECK_EQ(s.result, 0);
        CHECK_EQ(which_set(&r2, &r3), 2);
        CHECK_EQ(on_card(SDP_UPD_TRIAL), 1);    /* its own trial */
        CHECK(fsck());
    }

    /* the card refuses for a while */
    updated(1);
    start();
    cut_at = 0;
    up(100, 1, 1);
    CHECK_EQ(on_card(SDP_UPD_TRIAL), 1);
    cut_at = -1;
    up(20, 1, 1);
    CHECK_EQ(on_card(SDP_UPD_TRIAL), 0);
    CHECK_EQ(on_card(SDP_UPD_TRYCNT), 0);

    /* M-A: a dark screen, or no radio: still on trial, not put back either */
    for (int which = 0; which < 2; which++) {
        updated(1);
        for (int i = 0; i < 5; i++) {
            start();
            up(600, which == 0, which == 1);
            CHECK_EQ(on_card(SDP_UPD_TRIAL), 1);
            upd_run_leaving();
        }
        CHECK_EQ(which_set(&r1, &r2), 2);
        start();
        up(600, which == 0, which == 1);
        up(5, 1, 1);                    /* it comes to life */
        CHECK_EQ(on_card(SDP_UPD_TRIAL), 0);
    }
}

/* a new version installed while the one before is still watched, and the
 * restart put off: the new one's trial is not ended by the old one's good
 * minute */
static void test_two_trials(void)
{
    struct upd_run_status s;

    updated(1);
    start();
    up(10, 1, 1);
    net_serve(&r3);
    upd_end();
    CHECK_EQ(upd_run_ask(UPR_CHECK, 0), 0);
    upd_run_poll();
    CHECK_EQ(upd_run_ask(UPR_INSTALL, 0), 0);
    upd_run_poll();
    upd_run_status(&s);
    CHECK_EQ(s.result, 0);
    CHECK_EQ(unit_restarts, 1);         /* asked for, not done yet */
    up(200, 1, 1);
    CHECK_EQ(on_card(SDP_UPD_TRIAL), 1);
    upd_run_leaving();
    unit_seq = 3;
    for (int i = 0; i < UPD_TRIAL_BOOTS; i++) {
        start();
        CHECK_EQ(which_set(&r2, &r3), 2);
    }
    start();
    CHECK_EQ(which_set(&r2, &r3), 1);
    CHECK(installed_is(&r2));
    CHECK(fsck());
}

/* the start that puts the old version back, a write lost at each place: @cut
 * the power goes there, else that write alone fails (the radio runs on, and
 * is switched off the normal way) */
static void test_lost_writes(int cut, int record)
{
    uint8_t *before = malloc(image_size);
    long k, total = 0, put_off = 0, left = 0;
    int done = 0, bad = 0;

    updated(record);
    for (int i = 0; i < UPD_TRIAL_BOOTS; i++)
        start();
    memcpy(before, image, image_size);
    for (k = 0; !done; k++) {
        int n;

        memcpy(image, before, image_size);
        start_with(cut ? k : -1, cut ? -1 : k);
        done = writes <= k;
        total = writes;
        if (cut)
            power_on();
        else if (!unit_restarts)
            upd_run_leaving();
        fail_one = -1;
        CHECK(none_missing(&r1, &r2));
        for (n = 0; n < 2 && !back_to_r1(record); n++) {
            start();
            CHECK(none_missing(&r1, &r2));
            if (!cut && count() && count() < UPD_TRIAL_BOOTS)
                for (int i = 0; i < UPD_TRIAL_BOOTS; i++)       /* the count began again */
                    start();
        }
        put_off += n > 0;
        if (on_card(SDP_UPD_KEPT)) {    /* left over: no way "back" with it */
            radio_vd_mv = 7400;
            CHECK_EQ(upd_run_ask(UPR_ROLLBACK, 0), 0);
            upd_run_poll();
            CHECK_EQ(upd_run_result(), -8);
            left++;
        }
        if (!back_to_r1(record) || !fsck_q(1)) {
            bad++;
            printf("test_upd_run: %s at write %ld of the way back: set %d, PENDING %d, TRIAL %d\n",
                   cut ? "a cut" : "a write error", k, which_set(&r1, &r2), on_card(SDP_UPD_PENDING),
                   on_card(SDP_UPD_TRIAL));
            CHECK(!"the old version back");
        }
    }
    printf("test_upd_run: %s at each of %ld writes of the start that goes back (%s): the old version "
           "not back %d times, back at a later start %ld; KEPT.TXT left %ld\n", cut ? "a power cut" :
           "a write error", total, record ? "INSTALLD.TXT there" : "first online update", bad, put_off, left);
    CHECK(put_off > 10);
    free(before);
}

/* one card read lost, at each read of the start that puts the old version
 * back: put off at most, never given up */
static void test_lost_reads(int record)
{
    uint8_t *before = malloc(image_size);
    long k, total = 0, put_off = 0;
    int done = 0, bad = 0;

    updated(record);
    for (int i = 0; i < UPD_TRIAL_BOOTS; i++)
        start();
    memcpy(before, image, image_size);
    for (k = 0; !done; k++) {
        int n;

        memcpy(image, before, image_size);
        power_on();
        unit_power_off();
        changed = 0;
        radio_vd_mv = -1;
        reads = 0;
        fail_read = k;
        upd_run_start();
        done = reads <= k;
        total = reads;
        fail_read = -1;
        CHECK(none_missing(&r1, &r2));
        /* the count itself not read: it begins again */
        for (n = 0; n < UPD_TRIAL_BOOTS + 2 && !back_to_r1(record); n++) {
            start();
            CHECK(none_missing(&r1, &r2));
        }
        put_off += n > 0;
        if (!back_to_r1(record) || !fsck_q(1)) {
            bad++;
            printf("test_upd_run: read %ld lost on the way back: set %d, PENDING %d, TRIAL %d\n", k,
                   which_set(&r1, &r2), on_card(SDP_UPD_PENDING), on_card(SDP_UPD_TRIAL));
            CHECK(!"the old version back");
        }
    }
    printf("test_upd_run: a read error at each of %ld reads of the start that goes back (%s): the old "
           "version not back %d times, back at a later start %ld\n", total,
           record ? "INSTALLD.TXT there" : "first online update", bad, put_off);
    CHECK(put_off > 10);
    free(before);
}

/* M-C: the card stores DSPPROG.BIN wrong after the check of the download,
 * and the power goes at each write from there on */
static void test_bad_swap(void)
{
    static uint8_t held[sizeof twork];
    uint8_t *before = malloc(image_size);
    char t[UPD_PATH];
    __typeof__(u) hu;
    long n, k, total = 0;
    int done = 0;

    memcpy(image, clean, image_size);
    power_on();
    unit_power_off();
    unit_seq = 1;
    serving = &r2;
    upd_radio_init(1);
    CHECK_EQ(upd_check(0), 0);
    CHECK_EQ(upd_get(0), 0);
    upd_temp_path(paths[2], t);
    n = get_file(t);
    CHECK(n > 0);
    back[0] ^= 0x40;
    {   /* the update's own file, gone bad: its date stays */
        uint32_t dir;
        char name[13];

        CHECK_EQ(resolve(t, 0, &dir, name), 0);
        CHECK_EQ(fat_write(dir, name, back, (uint32_t)n, MARK_DATE, MARK_TIME), 0);
    }
    memcpy(before, image, image_size);
    memcpy(held, twork, sizeof held);
    hu = u;
    for (k = 0; !done; k++) {
        memcpy(image, before, image_size);
        power_on();
        memcpy(twork, held, sizeof held);
        u = hu;
        writes = 0;
        cut_at = k;
        upd_install(0);
        done = writes <= k;
        total = writes;
        power_on();
        CHECK(holds(paths[0], r1.data[0], r1.size[0]) || holds(paths[0], r2.data[0], r2.size[0]));
        start();
        if (which_set(&r1, &r2) != 1 || !installed_is(&r1) || !no_leftovers() || !fsck_q(1)) {
            printf("test_upd_run: a file gone bad in the swap, a cut at write %ld: set %d\n", k,
                   which_set(&r1, &r2));
            CHECK(!"the old version back");
        }
    }
    printf("test_upd_run: a file gone bad in the swap, a power cut at each of %ld writes: the old version "
           "always back\n", total);
    free(before);
}

/* M-B: a kept copy gone bad, or missing; a card too full: nothing changes */
static void test_no_way_back(void)
{
    struct upd_run_status s;

    for (int gone = 0; gone < 2; gone++)
        for (int f = 0; f < 3; f++) {
            long n;

            updated(1);
            if (gone) {
                CHECK_EQ(delete_path(kept[f]), 0);
            } else {
                n = get_file(kept[f]);
                back[100] ^= 1;
                CHECK_EQ(put_file(kept[f], back, (uint32_t)n), 0);
            }
            for (int i = 0; i < UPD_TRIAL_BOOTS + 3; i++) {
                start();
                CHECK_EQ(unit_restarts, 0);
                CHECK_EQ(which_set(&r1, &r2), 2);
            }
            upd_run_status(&s);
            CHECK_EQ(s.trial_err, -30);
            CHECK_EQ(count(), UPD_TRIAL_BOOTS);         /* not given up */
            radio_vd_mv = 7400;
            CHECK_EQ(upd_run_ask(UPR_ROLLBACK, 0), 0);
            upd_run_poll();
            upd_run_status(&s);
            CHECK_EQ(s.result, -30);
            CHECK_EQ(which_set(&r1, &r2), 2);
            CHECK(installed_is(&r2));
            CHECK(no_leftovers());
            up(70, 1, 1);               /* it runs after all: kept */
            CHECK_EQ(on_card(SDP_UPD_TRIAL), 0);
        }
    updated(1);
    for (int i = 0; i < UPD_TRIAL_BOOTS; i++)
        start();
    fill_card(2);
    for (int i = 0; i < 3; i++) {
        start();
        upd_run_status(&s);
        CHECK_EQ(s.trial_err, UPD_E_FULL);
        CHECK_EQ(which_set(&r1, &r2), 2);
        CHECK(installed_is(&r2));
        CHECK_EQ(on_card(SDP_UPD_PENDING), 0);
    }
    CHECK_EQ(fat_delete(0, "FILLER.BIN"), 0);
    start();
    CHECK(back_to_r1(1));
    CHECK(fsck());
}

/* one planner: the page and the console do not start over each other; a
 * card to mend and a trial in one start */
static void test_shared(void)
{
    struct upd_run_status s;
    char p[UPD_PATH];

    updated(1);
    start();
    radio_vd_mv = 7400;
    serving = &r3;
    upd_radio_init(2);
    CHECK_EQ(upd_check(0), 0);          /* the console's offer */
    CHECK_EQ(upd_run_ask(UPR_CHECK, 0), 0);
    upd_run_poll();
    upd_run_status(&s);
    CHECK_EQ(s.result, UPD_E_STATE);
    CHECK(!unit_holds_work());
    CHECK_EQ(upd_state(), 1);           /* still on offer */
    upd_end();
    net_serve(&r3);
    upd_end();
    CHECK_EQ(upd_run_ask(UPR_CHECK, 0), 0);
    upd_run_poll();
    CHECK(unit_holds_work());
    {
        char a0[] = "check", *argv[] = { a0 };

        host_text_clear();
        cmd_update(1, argv);
        CHECK(host_text_has("SET > Online Update has a release open"));
    }
    CHECK_EQ(upd_state(), 1);

    updated(1);
    busy_path(p, sizeof p);
    CHECK_EQ(put_file(p, back, 0), 0);  /* a card error during the install left it */
    start();
    CHECK(!upd_recovery_needed());
    CHECK_EQ(count(), 1);               /* on trial from this start on */
    up(70, 1, 1);
    CHECK_EQ(on_card(SDP_UPD_TRIAL), 0);
}

int main(void)
{
    static const uint32_t s1[FILES] = { 41000, 20500, 9000 }, s2[FILES] = { 43777, 19000, 9512, 5000 },
                          s3[FILES] = { 47000, 21000, 9600, 5100 };

#ifdef UPD_NO_LIB
    printf("test_upd_run: NOT RUN: no PC build of shackbox-modes (cargo build --release -p shackbox-ffi; "
           "SBX_MODES_HOST_LIB), 0 checks, 0 failed\n");
    return 0;
#endif
    if (getenv("UPD_TOOLS"))
        tools = getenv("UPD_TOOLS");
    if (!test_key()) {
        printf("test_upd_run: tools/upd_testsign.py did not run, 1 checks, 1 failed\n");
        return 1;
    }
    unit_keys = keys;
    make_rel(&r1, 3, 1, "test", "beta", 0, s1);
    make_rel(&r2, 4, 2, "test", "beta", 1, s2);
    make_rel(&r3, 4, 3, "test", "beta", 1, s3);
    if (!make_image("updrun.img", "mkfs.vfat -C -F 16 -s 1", 8192)) {
        CHECK(!"mkfs.vfat made an image");
        return check_done("test_upd_run");
    }
    fresh_card();
    clean = malloc(image_size);
    memcpy(clean, image, image_size);
    test_crash_loop();
    test_go_back();
    test_ordinary_use();
    test_by_hand();
    test_count_left();
    test_confirm();
    test_two_trials();
    test_lost_writes(0, 0);
    test_lost_writes(0, 1);
    test_lost_writes(1, 0);
    test_lost_writes(1, 1);
    test_lost_reads(0);
    test_lost_reads(1);
    test_bad_swap();
    test_no_way_back();
    test_shared();
    unit_power_off();
    CHECK_EQ(heap_out, 0);
    CHECK_EQ(freed_live, 0);
    return check_done("test_upd_run");
}
