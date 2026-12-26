/* LOG SEND's whole LOAD flow (apps/logsend/logsend_ui.c, logsend_loc.c,
 * ui/entry.c, ui/popup.c) on a FAT card image with a made-up certificate and
 * the real library: touched and typed as the operator does. Above all that
 * the passwords are nowhere in this program's memory, on the screen or on the
 * card after every way out of every step, that an expired certificate is
 * refused only by a good date, and that without good random numbers nothing
 * is sealed. LVGL is lv_stub.h's; the worker's and the card's tasks are
 * stood in for here. No radio, no network, nothing sent. */
#include "host.h"

#ifdef LOGSEND_NO_LIB
#include <stdio.h>
int main(void)
{
    printf("test_logsend_flow: not run: no shackbox-modes PC build (SBX_MODES_HOST_LIB)\n");
    return check_done("test_logsend_flow");
}
#else
#include "FreeRTOS.h"
#include "host/lv_stub.h"
static void vTaskDelay(TickType_t t);
#include "../apps/logsend/logsend_ui.c"
#include "errors.h"
#include "gps.h"
#include "log_locs.h"
#include "remote.h"
#include "shackbox_tq8.h"

/* ------------------------------------------------------------ the radio */

static struct kit_date date;
static enum kit_date_src date_src;
static int mic, card_in = 1, wifi_on = 1, exited;
static int rnd_r;                       /* what the module answers */
static void (*while_waiting)(void);     /* ... and what happens before it does */
static int rnd_asked;

enum kit_date_src kit_date(struct kit_date *out) { *out = date; return date_src; }
int kit_guard_mic(void) { return mic; }
int kit_guard_card_in(void) { return card_in; }
void kit_net_get(struct kit_net *n) { memset(n, 0, sizeof *n); n->on = wifi_on; }
void gps_grid(char *out) { strcpy(out, "FN42ab"); }
int kit_random_source(uint8_t *out, int n, uint32_t ms)
{
    static uint32_t x = 1;

    rnd_asked++;
    if (while_waiting)
        while_waiting();
    for (int i = 0; i < n; i++)
        out[i] = (uint8_t)((x = x * 1664525u + 1013904223u) >> 16);
    return rnd_r;
}
void settings_read(size_t off, void *dst, size_t n)
{
    memset(dst, 0, n);
    if (off == offsetof(struct settings, ft8_call))
        strcpy(dst, "Q0XYZ");
}

/* the worker: its work is done when the test says so */
static void (*pending)(void);
static int is_over, hold;
void ls_job_init(void) {}
int ls_job_busy(void) { return pending != 0; }
int ls_job_start(void (*fn)(void))
{
    CHECK(!pending);
    pending = fn;
    return 0;
}
int ls_job_over(void)
{
    int r = is_over;

    is_over = 0;
    return r;
}
static void worker(void)
{
    static int at_work;                 /* the others go on while it waits (while_waiting) */

    if (!pending || at_work)
        return;
    at_work = 1;
    pending();
    at_work = 0;
    pending = 0;
    is_over = 1;
}
int ls_on_card(void (*fn)(void *), void *arg) { fn(arg); return 0; }
void ls_card_poll(void) {}

/* the screen's task, some turns of it */
static void turn(void)
{
    for (int i = 0; i < 4; i++) {
        if (!hold)
            worker();
        host_rtos_ticks += 5;
        logsend_ui_update();
        stub_turn();
    }
}
static void vTaskDelay(TickType_t t)    /* logsend_ui_forget waits: the screen goes on */
{
    host_rtos_ticks += t;
    logsend_ui_update();
}

/* ------------------------------------------------------------- the card */

/* a path given as a word on the command line */
#define TESTDATA_(p) #p
#define TESTDATA(p) TESTDATA_(p)

static uint8_t *image;
static long image_size;
static const char file_pass[] = "QTH FN42 4 LOWLANDS";          /* tools/shackbox-tq8/testdata/make.sh KEYSPASS */
static const char phrase[] = "FOUR PLAIN WORDS 73";
static const char pin[] = "80405173";
static uint8_t p12[4096] __attribute__((aligned(4)));
static uint32_t p12_len, cfg_dir;

