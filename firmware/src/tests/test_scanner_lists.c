/* SCAN > SCANNER with several lists at once (#293). The lists and the sets
 * that are on made into one pass: each part's own groups, lockouts and
 * times, one priority channel for all, a channel in two parts scanned once,
 * the limits; what is on, as text and back, a damaged file of it too. Then
 * on a card image: lists found, read, made, renamed, deleted, added to; a
 * card pulled out, a full one, a power cut, a bad file: never a list lost,
 * and the owner's files byte for byte as they were. Made-up channels. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/page_mem.c"
#include "radio.h"
#include "settings.h"
#include "../app/csv_edit.c"
#undef DATE
#include "../app/scanner.c"
#include "../app/scanner_sets.c"
#include "../app/scanner_log.c"
#undef LOG_TAG
#include "../app/scanner_file.c"

uint32_t ic705_dir;
int card_open(void) { return ic705_dir ? 0 : -1; }
int radio_can_tune(uint32_t hz) { return hz >= 30000 && hz < 470000000; }

static struct scanner_list list;
static struct scanner sc;
static uint32_t now, at_hz, open_hz;
static uint32_t seen[2000], n_seen;     /* every tune */

/* ------------------------------------------------------------ one pass of several */

static void put(int id, const char *name, const char *text)
{
    static struct scanner_rd rd;

    CHECK_EQ(scanner_from_begin(&list, id, name), 0);
    scanner_rd_more(&rd, &list, radio_can_tune);
    scanner_rd_feed(&rd, text, (int)strlen(text));
    scanner_rd_end(&rd);
    scanner_from_end(&list);
}

static void begin_(void)
{
    scanner_init(&sc, &list, &list.cfg);
    now = 1000;
    at_hz = open_hz = n_seen = 0;
    scanner_start(&sc, now);
}

static void run(uint32_t ms)
{
    for (uint32_t end = now + ms; now < end; now += 10) {
        uint32_t hz;
        int mode;

        if (scanner_poll(&sc, now, at_hz, at_hz == open_hz, &hz, &mode) & SCNR_EV_TUNE) {
            at_hz = hz;
            if (n_seen < 2000)
                seen[n_seen++] = hz;
        }
    }
}

static int times(uint32_t hz)
{
    int n = 0;

    for (uint32_t i = 0; i < n_seen; i++)
        n += seen[i] == hz;
    return n;
}

static const char FIRE[] = "SET,RESUME_S,5\n155.100,FM,Fire 1,FIRE,1,0\n155.200,FM,Fire 2,FIRE\n146.520,FM,Shared,CALL\n";
static const char TOWN[] = "155.300,FM,Town 1,FIRE\n146.520,FM,Also shared,HAM\n155.400,FM,Town 2,TOWN\n460.100,DMR,Digital,TOWN,1,0,1\n";

static void two(void)
{
    scanner_list_clear(&list);
    put(3, "FIRE", FIRE);
    put(5, "TOWN", TOWN);
}

