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
    CHECK_EQ(scanner_pass_s(6, 0), 1);
    CHECK_EQ(scanner_pass_s(0, 0), 0);
    CHECK_EQ(scanner_pass_s(200, 0), 30);
    CHECK_EQ(scanner_pass_s(6, 4), 4);                          /* four in a digital mode: 0.85 s each */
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

/* ------------------------------------------------------------ the card */

static uint8_t image[32 << 20], before[32 << 20];
static uint8_t text[80 * 1024] __attribute__((aligned(4)));
static struct scanner_keep keep;
static struct scanner_mem *m;

static void make_card(int folders)
{
    uint32_t cluster;
    FILE *fp;

    if (system("rm -f scanner_lists.img; mkfs.vfat -C -F 16 scanner_lists.img 32768 >/dev/null") ||
        !(fp = fopen("scanner_lists.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &cluster), 0);
    ic705_dir = cluster;
    if (folders)
        CHECK_EQ(sdp_start(), 0);
}

static uint32_t folder(const char *name)
{
    uint32_t d = 0;

    if (!strncmp(name, "SCANNER.", 8))
        CHECK_EQ(sdp_new_dir(SDP_CONFIG, &d), 0);
    else
        CHECK_EQ(sdp_new_dir(SDP_SCAN, &d), 0);
    return d;
}

static void put_file(const char *name, const char *t)
{
    unsigned n = (unsigned)strlen(t);

    if (t != (const char *)text)
        memcpy(text, t, n);
    CHECK_EQ(fat_done(fat_write(folder(name), name, text, n, 0x5B87, 0)), 0);
}

/* @name whole into text[], a 0 after it: its length, -1 none */
static int get_file(const char *name)
{
    uint32_t cluster, size;

    if (fat_find_in(folder(name), name, 0, &cluster, &size))
        return -1;
    if (size)
        CHECK_EQ(fat_load(cluster, size, text, sizeof text), 0);
    text[size] = 0;
    return (int)size;
}

static int is(const char *name, const char *t)
{
    return get_file(name) == (int)strlen(t) && !strcmp((char *)text, t);
}

static void close_(void)
{
    scanner_file_close(m);
    scanner_file_poll(now);
    CHECK_EQ(scanner_file_state(), SCNR_F_IDLE);
    m = 0;
}

/* the lists read, as the page does: keep what is then known; the result */
static int open_(int dirty)
{
    int wait, r;

    m = scanner_file_open(&wait, &keep, dirty, 1);
    CHECK(m != 0);
    scanner_file_poll(now);
    CHECK_EQ(scanner_file_state(), SCNR_F_LOADED);
    keep = m->keep;
    memcpy(&list, &m->list, sizeof list);
    r = m->result;
    return r;
}

static int look_(int dirty)
{
    int r = open_(dirty);

    close_();
    return r;
}

static void first(void)
{
    struct scanner_saved none;

    memset(&none, 0, sizeof none);
    scanner_keep_first(&keep, &none);
}

static int asked(int r)
{
    int a;

    CHECK_EQ(r, 0);
    CHECK_EQ(scanner_file_added(), SCNR_A_BUSY);
    CHECK_EQ(scanner_file_new("TWO"), -1);              /* one at a time */
    scanner_file_poll(now);
    a = scanner_file_added();
    CHECK_EQ(scanner_file_added(), SCNR_A_IDLE);        /* said once */
    return a;
}

static int save(void)
{
    int a;

    CHECK_EQ(scanner_file_keep(&keep), 0);
    CHECK_EQ(scanner_file_kept(), SCNR_A_BUSY);
    scanner_file_poll(now);
    a = scanner_file_kept();
    CHECK_EQ(scanner_file_kept(), SCNR_A_IDLE);
    return a;
}

static void on(const char *name, int is_on)
{
    int i = scanner_keep_find(&keep, name);

    CHECK(i >= 0);
    if (i >= 0)
        keep.l[i].on = (uint8_t)is_on;
}

static void fill(void)
{
    make_card(1);
    put_file("SCANNER.CSV", "155.9,FM,Old one,OWN\r\n");
    put_file("FIRE.CSV", FIRE);
    put_file("TOWN.CSV", TOWN);
    first();
}

static void test_found(void)
{
    long w;

    fill();
    put_file("README.TXT", "not a list\n");
    put_file("FIRE.OLD", "155.8,FM,older,OWN\n");
    memcpy(before, image, sizeof image);
    w = host_card_writes();
    CHECK_EQ(look_(0), SCNR_R_FILE);
    CHECK_EQ(keep.n, 3);                                /* found, in order, off; the first as it always was */
    CHECK_STR(keep.l[0].name, "SCANNER");
    CHECK_STR(keep.l[1].name, "FIRE");
    CHECK_STR(keep.l[2].name, "TOWN");
    CHECK_EQ(scanner_keep_on(&keep), 1);
    CHECK_EQ(list.n_from, 1);
    CHECK_EQ(list.n, 1);
    CHECK_STR(list.ch[0].name, "Old one");
    CHECK_EQ(host_card_writes(), w);                    /* looking writes nothing at all */
    CHECK(!memcmp(before, image, sizeof image));

    on("FIRE", 1);
    on("TOWN", 1);
    CHECK_EQ(look_(1), SCNR_R_FILE);
    CHECK_EQ(list.n_from, 3);
    CHECK_EQ(list.n, 8);
    CHECK_STR(scanner_from_id(&list, 2)->name, "TOWN");
    CHECK_EQ(host_card_writes(), w);

    /* remembered over power off */
    on("SCANNER", 0);
    keep.sets = 1u << SCNR_SET_WX;
    keep.l[2].lock[0] = 4;
    keep.l[2].lock_sig = 99;
    CHECK_EQ(save(), SCNR_A_DONE);
    first();
    CHECK_EQ(look_(0), SCNR_R_FILE);
    CHECK_EQ(keep.n, 3);
    CHECK(!keep.l[0].on && keep.l[1].on && keep.l[2].on);
    CHECK_EQ(keep.sets, 1u << SCNR_SET_WX);
    CHECK_EQ(keep.l[2].lock[0], 4);
    CHECK_EQ(keep.l[2].lock_sig, 99);
    CHECK_EQ(list.n_from, 2);
    CHECK(is("SCANNER.CSV", "155.9,FM,Old one,OWN\r\n") && is("FIRE.CSV", FIRE) && is("TOWN.CSV", TOWN));

    /* a change not on the card yet is not undone by reading it */
    on("FIRE", 0);
    look_(1);
    CHECK(!keep.l[1].on);

    /* only which there are */
    {
        int wait;

        m = scanner_file_open(&wait, &keep, 0, 0);
        scanner_file_poll(now);
        CHECK_EQ(m->keep.n, 3);
        CHECK_EQ(m->list.n, 0);
        close_();
    }

    /* more than nine: the first of the alphabet, every time the same */
    for (int i = 0; i < 9; i++) {
        char name[16];

        format(name, sizeof name, "M%d.CSV", 8 - i);
        put_file(name, "155.1,FM,x,G\n");
    }
    look_(0);
    CHECK_EQ(keep.n, SCNR_LISTS);
    CHECK_STR(keep.l[1].name, "FIRE");
    CHECK_STR(keep.l[2].name, "M0");
    CHECK_STR(keep.l[8].name, "M6");
}

static void test_changes(void)
{
    size_t used0;

    fill();
    used0 = host_heap_used;
    look_(0);
    CHECK_EQ(asked(scanner_file_new("RAIL")), SCNR_A_DONE);
    CHECK(is("RAIL.CSV", "FREQUENCY,MODE,NAME,GROUP,PRIORITY,LOCKOUT\r\n"));
    CHECK_EQ(asked(scanner_file_new("RAIL")), SCNR_A_THERE);
    CHECK_EQ(asked(scanner_file_new("FIRE")), SCNR_A_THERE);
    CHECK_EQ(asked(scanner_file_new("SCANNER")), SCNR_A_THERE);
    CHECK_EQ(asked(scanner_file_new("A/B")), SCNR_A_FAILED);
    look_(0);
    CHECK_EQ(keep.n, 4);
    on("RAIL", 1);
    look_(1);
    CHECK_EQ(scanner_from_id(&list, 2)->n, 0);          /* an empty one is a list */

    CHECK_EQ(asked(scanner_file_add("RAIL", 160215000, RADIO_FM, "Yard", "RAIL")), SCNR_A_DONE);
    CHECK_EQ(asked(scanner_file_add("RAIL", 160215000, RADIO_FM, "Yard", "RAIL")), SCNR_A_THERE);
    CHECK_EQ(asked(scanner_file_add("FIRE", 160215000, RADIO_FM, "Yard", "RAIL")), SCNR_A_DONE);        /* another list's own */
    look_(1);
    CHECK_EQ(scanner_from_id(&list, 2)->n, 1);
    CHECK(get_file("FIRE.OLD") > 0 && !strcmp((char *)text, FIRE));
    CHECK(is("SCANNER.CSV", "155.9,FM,Old one,OWN\r\n"));

    put_file("FIRE.CSV", FIRE);
    CHECK_EQ(asked(scanner_file_rename("FIRE", "TOWN")), SCNR_A_THERE);
    CHECK_EQ(asked(scanner_file_rename("FIRE", "SCANNER")), SCNR_A_THERE);
    CHECK_EQ(asked(scanner_file_rename("FIRE", "no")), SCNR_A_FAILED);
    CHECK_EQ(asked(scanner_file_rename("SCANNER", "X")), SCNR_A_FAILED);
    CHECK_EQ(asked(scanner_file_rename("NONE", "X")), SCNR_A_FAILED);
    CHECK_EQ(asked(scanner_file_rename("FIRE", "FD1")), SCNR_A_DONE);
    CHECK(is("FD1.CSV", FIRE) && get_file("FIRE.CSV") < 0 && get_file("FD1.OLD") > 0);

    CHECK_EQ(asked(scanner_file_delete("SCANNER")), SCNR_A_FAILED);
    CHECK_EQ(asked(scanner_file_delete("FD1")), SCNR_A_DONE);
    CHECK(get_file("FD1.CSV") < 0 && is("FD1.OLD", FIRE));      /* to be had back on a PC */
    CHECK_EQ(asked(scanner_file_delete("FD1")), SCNR_A_DONE);
    CHECK(is("FD1.OLD", FIRE));
    look_(0);
    CHECK_EQ(scanner_keep_find(&keep, "FD1"), -1);
    CHECK_EQ(host_heap_used, used0);

    /* a list too long, and one of rubbish: said, the others read */
    memset(text, 'x', 70000);
    text[70000] = 0;
    put_file("HUGE.CSV", (char *)text);
    put_file("JUNK.CSV", "\x01\x02\xFFnot a list\n,,,,\n155.1,FM,good,G\n");
    look_(0);
    on("HUGE", 1);
    on("JUNK", 1);
    CHECK_EQ(open_(1), SCNR_R_FILE);
    CHECK_STR(m->keep.l[m->bad_list].name, "HUGE");
    CHECK_EQ(m->bad_why, SCNR_R_BIG);
    close_();
    CHECK_EQ(list.n_from, 3);                           /* SCANNER, JUNK, RAIL */
    CHECK_STR(list.from[1].name, "JUNK");
    CHECK_EQ(list.from[1].n, 1);
    CHECK_EQ(list.from[1].bad, 2);

    /* STATE.TXT of rubbish: as if none, and the lists whole */
    put_file("STATE.TXT", "\xFF\xFFnonsense,1,2,3\nLIST\nLIST,SCANNER,9\n");
    first();
    CHECK_EQ(look_(0), SCNR_R_FILE);
    CHECK_EQ(scanner_keep_on(&keep), 1);
    CHECK_EQ(host_heap_used, used0);
}

static void test_trouble(void)
{
    struct scanner_keep was;

    /* the card out: nothing known is forgotten, nothing is done */
    fill();
    look_(0);
    on("TOWN", 1);
    was = keep;
    {
        uint32_t dir = ic705_dir;

        ic705_dir = 0;
        CHECK_EQ(look_(1), SCNR_R_NOCARD);
        CHECK(!memcmp(&was, &keep, sizeof was));
        CHECK_EQ(save(), SCNR_A_FAILED);
        CHECK_EQ(asked(scanner_file_new("X")), SCNR_A_FAILED);
        CHECK_EQ(asked(scanner_file_delete("FIRE")), SCNR_A_FAILED);
        CHECK_EQ(asked(scanner_file_rename("FIRE", "X")), SCNR_A_FAILED);
        CHECK_EQ(asked(scanner_file_add("FIRE", 160215000, RADIO_FM, "x", "G")), SCNR_A_FAILED);
        ic705_dir = dir;
    }
    /* a card that fails every write: the same */
    host_card_all_write_fail(1);
    CHECK_EQ(save(), SCNR_A_FAILED);
    CHECK_EQ(asked(scanner_file_new("X")), SCNR_A_FAILED);
    CHECK_EQ(asked(scanner_file_delete("FIRE")), SCNR_A_FAILED);
    CHECK_EQ(asked(scanner_file_rename("FIRE", "X")), SCNR_A_FAILED);
    CHECK_EQ(asked(scanner_file_add("FIRE", 160215000, RADIO_FM, "x", "G")), SCNR_A_FAILED);
    host_card_all_write_fail(0);
    CHECK_EQ(fat_mount(), 0);
    CHECK(is("FIRE.CSV", FIRE) && is("TOWN.CSV", TOWN));
    look_(1);
    CHECK_EQ(keep.n, 3);

    /* no SCAN folder (a card of an older version, put in later): one list, as
     * before; the first NEW makes the folder */
    make_card(0);
    {
        uint32_t home, config;

        CHECK_EQ(fat_mkdir(0, "SHACKBOX", 0x5B87, 0, &home), 0);
        CHECK_EQ(fat_mkdir(home, "CONFIG", 0x5B87, 0, &config), 0);
    }
    first();
    put_file("SCANNER.CSV", FIRE);
    CHECK_EQ(look_(0), SCNR_R_FILE);
    CHECK_EQ(list.n, 3);
    CHECK_EQ(keep.n, 1);
    CHECK_EQ(asked(scanner_file_new("TOWN")), SCNR_A_DONE);
    look_(0);
    CHECK_EQ(keep.n, 2);

    /* no list at all: as it was before too (the memories) */
    make_card(1);
    first();
    CHECK_EQ(look_(0), SCNR_R_NOFILE);
    CHECK_EQ(list.n, 0);
    CHECK_EQ(list.cfg.resume_ms, SCNR_RESUME_MS);
}

/* the power gone after each write in turn: after the next start every list
 * is there, whole, under its old name or its new one */
static void test_power_cut(void)
{
    for (int op = 0; op < 5; op++) {
        int done = 0;

        for (long cut = 0; cut < 60 && !done; cut++) {
            int r = 0, a, fire, other;

            fill();
            look_(0);
            CHECK_EQ(save(), SCNR_A_DONE);
            on("TOWN", 1);
            host_card_cut_after(cut);
            r = op == 0 ? scanner_file_new("NEW") : op == 1 ? scanner_file_rename("FIRE", "FD1") :
                op == 2 ? scanner_file_delete("FIRE") :
                op == 3 ? scanner_file_add("FIRE", 160215000, RADIO_FM, "x", "G") : scanner_file_keep(&keep);
            CHECK_EQ(r, 0);
            scanner_file_poll(now);
            a = op == 4 ? scanner_file_kept() : scanner_file_added();
            done = a == SCNR_A_DONE && cut >= host_card_writes();
            host_card_cut_after(-1);
            CHECK_EQ(fat_mount(), 0);
            first();
            CHECK_EQ(look_(0), SCNR_R_FILE);
            CHECK(is("SCANNER.CSV", "155.9,FM,Old one,OWN\r\n") && is("TOWN.CSV", TOWN));
            fire = is("FIRE.CSV", FIRE);
            other = op == 1 ? is("FD1.CSV", FIRE) : op == 2 ? is("FIRE.OLD", FIRE) : 0;
            if (op == 3 && !fire)
                fire = get_file("FIRE.CSV") > (int)sizeof FIRE && !strncmp((char *)text, FIRE, sizeof FIRE - 1);
            CHECK_EQ(fire + other, 1);                  /* one of the two, never both, never neither */
            CHECK(keep.l[0].on);                        /* what is on: the old or the new, never rubbish */
            CHECK(op == 4 || !keep.l[scanner_keep_find(&keep, "TOWN")].on);
            if (op == 4 && done)
                CHECK(keep.l[scanner_keep_find(&keep, "TOWN")].on);
            if (scanner_keep_find(&keep, "NEW") > 0)
                CHECK(is("NEW.CSV", "FREQUENCY,MODE,NAME,GROUP,PRIORITY,LOCKOUT\r\n"));
        }
        CHECK(done);
    }
}

int main(void)
{
    test_merge();
    test_not_twins();
    test_sets_with_lists();
    test_limits();
    test_keep();
    test_found();
    test_changes();
    test_trouble();
    test_power_cut();
    return check_done("test_scanner_lists");
}