static int card_has(const void *what, unsigned n)
{
    for (long i = 0; i + n <= image_size; i++)
        if (!memcmp(image + i, what, n))
            return 1;
    return 0;
}

static int make_card(void)
{
    FILE *f;
    uint32_t dir;

    if (system("rm -f flow.img; mkfs.vfat -C -F 16 flow.img 16384 >/dev/null") || !(f = fopen("flow.img", "rb")))
        return 0;
    image = malloc(16384 * 1024);
    image_size = (long)fread(image, 1, 16384 * 1024, f);
    fclose(f);
    remove("flow.img");
    host_card(image, (uint32_t)image_size);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5D97, 0, &dir), 0);
    ic705_dir = dir;
    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(sdp_new_dir(SDP_CONFIG, &cfg_dir), 0);
    if (!(f = fopen(TESTDATA(TQ8_TESTDATA) "/q0xyz_keyspass.p12", "rb")))
        return 0;
    p12_len = (uint32_t)fread(p12, 1, sizeof p12, f);
    fclose(f);
    return p12_len > 1000;
}

static void put_p12(void)
{
    CHECK_EQ(fat_done(fat_write(0, "Q0XYZ.P12", p12, p12_len, 0x5D97, 0)), 0);
}

/* the certificates in the store */
static int loaded(void)
{
    struct cert_io io;
    static struct cert_rec r[CERT_SLOTS];
    int used[CERT_SLOTS], e;

    cert_store_card_io(&io);
    return cert_store_list(&io, r, used, &e);
}

/* ------------------------------------------------------ nothing left of it */

extern char __data_start, _end;         /* every byte this program keeps: the app's, ui/entry.c's, the screen's */

static __attribute__((no_sanitize("address"))) const char *left_of(const char *secret, unsigned n)
{
    for (const char *p = &__data_start; p + n <= &_end; p++) {
        unsigned i = 0;

        while (i < n && p[i] == secret[i])
            i++;
        if (i == n)
            return p;
    }
    return 0;
}

/* no password, in RAM, on the screen or on the card. The first half of each
 * is looked for too: the seal typed once, a word half typed. */
static void check_gone(int line)
{
    static const char *const what[3] = { file_pass, phrase, pin };

    for (int i = 0; i < 3; i++) {
        unsigned n = strlen(what[i]);

        if (left_of(what[i], n) || left_of(what[i], n / 2)) {
            printf("line %d: \"%s\" is still in RAM\n", line, what[i]);
            CHECK(!"the password is gone from RAM");
        }
        CHECK(!card_has(what[i], n));
        CHECK(!stub_shows(what[i]));
    }
    CHECK_EQ(u.load.p12_len, 0);
    for (unsigned i = 0; i < sizeof u.load.p12; i++)
        if (u.load.p12[i]) {
            printf("line %d\n", line);
            CHECK(!"the .p12 is gone from RAM");
            break;
        }
    CHECK(!holding());
    CHECK(!ui_entry_now());
}

/* a secret's keys are open: the web page sees none */
static void check_masked(const char *secret)
{
    CHECK(ui_entry_now());
    CHECK(!ui_entry_web_open());
    CHECK_STR(ui_entry_web_text(), "");
    CHECK_STR(ui_entry_web_title(), "");
    CHECK(!ui_entry_web_key('A') && !ui_entry_web_key('\n'));
    CHECK(!stub_shows(secret));
    CHECK(stub_shows("*****"));
}

/* ------------------------------------------------------------ the operator */

static void touch(const char *name)
{
    if (!stub_touch(name)) {
        printf("no key \"%s\"\n", name);
        CHECK(!"the key is there");
    }
    turn();
}