static void test_merge(void)
{
    const struct scanner_from *f, *t;
    const struct scanner_ch *c;

    two();
    CHECK_EQ(scanner_list_twins(&list), 1);
    CHECK_EQ(list.n_from, 2);
    CHECK_EQ(list.n, 7);
    f = scanner_from_id(&list, 3);
    t = scanner_from_id(&list, 5);
    CHECK(f && t && !scanner_from_id(&list, 4));
    CHECK_STR(t->name, "TOWN");
    CHECK_EQ(f->n, 3);
    CHECK_EQ(t->n, 4);
    CHECK_EQ(f->n_g, 2);                                /* FIRE CALL; and TOWN's own FIRE, not the same one */
    CHECK_EQ(t->n_g, 3);
    CHECK_EQ(list.n_groups, 5);
    CHECK_STR(list.group[t->g0], "FIRE");
    CHECK(scanner_from_group(&list, t->g0) == t && scanner_from_group(&list, 0) == f && !scanner_from_group(&list, 5));
    CHECK_EQ(f->cfg.resume_ms, 5000);                   /* each its own times */
    CHECK_EQ(t->cfg.resume_ms, SCNR_RESUME_MS);

    begin_();
    CHECK_EQ(scanner_count(&sc), 6);
    CHECK_EQ(scanner_pass_s(6), 1);
    CHECK_EQ(scanner_pass_s(0), 0);
    CHECK_EQ(scanner_pass_s(200), 30);
    CHECK_EQ(scanner_pri(&sc, now), 0);                 /* one priority channel: FIRE's, not TOWN's too */
    run(60000);
    for (int i = 0; i < 7; i++)
        CHECK(times(list.ch[i].hz) > 10);
    CHECK(abs(times(146520000) - times(155300000)) <= 1);       /* once a pass */

    /* the first part's while its group is on; then the other's */
    open_hz = 146520000;
    for (int i = 0; i < 1000 && sc.state != SCNR_RECEIVING; i++)
        run(10);
    c = scanner_cur(&sc);
    CHECK_STR(c ? c->name : "", "Shared");
    CHECK_STR(c ? scanner_from_group(&list, c->group)->name : "", "FIRE");
    CHECK_EQ(scanner_cfg_now(&sc)->resume_ms, 5000);
    scanner_group_set(&sc, 1, 0, now);                  /* FIRE's CALL off */
    CHECK_EQ(scanner_count(&sc), 6);
    for (int i = 0; i < 1000 && sc.state != SCNR_RECEIVING; i++)
        run(10);
    c = scanner_cur(&sc);
    CHECK_STR(c ? c->name : "", "Also shared");
    CHECK_EQ(scanner_cfg_now(&sc)->resume_ms, SCNR_RESUME_MS);
    scanner_lockout(&sc, now);                          /* locked out: in the other list too, while this one is on */
    scanner_group_set(&sc, 1, 1, now);
    CHECK_EQ(scanner_locked(&sc), 1);
    CHECK_EQ(scanner_count(&sc), 5);
    n_seen = 0;
    run(30000);
    CHECK_EQ(times(146520000), 0);
    scanner_unlock_all(&sc);
    CHECK_EQ(scanner_count(&sc), 6);

    /* a signal is held as long as its own list says */
    open_hz = 155200000;
    for (int i = 0; i < 1000 && sc.state != SCNR_RECEIVING; i++)
        run(10);
    open_hz = 0;
    run(4000);
    CHECK_EQ(sc.state, SCNR_RECEIVING);
    run(1500);
    CHECK(sc.state != SCNR_RECEIVING);

    /* the first's priority channel off the air for good: the next list's */
    scanner_group_set(&sc, 0, 0, now);
    CHECK_EQ(list.ch[scanner_pri(&sc, now)].hz, 460100000);
}

/* not the same channel: another mode, another code, one found by itself */
static void test_not_twins(void)
{
    scanner_list_clear(&list);
    put(0, "A", "460.1,DMR,a,G,0,0,1\n460.2,AUTO,b,G\n155.1,FM,c,G\n155.1,FM,c again,G\n");
    put(1, "B", "460.1,DMR,a,G,0,0,2\n460.2,P25,b,G\n155.1,AM,c,G\n");
    put(2, "C", "460.1,DMR,a,G,0,0,1\n460.2,AUTO,b,G\n");
    CHECK_EQ(scanner_list_twins(&list), 2);
    begin_();
    CHECK_EQ(scanner_count(&sc), 7);
}

