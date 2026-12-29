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
extern uint8_t unit_beta;
int unit_folder(void);
extern int unit_tx_on, unit_restarts, unit_heap_short, unit_card_work, unit_worked, unit_keyed;
void unit_power_off(void);
int unit_holds_work(void);
void unit_run_all(void (*between)(void));
extern uint32_t unit_lent_turns;
extern volatile uint32_t card_opens;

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

static int tx_saved, start_said;        /* Transmit left ON; upd_run_start's answer */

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
    start_said = upd_run_start();
    /* card_ready after it: Transmit as the operator left it, ON here when
       tx_saved, unless the radio is about to restart */
    if (!start_said)
        unit_tx_on = tx_saved;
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

/* Transmit left ON (Bruce, 2026-12-26: remembered over a power-off) changes
 * nothing of it: three bad starts, then the old version; a card half
 * changed mended. main.c's order (tests/../tools/test_tx_paths.py holds it)
 * is start_with's. No job begins with RF on, and none comes on during one */
static void test_transmit_on(void)
{
    struct upd_run_status s;

    tx_saved = 1;
    test_crash_loop();
    updated(1);
    for (int i = 0; i < UPD_TRIAL_BOOTS; i++) {
        start();
        CHECK_EQ(start_said, 0);
        CHECK_EQ(unit_tx_on, 1);
        CHECK_EQ(unit_card_work, 0);    /* over: key-ups as ever */
    }
    start();
    CHECK_EQ(start_said, 1);            /* restarting: Transmit not turned on */
    CHECK_EQ(unit_tx_on, 0);
    CHECK_EQ(unit_card_work, 1);        /* and nothing keys until then */
    CHECK(back_to_r1(1));
    /* that start cut off at one of its writes: mended by a later one,
       Transmit ON at each that does not restart */
    for (int k = 0; k < 60; k += 4) {
        updated(1);
        for (int i = 0; i < UPD_TRIAL_BOOTS; i++)
            start();
        start_with(k, -1);
        for (int i = 0; i < 3 && !back_to_r1(1); i++)
            start();
        CHECK(back_to_r1(1));
        CHECK(fsck_q(1));
    }
    /* the page's GO BACK with Transmit ON: refused as before */
    updated(1);
    start();
    radio_vd_mv = 7400;
    CHECK_EQ(upd_run_ask(UPR_ROLLBACK, 0), 0);
    unit_run_all(0);
    upd_run_status(&s);
    CHECK_EQ(s.result, -7);
    CHECK_EQ(which_set(&r1, &r2), 2);
    CHECK_EQ(unit_card_work, 0);
    tx_saved = 0;
    /* no room in the heap for the task: refused, and key-ups go on */
    updated(1);
    start();
    radio_vd_mv = 7400;
    unit_heap_short = 1;
    unit_worked = 0;
    CHECK_EQ(upd_run_ask(UPR_ROLLBACK, 0), 0);
    unit_run_all(0);
    upd_run_status(&s);
    CHECK_EQ(s.result, UPD_E_NOMEM);
    CHECK_EQ(unit_worked, 1);
    CHECK_EQ(unit_card_work, 0);
    unit_heap_short = 0;
    /* a restart that did not come (BOOT.BIN not loaded: remote_task.c lets
       key-ups go on): the next job is a new one, and ends */
    CHECK_EQ(upd_run_ask(UPR_ROLLBACK, 0), 0);
    unit_run_all(0);
    CHECK_EQ(unit_restarts, 1);
    CHECK_EQ(unit_card_work, 1);
    unit_card_work = 0;
    CHECK_EQ(upd_run_ask(UPR_ROLLBACK, 0), 0);
    unit_run_all(0);
    upd_run_status(&s);
    CHECK(s.result < 0);                /* nothing to go back to */
    CHECK_EQ(unit_restarts, 1);
    CHECK_EQ(unit_card_work, 0);
    /* RF on: no job at all, whatever the switch says; the card untouched */
    for (int how = 0; how < 2; how++) {
        updated(1);
        for (int i = 0; i < UPD_TRIAL_BOOTS; i++)
            start();
        radio_vd_mv = 7400;
        writes = 0;
        (how ? (void)(unit_keyed = 1) : (void)(radio_tx.on = 1));
        CHECK_EQ(upd_run_ask(UPR_ROLLBACK, 0), 0);
        unit_run_all(0);
        upd_run_status(&s);
        CHECK_EQ(s.result, -7);
        CHECK_EQ(writes, 0);
        CHECK(unit_worked > 0);
        CHECK_EQ(unit_card_work, 0);
        radio_tx.on = unit_keyed = 0;
        CHECK_EQ(upd_run_ask(UPR_ROLLBACK, 0), 0);
        unit_run_all(0);
        CHECK_EQ(unit_restarts, 1);
        CHECK_EQ(unit_card_work, 1);
        CHECK(back_to_r1(1));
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
    unit_run_all(0);
    upd_run_status(&s);
    CHECK_EQ(s.result, -6);             /* not measured: not known to be enough */
    CHECK_EQ(which_set(&r1, &r2), 2);
    radio_vd_mv = 7400;
    unit_tx_on = 1;
    CHECK_EQ(upd_run_ask(UPR_ROLLBACK, 0), 0);
    unit_run_all(0);
    upd_run_status(&s);
    CHECK_EQ(s.result, -7);
    unit_tx_on = 0;
    CHECK_EQ(upd_run_ask(UPR_ROLLBACK, 0), 0);
    unit_run_all(0);
    upd_run_status(&s);
    CHECK_EQ(s.result, 0);
    CHECK_EQ(unit_restarts, 1);
    CHECK(back_to_r1(0));
    CHECK(fsck());
    CHECK_EQ(upd_run_ask(UPR_ROLLBACK, 0), 0);
    unit_run_all(0);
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

/* POWER held with a version on trial: app_switch_off holds the scheduler
 * before it takes the start's count back, and the card may fail there: no
 * wait of FreeRTOS's then (the stand-in vTaskDelay fails the test). One
 * passing error at each read: the count is still taken back, but for a
 * read that is part of the delete itself. */
static void test_off_card_error(void)
{
    uint8_t *before;
    int all = 0, left = 0;

    updated(1);
    start();
    CHECK_EQ(count(), 1);
    before = malloc(image_size);
    memcpy(before, image, image_size);
    for (long j = 0; !all; j++) {
        uint32_t t;

        memcpy(image, before, image_size);
        power_on();
        start();                        /* its count: 2 */
        reads = 0;
        fail_read = j;
        sched_held = 1;
        t = host_ticks;
        upd_run_leaving();
        t = host_ticks - t;
        sched_held = 0;
        all = reads <= j;
        CHECK(t < 200 * TICKS_PER_MS);
        power_on();
        left += count() != 0;
        CHECK_EQ(which_set(&r1, &r2), 2);
    }
    CHECK(left <= 2);                   /* the reads inside fat.c's own delete, not tried again: one bad start */
    /* the card out */
    memcpy(image, before, image_size);
    power_on();
    start();
    card_dead = sched_held = 1;
    upd_run_leaving();
    card_dead = sched_held = 0;
    power_on();
    CHECK_EQ(count(), 2);               /* counted: nothing could be written */
    no_faults();
    free(before);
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
    unit_run_all(0);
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
        unit_run_all(0);
        if (get) {
            CHECK_EQ(upd_run_ask(UPR_GET, 0), 0);
            unit_run_all(0);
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
        unit_run_all(0);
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

/* BETA BUILDS: OFF as delivered, the running release's folder is read; ON,
 * the beta builds'; a damaged byte is OFF; and an offer held keeps its own
 * folder until the next CHECK */
static void r1_card(int record, int seq);
static void test_beta_folder(void)
{
    static const uint8_t bytes[] = { 0, 1, 2, 0xFF };

    r1_card(1, 0);
    net_serve(&r2);
    upd_end();
    unit_seq = 1;
    radio_vd_mv = 7400;
    for (unsigned i = 0; i < sizeof bytes; i++) {
        unit_beta = bytes[i];
        CHECK_EQ(upd_run_beta(), i == 1);
        CHECK_EQ(upd_run_ask(UPR_CHECK, 0), 0);
        unit_run_all(0);
        CHECK_EQ(unit_folder(), i == 1 ? 2 : 1);
    }
    unit_beta = 1;                      /* switched, but not checked */
    CHECK_EQ(upd_run_ask(UPR_GET, 0), 0);
    unit_run_all(0);
    CHECK_EQ(unit_folder(), 1);
    CHECK_EQ(upd_run_result(), 0);
    unit_beta = 0;
    power_on();
    no_faults();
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
    unit_run_all(0);
    CHECK_EQ(upd_run_ask(UPR_INSTALL, 0), 0);
    unit_run_all(0);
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
            unit_run_all(0);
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
        bad_stays = 1;
        upd_run_start();
        done = reads <= k;
        total = reads;
        fail_read = -1;
        bad_stays = 0;
        bad_sector = 0;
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

/* R1 on the card, each file dated by the update, or copied by hand */
static void r1_card(int record, int hand)
{
    static uint8_t al[BIG] __attribute__((aligned(4)));

    memcpy(image, clean, image_size);
    power_on();
    no_faults();
    unit_power_off();
    changed = 0;
    for (int i = 0; i < r1.n; i++) {
        uint32_t dir;
        char name[13];

        memcpy(al, r1.data[i], r1.size[i]);
        CHECK_EQ(resolve(paths[i], 0, &dir, name), 0);
        CHECK_EQ(fat_write(dir, name, al, r1.size[i], hand ? 0x5B99 : MARK_DATE, hand ? 0x6123 : MARK_TIME), 0);
    }
    if (!record)
        take_off(SDP_UPD_INSTALL);
}

/* The re-review's B: the power goes at a write of an install, GO BACK or the
 * trial's own way back, then the start that mends it meets a sector it can
 * not read. Whatever is there then, PENDING.TXT stays until one version is
 * whole, and the starts after it make it so. Every cut x every read (@step:
 * every Nth read, a different one at each cut). */
static void test_cut_then_unread(int op, int record, int hand, int step)
{
    static const char *const names[] = { "an install", "GO BACK", "the way back by itself" };
    uint8_t *before = malloc(image_size), *cut = malloc(image_size);
    long runs = 0, stopped = 0, mixes = 0, k;
    int done = 0;

    r1_card(record, hand);
    if (op) {
        CHECK_EQ(install(&r2, 1, 0), 0);
        unit_power_off();
        for (int i = 0; op == 2 && i < UPD_TRIAL_BOOTS; i++)
            start();
    }
    memcpy(before, image, image_size);
    for (k = 0; !done; k++) {
        int all = 0;

        memcpy(image, before, image_size);
        power_on();
        no_faults();
        unit_power_off();
        changed = 0;
        radio_vd_mv = op == 2 ? -1 : 7400;
        writes = 0;
        if (op == 1)
            upd_radio_init(2);
        writes = 0;
        cut_at = k;
        if (op == 0)
            install(&r2, 1, 0);
        else if (op == 1)
            upd_rollback();
        else
            upd_run_start();
        done = writes <= k;
        power_on();
        if (!on_card(SDP_UPD_PENDING))
            continue;
        memcpy(cut, image, image_size);
        for (long j = k % step; !all; j += step) {
            memcpy(image, cut, image_size);
            power_on();
            unit_power_off();
            changed = 0;
            radio_vd_mv = -1;
            host_rtos_ticks = 1000;
            reads = 0;
            fail_read = j;
            bad_stays = 1;
            upd_run_start();
            all = reads <= j;
            bad_stays = 0;
            power_on();
            runs++;
            if (!none_missing(&r1, &r2))
                CHECK(!"a program file missing or torn");
            if (on_card(SDP_UPD_PENDING))
                stopped++;
            else if (!which_set(&r1, &r2)) {
                mixes++;
                if (mixes < 4)
                    printf("test_upd_run: %s cut at write %ld, read %ld lost: a mix, the marks gone\n",
                           names[op], k, j);
            }
            start();
            start();
            power_on();
            if (!which_set(&r1, &r2) || on_card(SDP_UPD_PENDING)) {
                mixes++;
                if (mixes < 4)
                    printf("test_upd_run: %s cut at write %ld, read %ld lost: set %d two starts later\n",
                           names[op], k, j, which_set(&r1, &r2));
            }
        }
    }
    printf("test_upd_run: %s cut at each of %ld writes, then a sector unreadable in the start that mends it "
           "(%s, files %s): %ld runs, put off %ld, a mix %ld\n", names[op], k,
           record ? "INSTALLD.TXT there" : "first online update", hand ? "copied by hand" : "the update's",
           runs, stopped, mixes);
    CHECK_EQ(mixes, 0);
    CHECK(runs > 500 / step && stopped > 100 / step);
    no_faults();
    free(before);
    free(cut);
}

/* The same cuts, and the start that mends them can not read one file: each of
 * the update's own texts and each program file by name, not by chance as
 * above. PENDING.TXT stays, no file is touched, nothing restarts, the page has
 * the error; the next start, the card read again, makes one version whole. */
static void test_named_unread(int op, int record)
{
    static const char *const marks[] = { SDP_UPD_PENDING, SDP_UPD_KEPT, SDP_UPD_INSTALL, SDP_UPD_PREV };
    uint8_t *before = malloc(image_size), *cut = malloc(image_size);
    int seen[6] = { 0 }, done = 0;
    long k;

    r1_card(record, 1);
    if (op) {
        CHECK_EQ(install(&r2, 1, 0), 0);
        unit_power_off();
    }
    memcpy(before, image, image_size);
    for (k = 0; !done; k++) {
        memcpy(image, before, image_size);
        power_on();
        no_faults();
        unit_power_off();
        changed = 0;
        radio_vd_mv = 7400;
        if (op)
            upd_radio_init(2);
        writes = 0;
        cut_at = k;
        if (op)
            upd_rollback();
        else
            install(&r2, 1, 0);
        done = writes <= k;
        power_on();
        if (!on_card(SDP_UPD_PENDING))
            continue;
        memcpy(cut, image, image_size);
        for (int f = 0; f < 6; f++) {
            struct upd_run_status s;
            char p[UPD_PATH];
            uint32_t c, size;
            int ok = 1;

            memcpy(image, cut, image_size);
            power_on();
            if (f < 4)
                bookkeeping_path(p, sizeof p, marks[f]);
            else
                format(p, sizeof p, "%s", paths[f == 4 ? 0 : 2]);
            if (find(p, &c, &size) || !size)
                continue;               /* not there at this cut */
            seen[f]++;
            unit_power_off();
            changed = 0;
            host_rtos_ticks = 1000;
            writes = 0;
            bad_sector = cluster_lba(c);
            upd_run_start();
            upd_run_status(&s);
            ok = s.start_err < 0 && !unit_restarts;
            power_on();                 /* the sector read again */
            ok = ok && on_card(SDP_UPD_PENDING);
            for (int i = 0; i < FILES; i++) {
                long now = get_file(paths[i]);
                uint8_t *was = now > 0 ? malloc((size_t)now) : 0;

                if (was)
                    memcpy(was, back, (size_t)now);
                /* against the card before that start */
                uint8_t *after = malloc(image_size);
                memcpy(after, image, image_size);
                memcpy(image, cut, image_size);
                power_on();
                if (get_file(paths[i]) != now || (was && memcmp(was, back, (size_t)now)))
                    ok = 0;
                memcpy(image, after, image_size);
                power_on();
                free(after);
                free(was);
            }
            if (!ok)
                printf("test_upd_run: %s cut at write %ld, %s unreadable: start error %d, restarts %d, PENDING %d\n",
                       op ? "GO BACK" : "an install", k, p, s.start_err, unit_restarts, on_card(SDP_UPD_PENDING));
            CHECK(ok);
            start();
            start();
            power_on();
            CHECK(which_set(&r1, &r2) && !on_card(SDP_UPD_PENDING));
        }
    }
    printf("test_upd_run: %s cut at each of %ld writes (%s), then one file unreadable: PENDING %d, KEPT %d, "
           "INSTALLD %d, PREVIOUS %d, APP.BIN %d, DSPPROG.BIN %d times\n", op ? "GO BACK" : "an install", k,
           record ? "INSTALLD.TXT there" : "first online update", seen[0], seen[1], seen[2], seen[3], seen[4], seen[5]);
    CHECK(seen[0] && seen[1] && seen[4] && seen[5]);
    CHECK(!record || (op ? seen[3] : seen[2]));
    no_faults();
    free(before);
    free(cut);
}

/* One read of the start that mends a cut fails, and the next try of it goes:
 * mended in that start, not put off, and the card was left alone for a
 * moment before the second try. (A read inside a write, fs/fat.c's own, is
 * not tried again: that action failed, and the next start does it.) */
static void test_passing_error(int op, int step)
{
    uint8_t *before = malloc(image_size), *cut = malloc(image_size);
    long runs = 0, off = 0, fast = 0, k;
    int done = 0;

    r1_card(1, 1);
    if (op) {
        CHECK_EQ(install(&r2, 1, 0), 0);
        unit_power_off();
    }
    memcpy(before, image, image_size);
    for (k = 0; !done; k += 3) {
        int all = 0;

        memcpy(image, before, image_size);
        power_on();
        no_faults();
        unit_power_off();
        changed = 0;
        radio_vd_mv = 7400;
        if (op)
            upd_radio_init(2);
        writes = 0;
        cut_at = k;
        if (op)
            upd_rollback();
        else
            install(&r2, 1, 0);
        done = writes <= k;
        power_on();
        if (!on_card(SDP_UPD_PENDING))
            continue;
        memcpy(cut, image, image_size);
        for (long j = k % step; !all; j += step) {
            memcpy(image, cut, image_size);
            power_on();
            unit_power_off();
            changed = 0;
            host_rtos_ticks = 1000;
            reads = rushed = 0;
            fail_read = j;
            upd_run_start();
            all = reads <= j;
            power_on();
            runs++;
            if (on_card(SDP_UPD_PENDING))
                off++;
            else
                fast += rushed;         /* the second try was the one that worked */
        }
    }
    printf("test_upd_run: %s cut, then one read that fails once: %ld runs, put off %ld, tried again at once %ld\n",
           op ? "GO BACK" : "an install", runs, off, fast);
    CHECK(runs > 100);
    CHECK(off * 20 < runs);              /* a third of them before */
    CHECK_EQ(fast, 0);
    no_faults();
    free(before);
    free(cut);
}

/* A card that can not be read: not known if an update was cut, so the page
 * must not say that one was */
static void test_card_unread(void)
{
    struct upd_run_status s;

    r1_card(0, 1);                      /* never an update on this radio */
    card_dead = 1;
    writes = 0;
    host_rtos_ticks = 1000;
    upd_run_start();
    card_dead = 0;
    upd_run_status(&s);
    CHECK_EQ(s.start_err, UPD_E_CARD);
    CHECK_EQ(s.unread, 1);
    CHECK_EQ(s.trial_err, 0);
    CHECK_EQ(writes, 0);
    CHECK_EQ(unit_restarts, 0);
    power_on();
    start();
    upd_run_status(&s);
    CHECK_EQ(s.start_err, 0);
    CHECK_EQ(s.unread, 0);
    /* one passing error at each read: nothing to say */
    for (long j = 0, all = 0; !all; j++) {
        power_on();
        unit_power_off();
        reads = 0;
        fail_read = j;
        upd_run_start();
        all = reads <= j;
        upd_run_status(&s);
        CHECK_EQ(s.start_err, 0);
        CHECK_EQ(s.trial_err, 0);
    }
    power_on();
    /* a cut update there is still one: PENDING.TXT found, KEPT.TXT not read */
    writes = 0;
    cut_at = 90;
    install(&r2, 1, 0);
    power_on();
    CHECK(on_card(SDP_UPD_PENDING));
    {
        char p[UPD_PATH];
        uint32_t c, size;

        bookkeeping_path(p, sizeof p, SDP_UPD_KEPT);
        CHECK_EQ(find(p, &c, &size), 0);
        unit_power_off();
        bad_sector = cluster_lba(c);
        upd_run_start();
        upd_run_status(&s);
        CHECK_EQ(s.start_err, UPD_E_CARD);
        CHECK_EQ(s.unread, 0);
    }
    power_on();
    no_faults();
}

/* GO BACK with an offer on the page and nothing to go back to: refused, and
 * the offer is the same one after it */
static void test_offer_kept(void)
{
    struct upd_run_status a, b;

    r1_card(1, 0);
    net_serve(&r2);
    upd_end();
    unit_seq = 1;
    radio_vd_mv = 7400;
    CHECK_EQ(upd_run_ask(UPR_CHECK, 0), 0);
    unit_run_all(0);
    upd_run_status(&a);
    CHECK(a.offered);
    CHECK_EQ(a.info.seq, 2);
    CHECK_EQ(upd_run_ask(UPR_ROLLBACK, 0), 0);
    unit_run_all(0);
    upd_run_status(&b);
    CHECK_EQ(b.result, -8);
    CHECK(b.offered);
    CHECK_EQ(b.info.seq, 2);
    CHECK_EQ(b.info.verdict, a.info.verdict);
    CHECK_EQ(upd_run_ask(UPR_GET, 0), 0);
    unit_run_all(0);
    CHECK_EQ(upd_run_result(), 0);
    CHECK_EQ(upd_run_ask(UPR_INSTALL, 0), 0);
    unit_run_all(0);
    CHECK_EQ(upd_run_result(), 0);
    CHECK_EQ(which_set(&r1, &r2), 2);
}

/* DOWNLOAD in the background: the other card jobs go on in every turn it
 * lends the card, on the same card, and neither harms the other's files */
static uint32_t wrote, swap_at;
static struct fat_stream other;
static uint8_t part64[65536] __attribute__((aligned(4)));

static void other_jobs(void)
{
    uint32_t dir, size;
    char line[16];
    int n;

    n = format(line, sizeof line, "%u\r\n", (unsigned)wrote);
    CHECK_EQ(fat_find_in(0, "IC-705", 1, &dir, &size), 0);
    CHECK_EQ(fat_append(dir, "OTHER.TXT", (const uint8_t *)line, (uint32_t)n, 0x5B99, 0x6123), 0);
    if (wrote < 3)                      /* and a recording under way, in parts */
        CHECK_EQ(fat_stream_add(&other, part64, sizeof part64), 0);
    wrote++;
}

static void swap_card(void)
{
    if (unit_lent_turns == swap_at)
        card_opens++;
}

static void test_background(void)
{
    static uint8_t seen[1 << 20] __attribute__((aligned(4)));
    struct upd_run_status s;
    uint32_t dir, cl, size, n = 0;

    r1_card(1, 0);
    net_serve(&r2);
    upd_end();
    unit_seq = 1;
    radio_vd_mv = 7400;
    memset(&other, 0, sizeof other);
    memset(part64, 0x5A, sizeof part64);
    wrote = unit_lent_turns = 0;
    CHECK_EQ(upd_run_ask(UPR_CHECK, 0), 0);
    unit_run_all(0);
    CHECK_EQ(unit_lent_turns, 0);       /* CHECK never lends */
    CHECK_EQ(upd_run_ask(UPR_GET, 0), 0);
    unit_run_all(other_jobs);
    upd_run_status(&s);
    CHECK_EQ(s.result, 0);
    CHECK_EQ(s.downloaded, 1);
    CHECK_EQ(s.ended, 2);
    CHECK(unit_lent_turns >= 4);        /* once a file at least */
    CHECK(wrote >= 1);
    CHECK_EQ(unit_card_work, 0);        /* key-ups may go on after it */
    CHECK_EQ(fat_find_in(0, "IC-705", 1, &dir, &size), 0);
    CHECK_EQ(fat_stream_end(&other, dir, "OTHER.WAV", 0x5B99, 0x6123), 0);
    CHECK_EQ(fat_find_in(dir, "OTHER.WAV", 0, &cl, &size), 0);
    CHECK_EQ(size, (wrote < 3 ? wrote : 3) * sizeof part64);
    CHECK_EQ(fat_load(cl, size, seen, sizeof seen), 0);
    for (uint32_t i = 0; i < size; i++)
        n += seen[i] == 0x5A;
    CHECK_EQ(n, size);
    CHECK_EQ(fat_find_in(dir, "OTHER.TXT", 0, &cl, &size), 0);
    CHECK_EQ(fat_load(cl, size, seen, sizeof seen), 0);
    n = 0;
    for (uint32_t i = 0; i < size; i++)
        n += seen[i] == '\n';
    CHECK_EQ(n, wrote);
    CHECK(fsck());
    CHECK_EQ(upd_run_ask(UPR_INSTALL, 0), 0);
    unit_run_all(0);
    CHECK_EQ(upd_run_result(), 0);
    CHECK_EQ(which_set(&r1, &r2), 2);
    CHECK(fsck());

    /* the card opened again under it, at one turn and another: it stops,
       writes no more, and the next start clears up */
    for (uint32_t at = 1; at < 8; at++) {
        r1_card(1, 0);
        net_serve(&r2);
        upd_end();
        unit_seq = 1;
        radio_vd_mv = 7400;
        CHECK_EQ(upd_run_ask(UPR_CHECK, 0), 0);
        unit_run_all(0);
        unit_lent_turns = 0;
        swap_at = at;
        CHECK_EQ(upd_run_ask(UPR_GET, 0), 0);
        unit_run_all(swap_card);
        upd_run_status(&s);
        if (at <= 4)
            CHECK(s.result < 0);
        if (s.downloaded)
            continue;                   /* over before that turn */
        CHECK_EQ(unit_card_work, 0);
        CHECK_EQ(which_set(&r1, &r2), 1);
        start();
        CHECK_EQ(which_set(&r1, &r2), 1);
        CHECK(fsck());
    }
    power_on();
    no_faults();
}

/* packed files that unpack to other bytes than the signed manifest's: that
 * DOWNLOAD fails, the next one asks for the plain files and is whole */
static void test_packed_then_plain(void)
{
    struct upd_run_status s;
    int packs;

    r1_card(1, 0);
    net_packed = 1;
    net_packs = 0;
    net_serve(&r2);
    net_bad_file = 1;
    upd_end();
    unit_seq = 1;
    radio_vd_mv = 7400;
    CHECK_EQ(upd_run_ask(UPR_CHECK, 0), 0);
    unit_run_all(0);
    CHECK_EQ(upd_run_ask(UPR_GET, 0), 0);
    unit_run_all(0);
    upd_run_status(&s);
    CHECK(s.result < 0);
    CHECK_EQ(s.downloaded, 0);
    CHECK(net_packs >= 1);
    CHECK_EQ(which_set(&r1, &r2), 1);
    packs = net_packs;
    net_bad_file = -1;
    CHECK_EQ(upd_run_ask(UPR_CHECK, 0), 0);
    unit_run_all(0);
    CHECK_EQ(upd_run_ask(UPR_GET, 0), 0);
    unit_run_all(0);
    upd_run_status(&s);
    CHECK_EQ(s.result, 0);
    CHECK_EQ(s.downloaded, 1);
    CHECK_EQ(net_packs, packs);         /* not one packed */
    CHECK_EQ(upd_run_ask(UPR_INSTALL, 0), 0);
    unit_run_all(0);
    CHECK_EQ(upd_run_result(), 0);
    CHECK_EQ(which_set(&r1, &r2), 2);
    CHECK(fsck());
    net_packed = 0;
    power_on();
    no_faults();
}

/* a first online update cut, and KEPT.TXT lost: the kept files go back, what
 * the update added stays, and the page can say so until an install works */
static void test_mixed_said(void)
{
    struct upd_run_status s;
    int said = 0, done = 0;

    for (long k = 0; !done; k++) {
        char p[UPD_PATH];

        r1_card(0, 1);
        writes = 0;
        cut_at = k;
        install(&r2, 1, 0);
        done = writes <= k;
        power_on();
        if (!on_card(SDP_UPD_PENDING))
            continue;
        bookkeeping_path(p, sizeof p, SDP_UPD_KEPT);
        delete_path(p);
        start();
        start();
        upd_run_status(&s);
        CHECK(!on_card(SDP_UPD_PENDING));
        for (int i = 0; i < r1.n; i++)
            CHECK(holds(paths[i], r1.data[i], r1.size[i]));
        CHECK_EQ(s.mixed, get_file(paths[3]) >= 0);
        if (s.mixed && !said++) {
            unit_seq = 1;
            CHECK_EQ(install(&r2, 1, 0), 0);
            start();
            upd_run_status(&s);
            CHECK_EQ(s.mixed, 0);
            CHECK_EQ(which_set(&r1, &r2), 2);
        }
    }
    CHECK(said > 0);
}

/* MIXED.TXT there and the INSTALL that ends it cut at each of its writes:
 * once the starts after it have finished it, nothing is left to say; if
 * they went back, or it was cut in the download, it is still said */
static void test_mixed_ended(void)
{
    uint8_t *mixed = malloc(image_size);
    int done = 0, late = 0, back = 0;

    for (long k = 0; !done; k++) {      /* the first cut that leaves a new app */
        char p[UPD_PATH];

        r1_card(0, 1);
        writes = 0;
        cut_at = k;
        install(&r2, 1, 0);
        CHECK(writes > k);
        power_on();
        if (!on_card(SDP_UPD_PENDING))
            continue;
        bookkeeping_path(p, sizeof p, SDP_UPD_KEPT);
        delete_path(p);
        start();
        start();
        done = upd_mixed();
    }
    memcpy(mixed, image, image_size);
    done = 0;
    for (long k = 0; !done; k++) {
        memcpy(image, mixed, image_size);
        power_on();
        unit_power_off();
        changed = 0;
        unit_seq = 1;
        writes = 0;
        cut_at = k;
        install(&r2, 1, 0);
        done = writes <= k;
        power_on();
        start();
        start();
        CHECK(!on_card(SDP_UPD_PENDING));
        if (which_set(&r1, &r2) == 2) {
            CHECK_EQ(upd_mixed(), 0);
            late++;
        } else {
            CHECK_EQ(upd_mixed(), 1);
            back++;
        }
    }
    printf("test_upd_run: MIXED.TXT there, the next INSTALL cut: installed %d, back %d\n", late, back);
    CHECK(late > 2);
    CHECK(back > 2);
    free(mixed);
}

/* the same, and that start is cut too, at each of its writes: a new app
 * left is still said once the starts after it are done */
static void test_mixed_cut(void)
{
    uint8_t *cut = malloc(image_size);
    long runs = 0, left = 0, untold = 0;
    int done = 0;

    for (long k = 0; !done; k++) {
        char p[UPD_PATH];
        int all = 0;

        r1_card(0, 1);
        writes = 0;
        cut_at = k;
        install(&r2, 1, 0);
        done = writes <= k;
        power_on();
        if (!on_card(SDP_UPD_PENDING) || get_file(paths[3]) < 0)
            continue;
        bookkeeping_path(p, sizeof p, SDP_UPD_KEPT);
        delete_path(p);
        memcpy(cut, image, image_size);
        for (long j = 0; !all; j++) {
            struct upd_run_status s;

            memcpy(image, cut, image_size);
            power_on();
            unit_power_off();
            changed = 0;
            host_rtos_ticks = 1000;
            writes = 0;
            cut_at = j;
            upd_run_start();
            all = writes <= j;
            power_on();
            start();
            start();
            upd_run_status(&s);
            runs++;
            CHECK(!on_card(SDP_UPD_PENDING));
            if (get_file(paths[3]) >= 0) {
                left++;
                untold += !s.mixed;
            }
        }
    }
    printf("test_upd_run: KEPT.TXT lost and the mending cut too: %ld runs, a new app left %ld, not said %ld\n", runs, left, untold);
    CHECK(left > 0);
    CHECK_EQ(untold, 0);
    free(cut);
}

/* the job's own word, for app_switch_off (main.c): the card is its */
static void test_working(void)
{
    upd_set_working(1);
    host_rtos_ticks = 1000;
    CHECK_EQ(upd_run_off_wait(50), 0);
    upd_set_working(0);
    CHECK_EQ(upd_run_off_wait(50), 1);
    unit_power_off();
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
            unit_run_all(0);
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
    unit_run_all(0);
    upd_run_status(&s);
    CHECK_EQ(s.result, UPD_E_STATE);
    CHECK(!unit_holds_work());
    CHECK_EQ(upd_state(), 1);           /* still on offer */
    upd_end();
    net_serve(&r3);
    upd_end();
    CHECK_EQ(upd_run_ask(UPR_CHECK, 0), 0);
    unit_run_all(0);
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

/* UPD_PART=I/N in the environment: only every Nth test from the Ith on (0
 * the first), for N runs side by side, each in a folder of its own; without
 * it, all */
static int part_no;
static int mine(void)
{
    const char *p = getenv("UPD_PART");
    int i = 0, n = 1;

    if (p && (sscanf(p, "%d/%d", &i, &n) != 2 || n < 1 || i < 0 || i >= n)) {
        CHECK(!"UPD_PART is I/N");
        return 0;
    }
    return part_no++ % n == i;
}
#define PART(test) do { if (mine()) test; } while (0)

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
    PART(test_crash_loop());
    PART(test_transmit_on());
    PART(test_go_back());
    PART(test_ordinary_use());
    PART(test_by_hand());
    PART(test_count_left());
    PART(test_confirm());
    PART(test_two_trials());
    PART(test_beta_folder());
    PART(test_lost_writes(0, 0));
    PART(test_lost_writes(0, 1));
    PART(test_lost_writes(1, 0));
    PART(test_lost_writes(1, 1));
    PART(test_lost_reads(0));
    PART(test_lost_reads(1));
    PART(test_offer_kept());
    PART(test_background());
    PART(test_packed_then_plain());
    PART(test_mixed_said());
    PART(test_mixed_cut());
    PART(test_mixed_ended());
    PART(test_off_card_error());
    PART(test_card_unread());
    PART(test_passing_error(0, 3));
    PART(test_passing_error(1, 3));
    PART(test_working());
    PART(test_named_unread(0, 0));
    PART(test_named_unread(0, 1));
    PART(test_named_unread(1, 0));
    PART(test_named_unread(1, 1));
    /* every 23rd read, another one at each cut; UPD_EVERY=1 in the
     * environment: every read (about an hour) */
    {
        const char *every = getenv("UPD_EVERY");
        int step = every && atoi(every) > 0 ? atoi(every) : 23;

        PART(test_cut_then_unread(0, 0, 1, step));
        PART(test_cut_then_unread(0, 1, 1, step));
        PART(test_cut_then_unread(0, 1, 0, step));
        PART(test_cut_then_unread(1, 0, 1, step));
        PART(test_cut_then_unread(1, 1, 0, step));
        PART(test_cut_then_unread(2, 0, 1, step));
        PART(test_cut_then_unread(2, 1, 0, step));
    }
    PART(test_bad_swap());
    PART(test_no_way_back());
    PART(test_shared());
    unit_power_off();
    CHECK_EQ(heap_out, 0);
    CHECK_EQ(freed_live, 0);
    return check_done("test_upd_run");
}