static void type(const char *t, int all)
{
    char k[2] = { 0, 0 };
    int n = (int)strlen(t);

    for (int i = 0; i < (all ? n : n - 2); i++) {
        k[0] = t[i];
        if (!stub_touch(t[i] == ' ' ? tr(STR_ENTRY_SPACE) : k))
            CHECK(!"the letter's key is there");
    }
    check_masked(t);
    if (all)
        touch(tr(STR_ENTRY_ENT));
}

static void leave(void) { exited++; }

static void open_app(void)
{
    logsend_ui_build((lv_obj_t *)&stub_page, 24, leave);
    turn();
    CHECK_EQ(u.sc, SC_LIST);
}

/* as far as step @to, from the list */
enum { AT_PASS, AT_CONFIRM, AT_PLACE, AT_SEAL, AT_FIRST, AT_AGAIN, AT_DONE, STEPS };
static void go_to(int to)
{
    CHECK_EQ(u.sc, SC_LIST);
    touch(T(KEY_LOAD_NEW));
    touch(T(KEY_CARD));
    touch("Q0XYZ.P12");
    CHECK_EQ(u.sc, SC_PASS);
    if (to == AT_PASS) {
        type(file_pass, 0);
        return;
    }
    type(file_pass, 1);
    CHECK_EQ(u.sc, SC_CONFIRM);
    CHECK(stub_shows("Q0XYZ") && stub_shows("291"));
    if (to == AT_CONFIRM)
        return;
    touch(T(KEY_MINE));
    CHECK_EQ(u.sc, SC_LOCATION);
    CHECK(stub_shows("FN42ab"));
    if (to == AT_PLACE)
        return;
    touch(T(KEY_SAVE));
    CHECK_EQ(u.sc, SC_SEAL);
    if (to == AT_SEAL)
        return;
    touch(T(KEY_PHRASE));
    type(phrase, to != AT_FIRST);
    if (to == AT_FIRST)
        return;
    CHECK(ui_entry_now());
    type(phrase, to != AT_AGAIN);
    if (to == AT_AGAIN)
        return;
    CHECK_EQ(u.sc, SC_DONE);
}

/* the ways out */
static void by_exit(void)               /* EXIT, as often as it takes */
{
    int n = 0;

    while (logsend_ui_back() && n < 9)
        n++;
    CHECK(n && n < 9);
}
static void by_menu(void)               /* MENU, "exit": the page closed */
{
    logsend_ui_closed();
    CHECK(!u.built);
}
static void by_time(void)
{
    u.step_ms -= LOGSEND_IDLE_MS;
    stub_idle_ms = LOGSEND_IDLE_MS;
    turn();
    stub_idle_ms = 0;
    CHECK(stub_shows(T(WHY_LATE)));
}
static void by_mic(void)
{
    mic = 1;
    turn();
    mic = 0;
    CHECK(stub_shows(T(WHY_MIC)));
}
static void by_card(void)
{
    card_in = 0;
    host_rtos_ticks += 600;
    logsend_ui_card_poll();
    turn();
    card_in = 1;
    CHECK(stub_shows(T(WHY_CARD_OUT)));
}
static void by_power(void)              /* POWER, "restart", "boot": the other task's */
{
    logsend_ui_forget();
}
static void (*const ways[])(void) = { by_exit, by_menu, by_time, by_mic, by_card, by_power };
#define WAYS ((int)(sizeof ways / sizeof ways[0]))

static void again(void)                 /* the page as at a start */
{
    if (u.built) {
        turn();
        ui_popup_close_all();
        logsend_ui_closed();
    }
    stub_turn();
    lv_obj_clean((lv_obj_t *)&stub_page);
    memset(&u, 0, sizeof u);
    pending = 0;
    is_over = hold = 0;
    while_waiting = 0;
    open_app();
}