static void test_sets_with_lists(void)
{
    const struct scanner_from *f;
    int all;

    for (int plan = 0; plan < 3; plan++) {              /* every set of a region at once: all of each, none twice */
        int n = 0, groups = 0, parts = 0;

        for (int set = 0; set < SCNR_SET_N; set++) {
            n += scanner_set_list(&list, set, plan, radio_can_tune);
            groups += list.n_groups;
            parts += scanner_set_name(set, plan) != 0;
        }
        scanner_list_clear(&list);
        CHECK_EQ(scanner_sets_add(&list, 0xFFFF, plan, radio_can_tune), n);
        CHECK_EQ(list.n, n);
        CHECK_EQ(list.n_from, parts);
        CHECK_EQ(list.n_groups, groups);
        CHECK_EQ(scanner_list_twins(&list), 0);
        n = 0;
        for (int k = 0; k < list.n_from; k++) {
            n += list.from[k].n;
            for (int g = 0; g < list.from[k].n_g; g++)
                CHECK(list.group[list.from[k].g0 + g][0]);
        }
        CHECK_EQ(n, list.n);
        for (int i = 0; i < list.n; i++)
            for (int k = i + 1; k < list.n; k++)
                if (hz_at(&list, i) == hz_at(&list, k))
                    CHECK_EQ(hz_at(&list, i), 0);
        begin_();
        CHECK_EQ(scanner_count(&sc), list.n);
    }

    /* a repeater in a list and in 2 m FM: once, under the list's name */
    scanner_list_clear(&list);
    put(0, "HOME", "146.940,FM,My repeater,RPT\n155.1,FM,x,RPT\n");
    scanner_sets_add(&list, 1u << SCNR_SET_2M | 1u << SCNR_SET_FRS, SCNR_PLAN_AMERICAS, radio_can_tune);
    CHECK_EQ(list.n_from, 3);
    CHECK_EQ(scanner_list_twins(&list), 1);
    f = scanner_from_id(&list, SCNR_LISTS + SCNR_SET_2M);
    CHECK_STR(f ? f->name : "", "2 m FM");
    CHECK_EQ(f ? f->n : 0, 92);
    begin_();
    all = list.n;
    CHECK_EQ(scanner_count(&sc), all - 1);
    open_hz = 146940000;
    for (int i = 0; i < 6000 && sc.state != SCNR_RECEIVING; i++)
        run(10);
    CHECK_STR(scanner_cur(&sc)->name, "My repeater");
    scanner_lockout(&sc, now);
    CHECK_EQ(scanner_count(&sc), all - 2);              /* not as the set's either */
    scanner_unlock_all(&sc);
    scanner_group_set(&sc, 0, 0, now);                  /* HOME's group off: as the set's */
    CHECK_EQ(scanner_count(&sc), all - 2);
    for (int i = 0; i < 6000 && sc.state != SCNR_RECEIVING; i++)
        run(10);
    CHECK_STR(scanner_cur(&sc)->name, "146.9400");
    CHECK_STR(scanner_from_group(&list, scanner_cur(&sc)->group)->name, "2 m FM");
    scanner_lockout(&sc, now);
    scanner_groups_on(&sc);
    CHECK_EQ(scanner_count(&sc), all - 2);              /* the set's copy locked out: neither */
}

static char big[32 * 1024];

static int many(int n, uint32_t from)
{
    int k = 0;

    for (int i = 0; i < n; i++)
        k += format(big + k, 64, "%u,FM,c%d,G%d\n", (unsigned)(from + (unsigned)i * 12500u), i, i % 8);
    return k;
}

static void test_limits(void)
{
    char name[8];

    scanner_list_clear(&list);
    for (int i = 0; i < SCNR_LISTS; i++) {              /* nine lists of 205 lines each */
        many(205, 150000000u + (uint32_t)i * 1000000u % 30000000u + (uint32_t)i * 100u);
        format(name, sizeof name, "L%d", i);
        put(i, name, big);
    }
    CHECK_EQ(list.from[0].n, SCNR_MAX_CH);
    CHECK_EQ(list.from[0].bad, 5);
    CHECK_EQ(list.from[2].n, SCNR_MAX_CH);
    CHECK_EQ(list.from[3].n, 0);                        /* 600 in all */
    CHECK_EQ(list.from[3].bad, 205);
    CHECK_EQ(list.n, SCNR_LISTS_CH);
    CHECK_EQ(list.n_groups, 3 * 8);
    CHECK(scanner_sets_add(&list, 0xFFFF, SCNR_PLAN_AMERICAS, radio_can_tune) > 1000);  /* the sets whole all the same */
    CHECK_EQ(list.n_from, 15);
    CHECK_EQ(list.from[14].n, 35);                      /* FRS GMRS, named */
    scanner_list_twins(&list);
    begin_();
    CHECK(scanner_count(&sc) > 1600);
    run(5000);
    CHECK(n_seen > 10);
    scanner_list_clear(&list);
    for (int i = 0; i < SCNR_FROMS; i++)
        put(i, "P", "155.1,FM,x,G\n");
    CHECK_EQ(scanner_from_begin(&list, 99, "one more"), -1);

    /* a list given up half way: as if never begun */
    two();
    scanner_from_begin(&list, 7, "BAD");
    {
        struct scanner_rd rd;

        scanner_rd_more(&rd, &list, radio_can_tune);
        scanner_rd_feed(&rd, "SET,RESUME_S,9\n155.9,DMR,x,NEWGROUP,0,0,5\nrubbish\n", 52);
    }
    scanner_from_drop(&list);
    CHECK_EQ(list.n, 7);
    CHECK_EQ(list.n_groups, 5);
    CHECK_EQ(list.n_from, 2);
    CHECK_EQ(list.bad, 0);
    CHECK_EQ(list.code[7], 0);
    CHECK_EQ(list.cfg.resume_ms, SCNR_RESUME_MS);
}

/* ------------------------------------------------------------ what is kept */