static void every_way_out(void)
{
    for (int step = AT_PASS; step <= AT_AGAIN; step++)
        for (int w = 0; w < WAYS; w++) {
            if (ways[w] == by_time || ways[w] == by_mic || ways[w] == by_card)
                CHECK(step >= AT_PASS);
            go_to(step);
            CHECK(holding());
            ways[w]();
            check_gone(step * 100 + w);
            CHECK_EQ(loaded(), 0);
            again();
        }

    /* a file being read when it is left: wiped when the sums are over, and
     * what came of them thrown away */
    for (int w = 0; w < WAYS; w++) {
        go_to(AT_PASS);
        type(file_pass + sizeof file_pass - 3, 0);              /* its last letters */
        stub_touch("D");
        stub_touch("S");
        ui_popup_close_all();
        turn();
        touch(T(KEY_TYPE));
        type(file_pass, 0);
        stub_touch("D");
        stub_touch("S");
        hold = 1;
        touch(tr(STR_ENTRY_ENT));
        CHECK_EQ(u.sc, SC_WORK);
        CHECK(logsend_ui_busy());
        if (ways[w] == by_exit) {
            CHECK_EQ(logsend_ui_back(), 1);
            CHECK_EQ(u.sc, SC_LIST);
        } else if (ways[w] == by_time) {        /* the sums' own time does not count */
            u.step_ms -= LOGSEND_IDLE_MS;
            stub_idle_ms = LOGSEND_IDLE_MS;
            turn();
            stub_idle_ms = 0;
            CHECK_EQ(u.sc, SC_WORK);
            by_mic();
        } else {
            ways[w]();
        }
        hold = 0;
        worker();
        if (u.built)
            turn();
        else
            logsend_ui_forget();                /* app_kit's leaving comes after the page closed */
        CHECK(u.sc != SC_CONFIRM);
        check_gone(1000 + w);
        again();
    }

    /* the same while the seal waits for its random numbers: gone at once,
     * and no seal is made */
    for (int w = 0; w < WAYS; w++) {
        if (ways[w] == by_time)
            continue;
        go_to(AT_AGAIN);
        ui_popup_close_all();
        turn();
        touch(T(KEY_PHRASE));
        type(phrase, 1);
        while_waiting = ways[w];
        type(phrase, 1);
        while_waiting = 0;
        if (!u.built)
            logsend_ui_forget();
        turn();
        CHECK(u.sc != SC_DONE);
        CHECK_EQ(loaded(), 0);
        check_gone(2000 + w);
        again();
    }
}

static void wrong_ones(void)
{
    /* a wrong password: said, that one wiped, asked again */
    touch(T(KEY_LOAD_NEW));
    touch(T(KEY_CARD));
    touch("Q0XYZ.P12");
    type(phrase, 1);
    CHECK_EQ(u.sc, SC_PASS);
    CHECK(stub_shows(T(WHY_PASSWORD)));
    CHECK(!left_of(phrase, sizeof phrase - 1));
    touch(T(KEY_TYPE));
    type(file_pass, 1);
    CHECK_EQ(u.sc, SC_CONFIRM);
    touch(T(KEY_MINE));
    touch(T(KEY_SAVE));

    /* the new one: too short, then not the same twice */
    touch(T(KEY_PHRASE));
    type("SHORT ONE", 1);
    CHECK(stub_shows(T(WHY_PHRASE_SHORT)) && !ui_entry_now());
    touch(T(KEY_PHRASE));
    type(phrase, 1);
    type("FOUR PLAIN WORDS 74", 1);
    CHECK(stub_shows(T(WHY_NO_MATCH)));
    CHECK_EQ(u.sc, SC_SEAL);
    CHECK(!left_of(phrase, sizeof phrase - 1) && !left_of("FOUR PLAIN WORDS 74", 19));
    /* the repeat's keys shut: the first one is not kept for later */
    touch(T(KEY_PHRASE));
    type(phrase, 1);
    ui_popup_close();
    turn();
    CHECK(!left_of(phrase, sizeof phrase - 1));

    /* a PIN: warned first, digits, masked, twice */
    touch(T(KEY_PIN));
    CHECK(!ui_entry_now() && stub_shows(T(SEAL_PIN_WARN)));
    touch(T(KEY_PIN_SURE));
    type("12345", 1);
    CHECK(stub_shows(T(WHY_PIN_SHORT)));
    touch(T(KEY_PIN_SURE));
    type(pin, 1);
    type(pin, 1);
    CHECK_EQ(u.sc, SC_DONE);
    CHECK_EQ(loaded(), 1);
    check_gone(3000);
    touch(T(KEY_KEEP));
    CHECK_EQ(u.sc, SC_LIST);
    CHECK(stub_shows("Q0XYZ"));
    /* removed: asked twice */
    CHECK_EQ(u.n, 1);
    touch("Q0XYZ");
    CHECK_EQ(u.sc, SC_DETAIL);
    touch(T(KEY_REMOVE));
    CHECK_EQ(loaded(), 1);
    touch(T(KEY_REMOVE_SURE));
    CHECK_EQ(loaded(), 0);
    CHECK(stub_shows(T(WHY_REMOVED)));
}