static void test_keep(void)
{
    static struct scanner_keep k, back;
    struct scanner_saved sv;
    static char t[SCNR_KEEP_TEXT + 64];
    int n, i;

    /* an owner of one list: the groups and lockouts the settings had */
    scanner_list_clear(&list);
    {
        static struct scanner_rd rd;

        scanner_rd_init(&rd, &list, radio_can_tune);
        scanner_rd_feed(&rd, TOWN, sizeof TOWN - 1);
        scanner_rd_end(&rd);
    }
    scanner_init(&sc, &list, &list.cfg);
    sc.on[1] = 0;
    list.ch[2].flags |= SCNR_LOCK;
    scanner_saved_get(&sc, &sv);
    scanner_keep_first(&k, &sv);
    CHECK_EQ(k.n, 1);
    CHECK_EQ(k.l[0].on, 1);
    CHECK_STR(k.l[0].name, "SCANNER");
    scanner_list_clear(&list);
    put(4, "FIRE", FIRE);
    put(0, "SCANNER", TOWN);                            /* now the second part of two */
    begin_();
    CHECK_EQ(scanner_from_apply(&sc, scanner_from_id(&list, 0), &k.l[0]), SCNR_SAVED_GROUPS | SCNR_SAVED_LOCKS);
    CHECK_EQ(scanner_groups_off(&sc), 1);
    CHECK_EQ(sc.on[3], 0);
    CHECK(list.ch[5].flags & SCNR_LOCK);
    CHECK_EQ(scanner_locked(&sc), 1);
    CHECK_EQ(scanner_from_apply(&sc, scanner_from_id(&list, 4), &k.l[0]), 0);   /* not another list's */

    /* names, in the alphabet's order after the first */
    CHECK_EQ(scanner_keep_add(&k, "TOWN"), 1);
    CHECK_EQ(scanner_keep_add(&k, "AIR"), 1);
    CHECK_EQ(scanner_keep_add(&k, "FIRE_2"), 2);
    CHECK_EQ(scanner_keep_add(&k, "FIRE_2"), -1);
    CHECK_EQ(scanner_keep_add(&k, "SCANNER"), -1);
    for (i = 0; i < 6; i++) {
        static const char *const no[] = { "", "NINECHARS", "a", "A B", "A/B", "A.B" };

        CHECK_EQ(scanner_list_name_ok(no[i]), 0);
        CHECK_EQ(scanner_keep_add(&k, no[i]), -1);
    }
    CHECK_EQ(scanner_keep_find(&k, "TOWN"), 3);
    CHECK_EQ(scanner_keep_find(&k, "NONE"), -1);
    k.l[3].on = 1;
    CHECK_EQ(scanner_keep_on(&k), 2);
    k.sets = 0x25;
    scanner_from_get(&sc, scanner_from_id(&list, 4), &k.l[3]);

    n = scanner_keep_text(t, SCNR_KEEP_TEXT, &k);
    CHECK_EQ(n, strlen(t));
    memset(&back, 0x5A, sizeof back);
    CHECK_EQ(scanner_keep_read(&back, t, n), 1);
    CHECK_EQ(back.n, 4);
    CHECK_EQ(back.sets, 0x25);
    for (i = 0; i < 4; i++) {
        CHECK_STR(back.l[i].name, k.l[i].name);
        CHECK_EQ(back.l[i].on, k.l[i].on);
        CHECK_EQ(back.l[i].groups_off, k.l[i].groups_off);
        CHECK_EQ(back.l[i].lock_sig, k.l[i].lock_sig);
        CHECK_EQ(back.l[i].group_sig, k.l[i].group_sig);
        CHECK(!memcmp(back.l[i].lock, k.l[i].lock, sizeof k.l[i].lock));
    }
    scanner_keep_drop(&k, 0);                           /* the first stays */
    CHECK_EQ(k.n, 4);
    scanner_keep_drop(&k, 1);
    CHECK_STR(k.l[1].name, "FIRE_2");
    CHECK_EQ(k.n, 3);

    /* the longest there can be fits */
    for (i = 0; i < 20; i++) {
        char name[12];

        format(name, sizeof name, "LIST%04d", i);
        scanner_keep_add(&k, name);
    }
    CHECK_EQ(k.n, SCNR_LISTS);
    memset(k.l[0].lock, 0xFF, sizeof k.l[0].lock);
    for (i = 0; i < SCNR_LISTS; i++) {
        k.l[i].group_sig = k.l[i].lock_sig = 0xFFFF;
        k.l[i].groups_off = 0xFF;
    }
    k.sets = 0xFFFF;
    n = scanner_keep_text(t, sizeof t, &k);
    CHECK(n > 700 && n < SCNR_KEEP_TEXT);

    /* damaged: cut anywhere, a byte changed anywhere, rubbish: never more
     * than is there, never a name that is none, SCANNER always the first */
    for (int cut = 0; cut < n; cut++) {
        char was = t[cut];

        scanner_keep_read(&back, t, cut);
        CHECK(back.n >= 1 && back.n <= SCNR_LISTS);
        t[cut] = (char)(was ^ 0x15);
        scanner_keep_read(&back, t, n);
        t[cut] = was;
        CHECK_STR(back.l[0].name, "SCANNER");
        for (i = 0; i < back.n; i++)
            CHECK(scanner_list_name_ok(back.l[i].name) && back.l[i].on <= 1);
    }
    back = k;
    CHECK_EQ(scanner_keep_read(&back, "", 0), 0);       /* nothing in it: as it was */
    CHECK(!memcmp(&back, &k, sizeof k));
    CHECK_EQ(scanner_keep_read(&back, "LIST,FIRE,1,0,0,0,00\n", 21), 0);
    CHECK(!memcmp(&back, &k, sizeof k));
}

/* CARD */
int main(void)
{
    test_merge();
    test_not_twins();
    test_sets_with_lists();
    test_limits();
    test_keep();
    return check_done("test_scanner_lists");
}