/* no good random numbers: nothing sealed, nothing on the card, the reason
 * said; and then it works, without typing the file's password again */
static void no_random(void)
{
    static const struct { int r; int why; } bad[] = {
        { KIT_RANDOM_NO_MODULE, STR_LOGSEND_WHY_RND_MODULE }, { KIT_RANDOM_NO_ANSWER, STR_LOGSEND_WHY_RND_NONE },
        { KIT_RANDOM_LATE, STR_LOGSEND_WHY_RND_LATE },
    };

    wifi_on = 0;
    go_to(AT_SEAL);
    CHECK(stub_shows(T(WIFI_OFF)));     /* that the module may send as it starts: said before */
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        int n = rnd_asked;

        rnd_r = bad[i].r;
        touch(T(KEY_PHRASE));
        type(phrase, 1);
        type(phrase, 1);
        CHECK_EQ(rnd_asked, n + 1);             /* once, and no other source */
        CHECK_EQ(u.sc, SC_SEAL);
        CHECK(stub_shows(tr_id((unsigned)bad[i].why)));
        CHECK_EQ(loaded(), 0);
        CHECK(!left_of(phrase, sizeof phrase - 1));
    }
    rnd_r = KIT_RANDOM_OK;
    wifi_on = 1;
    touch(T(KEY_SAME));
    CHECK_EQ(u.sc, SC_DONE);
    check_gone(4000);
}

/* the sealed key on the card opens with its passphrase and no other, and
 * the open one is nowhere on it; DELETE takes the .p12 off for good */
static void sealed_and_deleted(void)
{
    static uint8_t sea[2048] __attribute__((aligned(4))), key_der[2048];
    uint32_t tq8, cl, size;
    int n;

    CHECK_EQ(fat_find_in(cfg_dir, SDP_D_TQ8, 1, &tq8, &size), 0);
    CHECK_EQ(fat_find_in(tq8, "C0.SEA", 0, &cl, &size), 0);
    CHECK(size && size <= sizeof sea);
    CHECK_EQ(fat_load(cl, size, sea, sizeof sea), 0);
    CHECK(sbx_tq8_open_seal(sea, (int)size, (const uint8_t *)phrase, sizeof phrase - 1, key_der, sizeof key_der) < 0);
    n = sbx_tq8_open_seal(sea, (int)size, (const uint8_t *)file_pass, sizeof file_pass - 1, key_der, sizeof key_der);
    CHECK(n > 500);
    for (int i = 0; i + 16 <= n; i += 16)
        CHECK(!card_has(key_der + i, 16));
    memset(key_der, 0, sizeof key_der);

    CHECK(card_has(p12 + 600, 32));
    touch(T(KEY_DELETE));
    CHECK(stub_shows(T(WHY_DELETED)));
    CHECK_EQ(fat_find_in(0, "Q0XYZ.P12", 0, &cl, &size), E_NOFILE);
    for (uint32_t i = 0; i + 32 <= p12_len; i += 32)
        CHECK(!card_has(p12 + i, 32));
    CHECK_EQ(loaded(), 1);
}

/* the made-up certificate is good from 2026-12-25 to 2029-12-24 */
static void dates(void)
{
    static const struct { enum kit_date_src src; int y, m, d; int ok; const char *say; } t[] = {
        { KIT_DATE_NONE, 0, 0, 0, 1, "not known" },
        { KIT_DATE_CHECK, 2031, 1, 1, 1, "not known" },         /* it may be the clock chip's: never refused by */
        { KIT_DATE_GPS, 2027, 6, 1, 1, 0 },
        { KIT_DATE_HELD, 2029, 12, 24, 1, 0 },
        { KIT_DATE_GPS, 2029, 12, 25, 0, "it ended on 2029-12-24 and today is 2029-12-25 (GPS)" },
        { KIT_DATE_HELD, 2031, 1, 1, 0, "it ended on 2029-12-24" },
        { KIT_DATE_GPS, 2026, 12, 24, 0, "it is valid from 2026-12-25 and today is 2026-12-24 (GPS)" },
    };

    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        date = (struct kit_date){ (uint16_t)t[i].y, (uint8_t)t[i].m, (uint8_t)t[i].d };
        date_src = t[i].src;
        go_to(AT_CONFIRM);
        CHECK(!t[i].say || stub_shows(t[i].say));
        CHECK_EQ(stub_shows("Not loaded"), !t[i].ok);
        CHECK_EQ(stub_shows(T(KEY_MINE)), t[i].ok);
        by_exit();
        check_gone(5000 + (int)i);
        again();
    }

    /* the GPS heard while CONFIRM is on the screen, and in the moment YES
     * is touched: refused all the same */
    date_src = KIT_DATE_NONE;
    go_to(AT_CONFIRM);
    CHECK(stub_shows(T(KEY_MINE)));
    date = (struct kit_date){ 2031, 1, 1 };
    date_src = KIT_DATE_GPS;
    turn();
    CHECK(!stub_shows(T(KEY_MINE)) && stub_shows("Not loaded"));
    again();
    date_src = KIT_DATE_NONE;
    go_to(AT_CONFIRM);
    date_src = KIT_DATE_GPS;
    CHECK(stub_touch(T(KEY_MINE)));
    CHECK_EQ(u.sc, SC_CONFIRM);
    CHECK(stub_shows("Not loaded"));
    again();
    date_src = KIT_DATE_NONE;
}

/* the place: into LOCS.TXT and by its name into the record; never logged */
static void place(void)
{
    static struct log_loc l[LOG_LOCS_MAX];

    host_text_clear();
    go_to(AT_PLACE);
    CHECK(stub_touch(T(LOC_STATE)));
    CHECK(ui_entry_web_open());                 /* no secret: the web keyboard may help */
    CHECK(stub_touch("M") && stub_touch("A"));
    touch(tr(STR_ENTRY_ENT));
    CHECK_EQ(u.sc, SC_LOCATION);
    CHECK(stub_shows("MA") && stub_shows("5") && stub_shows("8"));     /* its zones guessed */
    touch(T(KEY_SAVE));
    CHECK_EQ(u.sc, SC_SEAL);
    CHECK_STR(u.load.rec.profile, "Home");
    CHECK_EQ(log_locs_load(l), 1);
    CHECK_STR(l[0].grid, "FN42ab");
    CHECK_STR(l[0].state, "MA");
    CHECK_EQ(l[0].cqz, 5);
    CHECK_EQ(l[0].ituz, 8);
    CHECK(!host_text_has("FN42") && !host_text_has("Home"));
    by_exit();
    check_gone(6000);
}

int main(void)
{
    if (!make_card()) {
        CHECK(!"the card image and the made-up certificate are there");
        return check_done("test_logsend_flow");
    }
    put_p12();
    open_app();
    CHECK(stub_shows(T(LIST_NONE)));
    every_way_out();
    again();
    dates();
    again();
    wrong_ones();
    again();
    place();
    again();
    no_random();
    sealed_and_deleted();
    CHECK(!host_text_has("Q0XYZ"));             /* nor is the call in the log */
    CHECK_EQ(exited, 0);
    return check_done("test_logsend_flow");
}
#endif
