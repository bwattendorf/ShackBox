/* LOG SEND's whole LOAD flow (apps/logsend/logsend_ui.c, logsend_loc.c,
 * ui/entry.c, ui/popup.c) on a FAT card image with a made-up certificate and
 * the real library: touched and typed as the operator does. Above all that
 * the passwords are nowhere in this program's memory, on the screen or on the
 * card after every way out of every step, that an expired certificate is
 * refused only by a good date, and that without good random numbers nothing
 * is sealed. LVGL is lv_stub.h's; the worker's and the card's tasks are
 * stood in for here. Then the sending: the switches OFF until they are
 * touched and after a settings reset, and the passphrase and the opened key
 * gone on every way out, and before a connection is asked for. No radio, no
 * network: the server is a few lines here (tcp_stream.h stood in for). */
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
#include "../apps/logsend/logsend_net.c"
#include "../apps/logsend/logsend_ui.c"
#include "app_kit.h"
#include "logsend_send.h"
#include "shackbox_logj.h"
#include "tcp_stream.h"
#include "logsend_rec.h"
#include "errors.h"
#include "gps.h"
#include "log_locs.h"
#include "remote.h"
#include "shackbox_tq8.h"
#include "host/secret_type.h"

/* ------------------------------------------------------------ the radio */

static struct kit_date date;
static enum kit_date_src date_src;
static int joined = 1;
static uint8_t set_flag;                /* settings.h logsend_set */
static int mic, card_in = 1, wifi_on = 1, exited;
static int rnd_r;                       /* what the module answers */
static void (*while_waiting)(void);     /* ... and what happens before it does */
static int rnd_asked;

enum kit_date_src kit_date(struct kit_date *out) { *out = date; return date_src; }
static int on_usb = 1;                  /* the console's line came by the cable */
int remote_local(void) { return on_usb; }
int same_text(const char *a, const char *b) { return !strcmp(a, b); }
/* logsend_app.c's, of which only its command runs here */
void kit_wifi_start(void) {}
void kit_wifi_card(void) {}
void kit_wifi_leave(void) {}
void kit_wifi_off(void) {}
int kit_wifi_cmd(int argc, char **argv) { (void)argc, (void)argv; return 0; }
const struct kit_shell kit_page_shell;
int kit_guard_mic(void) { return mic; }
int kit_guard_card_in(void) { return card_in; }
void kit_net_get(struct kit_net *n) { memset(n, 0, sizeof *n); n->on = wifi_on; n->joined = joined; }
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
    if (off == offsetof(struct settings, logsend_set))
        *(uint8_t *)dst = set_flag;
}
void kit_logsend_set(int tag) { CHECK(tag >= 0 && tag < 256); set_flag = (uint8_t)tag; }
static uint32_t utc_now;
static void (*at_utc)(void);            /* before the next one who asks for the time gets it */
uint32_t kit_utc(void)
{
    void (*fn)(void) = at_utc;

    at_utc = 0;
    if (fn)
        fn();
    return utc_now;
}
static uint8_t ram[2 << 20] __attribute__((aligned(32)));      /* the app's RAM: searched with the rest */
int app_kit_spans(struct app_kit_span *s, int max)
{
    static int lent;

    if (lent++ || max < 1)
        return 0;
    s[0] = (struct app_kit_span){ ram, sizeof ram, "test" };
    return 1;
}

/* the server that is not there */
static const char *srv_host = "lotw.arrl.org";
static struct {
    int opened, open, secure, checked, sent, read;
    void (*opening)(void);              /* while it connects */
    const char *answer;
} srv;
int tcp_stream_open(const char *host, uint16_t port, int secure, uint32_t utc)
{
    CHECK_STR(host, srv_host);
    CHECK(port == 443 && utc && secure != TCP_STREAM_PLAIN);
    srv.opened++;
    srv.open = 1;
    srv.secure = secure;
    srv.sent = srv.read = 0;
    return 0;
}
int tcp_stream_checked(void) { return srv.checked; }
/* the module's code for it, its root certificates, and the way to SET's row */
static struct { int err; const char *ca; struct kit_roots roots; } mod;
static int to_wlan;
void kit_roots_get(struct kit_roots *out) { *out = mod.roots; }
void kit_page_wlan_set(void) { to_wlan++; }
const char *tcp_stream_ca(void) { return mod.ca; }
enum tcp_stream_cert tcp_stream_cert(int err)
{
    return err == -453 ? TCPS_CERT_NO_ROOT : err == -468 ? TCPS_CERT_LIST : err == -722 ? TCPS_CERT_NAME : TCPS_CERT_NONE;
}
enum tcp_stream_state tcp_stream_state(int *err)
{
    void (*fn)(void) = srv.opening;

    if (err)
        *err = mod.err;
    if (fn) {
        srv.opening = 0;
        fn();
        return TCPS_OPENING;
    }
    if (!srv.open)
        return TCPS_IDLE;
    if (!srv.checked && srv.secure == TCP_STREAM_TLS)
        return TCPS_NOT_VERIFIED;
    return srv.read && srv.read == (int)strlen(srv.answer) ? TCPS_CLOSED : TCPS_OPEN;
}
int tcp_stream_write(const uint8_t *d, int n) { (void)d; CHECK(srv.open); srv.sent += n; return n; }
int tcp_stream_read(uint8_t *out, int cap)
{
    int n = (int)strlen(srv.answer) - srv.read;

    n = n > cap ? cap : n;
    memcpy(out, srv.answer + srv.read, (unsigned)n);
    srv.read += n;
    return n;
}
int tcp_stream_unsent(void) { return 0; }
void tcp_stream_close(void) { srv.open = 0; }

/* the page for a phone or computer (wifi/cert_web.c, test_cert_web's) */
static struct {
    enum cert_web_why why;
    int open, opened;
    uint32_t secs, n;
    uint8_t file[LOGSEND_P12_MAX];
} web;
enum cert_web_why cert_web_why(void) { return web.why; }
void cert_web_open(void) { web.open = 1; web.opened++; web.secs = 300; }
void cert_web_close(void) { web.open = 0; web.n = 0; memset(web.file, 0, sizeof web.file); }
uint32_t cert_web_secs(void) { return web.open && !web.n ? web.secs : 0; }
int cert_web_up(void) { return web.open; }
uint32_t cert_web_ip(void) { return 0xC0A80132u; }
int cert_web_held(uint32_t *len, uint32_t *ip)
{
    if (len)
        *len = web.n;
    if (ip)
        *ip = 0xC0A80117u;
    return web.n != 0;
}
uint32_t cert_web_take(uint8_t *out, uint32_t size)
{
    uint32_t n = web.n;

    CHECK(n <= size);
    memcpy(out, web.file, n);
    cert_web_close();
    return n;
}

/* the worker: its work is done when the test says so */
static void (*pending)(void);
static int is_over, hold;
int ls_job_kill(void);
void ls_job_init(void) {}
int ls_job_busy(void) { return pending != 0; }
int ls_job_start(void (*fn)(void))
{
    if (pending)
        return -1;
    is_over = 0;
    pending = fn;
    return 0;
}
int ls_job_over(void)
{
    int r = is_over;

    is_over = 0;
    return r;
}
static int worker_ms = 200, waited;           /* it takes so long; whoever waits for it waited so long */
static int killed;
int ls_job_kill(void) { killed++; return 0; }
int ls_job_dead(void) { return killed != 0; }
static void worker(void)
{
    static int at_work;                 /* the others go on while it waits (while_waiting) */

    if (!pending || at_work || killed)
        return;
    at_work = 1;
    pending();
    CHECK(remote_secret());             /* its stack is not overwritten yet: the console reads no memory */
    at_work = 0;
    waited = 0;
    pending = 0;
    is_over = 1;
}
static int no_card_task;                /* it does not come round */
static int card_at;                     /* before that call to the card from now */
static void (*at_card)(void);
int ls_on_card(void (*fn)(void *), void *arg)
{
    if (card_at && !--card_at)
        at_card();
    if (no_card_task)
        return -1;
    fn(arg);
    return 0;
}
void ls_card_poll(void) {}
void ls_card_turn(void) {}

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
    waited += (int)t;
    if (waited >= worker_ms)
        worker();
    logsend_ui_update();
}

/* ------------------------------------------------------------- the card */

/* a path given as a word on the command line */
#define TESTDATA_(p) #p
#define TESTDATA(p) TESTDATA_(p)

static uint8_t *image;
static long image_size;
static const char file_pass[] = "QTH FN42 4 LOWLANDS";          /* tools/shackbox-tq8/testdata/make.sh KEYSPASS */
static const char phrase[] = "Four plain w0rds & a ~sign";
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
    if (!(f = fopen(TESTDATA(TQ8_TESTDATA) "/q0xyz_form.p12", "rb")))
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
    CHECK(!keys_open());
}

/* a secret's keys are open: the web page sees none, a screen shot neither */
static void check_masked(const char *secret)
{
    CHECK(ui_private());                /* the PIN's keys too */
    CHECK(keys_open());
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
    int n = (int)strlen(t);

    for (int i = 0; i < (all ? n : n - 2); i++)
        if (!secret_type(t[i]))
            CHECK(!"the letter's key is there");
    check_masked(t);
    if (all)
        touch(tr(STR_ENTRY_ENT));
}

static void leave(void) { exited++; }

static struct stub *title;

static void open_app(void)
{
    title = stub_new(&stub_page, "the page's title line");       /* the kit's, there before the page */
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
    CHECK(ui_secret_kbd_now());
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
    CHECK(title->live && title->parent == &stub_page && !strcmp(title->text, "the page's title line"));    /* every screen since left it */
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
            CHECK(holding() && remote_secret());
            ways[w]();
            check_gone(step * 100 + w);
            CHECK(!remote_secret());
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
        if (ways[w] == by_power)
            check_gone(900 + w);                /* when it is back, not some time later: the program ends then */
        hold = 0;
        if (!u.built)
            logsend_ui_forget();                /* app_kit's leaving comes after the page closed */
        worker();
        if (u.built)
            turn();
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

static uint32_t test_file(const char *name, uint8_t *to, uint32_t size);
static void put_log(int n);
static int sta_there(void);
static int counts(int waiting, int signed_, int doubt, int taken, int byhand);

/* one whose issuer does not name the ARRL: said on CONFIRM, in the list and with it */
static void a_test_one(void)
{
    static uint8_t b[LOGSEND_P12_MAX] __attribute__((aligned(4)));
    uint32_t n = test_file("q0xyz_keyspass.p12", b, sizeof b);

    go_to(AT_CONFIRM);
    CHECK(stub_shows(T(ISSUER_ARRL)) && !stub_shows(T(TEST_CERT)));
    again();
    CHECK_EQ(fat_done(fat_wipe(0, "Q0XYZ.P12")), 0);    /* no rests of it for the wipe's test */
    CHECK_EQ(fat_done(fat_write(0, "Q0XYZ.P12", b, n, 0x5D97, 0)), 0);
    go_to(AT_CONFIRM);
    CHECK(stub_shows(T(TEST_CERT)) && stub_shows(T(ISSUER_OTHER)));
    touch(T(KEY_MINE));
    touch(T(KEY_SAVE));
    touch(T(KEY_SAME));
    CHECK_EQ(u.sc, SC_DONE);
    touch(T(KEY_KEEP));
    CHECK(stub_shows(T(ROW_TEST)));
    CHECK_EQ(loaded(), 1);
    put_log(2);
    set_flag = 0;
    utc_now = 1798308000;
    touch(T(SEND_KEY));
    touch(T(GOTIT));
    touch(T(MASTER));
    touch("LoTW");
    CHECK(ls_send_on() && counts(2, 0, 0, 0, 0));
    CHECK(stub_shows(T(S_TEST)));
    touch(T(SEND_KEY));                 /* never even the passphrase */
    CHECK(!keys_open() && stub_shows(T(S_TEST)));
    touch(T(SIGN_KEY));
    type(file_pass, 1);
    turn();
    CHECK_EQ(u.sc, SC_SEND);
    CHECK(stub_shows("X261226A.TQ8") && counts(2, 0, 0, 0, 0));
    CHECK(!stub_shows(T(FILES_KEY)) && !sta_there());
    CHECK_EQ(srv.opened, 0);
    by_exit();
    touch("Q0XYZ");
    CHECK(stub_shows(T(TEST_CERT)));
    touch(T(KEY_REMOVE));
    touch(T(KEY_REMOVE_SURE));
    CHECK_EQ(loaded(), 0);
    CHECK_EQ(fat_done(fat_wipe(0, "Q0XYZ.P12")), 0);
    put_p12();
    set_flag = 0;
    utc_now = 0;
}

static uint8_t *tq8_file(const char *name, uint32_t *size)     /* a file of the store, whole; 0 none */
{
    static uint8_t b[4096] __attribute__((aligned(4)));
    uint32_t dir, cl, n;

    if (fat_find_in(cfg_dir, SDP_D_TQ8, 1, &dir, &n) || fat_find_in(dir, name, 0, &cl, &n))
        return 0;
    CHECK(n <= sizeof b && !fat_load(cl, n, b, sizeof b));
    *size = n;
    return b;
}
static uint32_t tq8_sector(const char *name)
{
    uint32_t dir, cl, n, at[8], spc = 0;

    CHECK_EQ(fat_find_in(cfg_dir, SDP_D_TQ8, 1, &dir, &n), 0);
    CHECK_EQ(fat_find_in(dir, name, 0, &cl, &n), 0);
    CHECK(fat_map(cl, n, at, 8, &spc) > 0);
    return at[0];
}
static void tq8_put(const char *name, const uint8_t *d, uint32_t n)
{
    uint32_t dir, x;

    CHECK_EQ(fat_find_in(cfg_dir, SDP_D_TQ8, 1, &dir, &x), 0);
    CHECK_EQ(fat_done(d ? fat_write(dir, name, d, n, 0x5D97, 0) : fat_delete(dir, name)), 0);
}

/* the store on a real card: rests of a removal wiped at the next look, a
 * record that can not be read shown as that, a card that does not erase */
static void card_faults(void)
{
    static const uint8_t junk[512] __attribute__((aligned(4))) = "?????";
    static const uint32_t bad[] = { 40, 0, 300 };       /* garbage, empty, too long */
    static uint8_t name_in[32];
    uint32_t n;
    uint8_t *d;

    go_to(AT_SEAL);
    touch(T(KEY_SAME));
    CHECK_EQ(u.sc, SC_DONE);
    CHECK(!stub_shows(T(DONE_OLD)));
    touch(T(KEY_KEEP));
    CHECK_EQ(loaded(), 1);
    CHECK((d = tq8_file("C0.DER", &n)) != 0);
    memcpy(name_in, d + n / 2, sizeof name_in);
    CHECK(card_has(name_in, sizeof name_in));
    tq8_put("C0.SEA", 0, 0);                    /* the power went when the key was gone */
    again();
    CHECK(stub_shows(T(LIST_NONE)));
    CHECK(!tq8_file("C0.DER", &n) && !tq8_file("C0.CRT", &n));
    CHECK(!card_has(name_in, sizeof name_in));  /* overwritten, not only given back */

    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        go_to(AT_SEAL);
        touch(T(KEY_SAME));
        touch(T(KEY_KEEP));
        tq8_put("C0.CRT", junk, bad[i]);
        again();
        CHECK(stub_shows(T(ROW_DAMAGED)) && !stub_shows(T(LIST_NONE)));
        CHECK(tq8_file("C0.SEA", &n) != 0);
        go_to(AT_SEAL);                         /* another one goes beside it */
        touch(T(KEY_SAME));
        touch(T(KEY_KEEP));
        CHECK(tq8_file("C1.SEA", &n) && tq8_file("C0.SEA", &n));
        CHECK_EQ(loaded(), 2);
        touch("C0");
        CHECK_EQ(u.sc, SC_DETAIL);
        CHECK(stub_shows(T(DAMAGED)));
        touch(T(KEY_REMOVE));
        touch(T(KEY_REMOVE_SURE));
        CHECK(!tq8_file("C0.SEA", &n) && !tq8_file("C0.CRT", &n));
        CHECK_EQ(loaded(), 1);
        touch("Q0XYZ");
        touch(T(KEY_REMOVE));
        touch(T(KEY_REMOVE_SURE));
        CHECK_EQ(loaded(), 0);
    }

    /* replaced, and the old key does not go away */
    go_to(AT_SEAL);
    touch(T(KEY_SAME));
    touch(T(KEY_KEEP));
    go_to(AT_SEAL);
    host_card_fail_write(tq8_sector("C0.SEA"), 1);
    touch(T(KEY_SAME));
    CHECK(host_card_failed());
    host_card_fail_write(0, 0);
    CHECK_EQ(u.sc, SC_DONE);
    CHECK(stub_shows(T(DONE_OLD)));
    CHECK(tq8_file("C1.SEA", &n) && tq8_file("C0.SEA", &n));
    touch(T(KEY_KEEP));
    CHECK_EQ(loaded(), 2);
    for (int i = 0; i < 2; i++) {
        touch("Q0XYZ");
        touch(T(KEY_REMOVE));
        touch(T(KEY_REMOVE_SURE));
    }
    CHECK_EQ(loaded(), 0);
    again();
}

/* nobody waits any more: the sums of the file's password end at once */
static void given_up_reading(void)
{
    CHECK_EQ(u.sc, SC_LIST);
    touch(T(KEY_LOAD_NEW));
    touch(T(KEY_CARD));
    touch("Q0XYZ.P12");
    hold = 1;
    type(file_pass, 1);
    CHECK_EQ(u.sc, SC_WORK);
    u.cancel = 1;
    worker();
    CHECK_EQ(u.job_r, SBX_TQ8_STOPPED);
    hold = 0;
    turn();
    check_gone(5100);
    CHECK(!stub_shows("291"));
}

/* only others' certificates in the file: said so, not "wrong password" */
static void not_the_keys(void)
{
    static uint8_t b[LOGSEND_P12_MAX] __attribute__((aligned(4)));
    uint32_t n = test_file("q1abc_others.p12", b, sizeof b);

    CHECK_EQ(fat_done(fat_write(0, "OTHERS.P12", b, n, 0x5D97, 0)), 0);
    touch(T(KEY_LOAD_NEW));
    touch(T(KEY_CARD));
    touch("OTHERS.P12");
    for (const char *p = "rhodeisland73"; *p; p++)
        CHECK(secret_type(*p));
    touch(tr(STR_ENTRY_ENT));
    CHECK_EQ(u.sc, SC_PASS);
    CHECK(stub_shows(T(WHY_NOT_KEYS)));
    ui_popup_close_all();
    by_exit();
    CHECK_EQ(fat_done(fat_wipe(0, "OTHERS.P12")), 0);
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
    type("Short one", 1);
    CHECK(stub_shows(T(WHY_PHRASE_SHORT)) && !keys_open());
    touch(T(KEY_PHRASE));
    type(phrase, 1);
    type("Four plain words 74", 1);
    CHECK(stub_shows(T(WHY_NO_MATCH)));
    CHECK_EQ(u.sc, SC_SEAL);
    CHECK(!left_of(phrase, sizeof phrase - 1) && !left_of("Four plain words 74", 19));
    /* the repeat's keys shut: the first one is not kept for later */
    touch(T(KEY_PHRASE));
    type(phrase, 1);
    ui_popup_close();
    turn();
    CHECK(!left_of(phrase, sizeof phrase - 1));

    /* a PIN: warned first, digits, masked, twice */
    touch(T(KEY_PIN));
    CHECK(!keys_open() && stub_shows(T(SEAL_PIN_WARN)));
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

static void sealed_too_late(void)
{
    /* sealed, and given up before the screen came round: nothing is stored */
    for (int w = 0; w < WAYS; w++) {
        CHECK_EQ(loaded(), 0);
        go_to(AT_AGAIN);
        hold = 1;
        CHECK(secret_type(phrase[strlen(phrase) - 2]) && secret_type(phrase[strlen(phrase) - 1]));
        CHECK(stub_touch(tr(STR_ENTRY_ENT)));
        CHECK_EQ(u.sc, SC_WORK);
        worker();
        CHECK(u.job_r > 0);
        if (ways[w] == by_time)         /* its own time does not count */
            by_exit();
        else
            ways[w]();
        turn();
        turn();
        CHECK(!u.built || u.sc == SC_LIST);
        CHECK_EQ(loaded(), 0);
        check_gone(5000 + w);
        again();
    }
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
    CHECK(sbx_tq8_open_seal(sea, (int)size, (const uint8_t *)phrase, sizeof phrase - 1, key_der, sizeof key_der, 0, 0) < 0);
    n = sbx_tq8_open_seal(sea, (int)size, (const uint8_t *)file_pass, sizeof file_pass - 1, key_der, sizeof key_der, 0, 0);
    CHECK(n > 500);
    /* past the modulus: that is no secret, and in C0.DER */
    for (int i = 176; i + 16 <= n; i += 16)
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

/* the made-up certificate is good from 2026-12-26 to 2029-12-25 */
static void dates(void)
{
    static const struct { enum kit_date_src src; int y, m, d; int ok; const char *say; } t[] = {
        { KIT_DATE_NONE, 0, 0, 0, 1, "not known" },
        { KIT_DATE_CHECK, 2031, 1, 1, 1, "not known" },         /* it may be the clock chip's: never refused by */
        { KIT_DATE_GPS, 2027, 6, 1, 1, 0 },
        { KIT_DATE_HELD, 2029, 12, 25, 1, 0 },
        { KIT_DATE_GPS, 2029, 12, 26, 0, "it ended on 2029-12-25 and today is 2029-12-26 (GPS)" },
        { KIT_DATE_HELD, 2031, 1, 1, 0, "it ended on 2029-12-25" },
        { KIT_DATE_GPS, 2026, 12, 25, 0, "it is valid from 2026-12-26 and today is 2026-12-25 (GPS)" },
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

static uint32_t test_file(const char *name, uint8_t *to, uint32_t size)
{
    char path[400];
    uint32_t n;
    FILE *f;

    snprintf(path, sizeof path, "%s/%s", TESTDATA(TQ8_TESTDATA), name);
    if (!(f = fopen(path, "rb")))
        return 0;
    n = (uint32_t)fread(to, 1, size, f);
    fclose(f);
    return n;
}

/* FROM THE WEB PAGE: only when it can be, only while waited for, and the
 * file goes no further before CONTINUE; then as one from the card, but it
 * is never on that */
static void from_the_web(void)
{
    static const struct { enum cert_web_why why; int say; } no[] = {
        { CERT_WEB_WLAN_OFF, STR_LOGSEND_WEB_NOT_WLAN }, { CERT_WEB_NOT_JOINED, STR_LOGSEND_WEB_NOT_JOINED },
        { CERT_WEB_OPEN_NET, STR_LOGSEND_WEB_NOT_OPEN }, { CERT_WEB_NO_PASS, STR_LOGSEND_WEB_NOT_PASS },
    };
    char every[129];

    touch(T(KEY_LOAD_NEW));
    for (unsigned i = 0; i < sizeof no / sizeof no[0]; i++) {
        web.why = no[i].why;
        turn();                                 /* said without a touch */
        CHECK(stub_shows(tr_id((unsigned)no[i].say)));
        touch(T(KEY_WEB));
        CHECK_EQ(u.sc, SC_LOAD);
        CHECK(!web.opened);
    }
    web.why = CERT_WEB_READY;
    turn();
    touch(T(KEY_WEB));
    CHECK_EQ(u.sc, SC_WEB);
    CHECK(web.open && stub_shows("http://192.168.1.50/cert") && stub_shows("300"));
    web.secs = 0;                               /* nobody came */
    turn();
    CHECK_EQ(u.sc, SC_LOAD);
    CHECK(!web.open && stub_shows(T(WHY_WEB_LATE)));
    touch(T(KEY_WEB));
    web.why = CERT_WEB_NOT_JOINED;              /* the network gone meanwhile */
    turn();
    CHECK_EQ(u.sc, SC_LOAD);
    CHECK(!web.open && stub_shows(T(WEB_NOT_JOINED)));
    web.why = CERT_WEB_READY;
    turn();

    /* a file came: who from; thrown away by every way out */
    for (int w = 0; w < WAYS; w++) {
        again();
        touch(T(KEY_LOAD_NEW));
        touch(T(KEY_WEB));
        web.n = test_file("q0xyz_everykey.p12", web.file, sizeof web.file);
        CHECK(web.n > 1000);
        turn();
        CHECK_EQ(u.sc, SC_WEB);
        CHECK(stub_shows("192.168.1.23") && stub_shows(T(KEY_CONTINUE)));
        CHECK(holding());
        ways[w]();
        CHECK(!web.open && !web.n && !web.file[100]);
        check_gone(7000 + w);
    }
    again();

    /* one with no password at all is for the card only */
    touch(T(KEY_LOAD_NEW));
    touch(T(KEY_WEB));
    web.n = test_file("q1abc_nopass.p12", web.file, sizeof web.file);
    turn();
    touch(T(KEY_CONTINUE));
    CHECK_EQ(u.sc, SC_LOOK);
    CHECK(stub_shows(T(LOOK_NO_PASS)));
    by_exit();
    check_gone(7100);
    again();

    /* CONTINUE, and the longest password there can be, of every character */
    for (int i = 0; i < 128; i++)
        every[i] = (char)(' ' + i % 95);
    every[128] = 0;
    touch(T(KEY_LOAD_NEW));
    touch(T(KEY_WEB));
    web.n = test_file("q0xyz_everykey.p12", web.file, sizeof web.file);
    turn();
    touch(T(KEY_CONTINUE));
    CHECK(!web.open && !web.file[100]);
    CHECK_EQ(u.sc, SC_PASS);
    type(every, 1);
    CHECK_EQ(u.sc, SC_CONFIRM);
    CHECK(stub_shows("Q0XYZ"));
    CHECK(!card_has(u.load.p12 + 600, 32) && !card_has(every, 128));
    touch(T(KEY_MINE));
    touch(T(KEY_SAVE));
    touch(T(KEY_SAME));
    CHECK_EQ(u.sc, SC_DONE);
    CHECK(!left_of(every + 10, 60) && !card_has(every, 128));
    CHECK(stub_shows(T(KEY_OK)) && !stub_shows(T(KEY_DELETE)));
    check_gone(7200);
    touch(T(KEY_OK));
    CHECK_EQ(loaded(), 1);
    touch("Q0XYZ");
    touch(T(KEY_REMOVE));
    touch(T(KEY_REMOVE_SURE));
    CHECK_EQ(loaded(), 0);
}

/* ---------------------------------------------------------- the sending */

static const uint8_t *key_was;          /* a piece of the open key, on the heap: that is not searched */

static void no_key(int line)
{
    if (left_of((const char *)key_was, 24)) {
        printf("line %d: the key is still in RAM\n", line);
        CHECK(!"the key is gone from RAM");
    }
    CHECK(!card_has(key_was, 24));
    CHECK(!ls_run_secret());
    CHECK(u.sc == SC_SENDING || !remote_secret());      /* the console's "md" reads again */
}

static void find_key(void)
{
    uint8_t *k = malloc(4096), *piece = malloc(24);
    uint32_t n;

    CHECK_EQ(cert_store_card_key(0, k, 2048, &n), 0);
    CHECK(sbx_tq8_open_seal(k, (int)n, (const uint8_t *)file_pass, sizeof file_pass - 1, k + 2048, 2048, 0, 0) > 500);
    memcpy(piece, k + 2048 + 220, 24);          /* past the modulus, which is no secret */
    memset(k, 0, 4096);
    free(k);
    key_was = piece;
}

static void put_log(int n)
{
    static uint8_t adi[8192] __attribute__((aligned(4)));
    struct log_loc l;
    uint32_t dir;
    int len = 0;

    memset(&l, 0, sizeof l);
    strcpy(l.name, "Home");
    strcpy(l.grid, "FN42ab");
    CHECK_EQ(log_locs_save(&l, 1), 0);
    for (int i = 1; i <= n; i++) {
        struct sbx_logj_entry e;

        memset(&e, 0, sizeof e);
        e.call = "Q1AAA";
        e.date = 20050607;                      /* in that certificate's QSO range */
        e.time = (uint32_t)i * 100;
        e.freq_hz = 7030000;
        e.mode = "CW";
        e.my_gridsquare = "FN42ab";
        e.tsrc = 'G';
        e.id = (uint32_t)i;
        e.rev = 1;
        len += sbx_logj_write(&e, adi + len, (uint32_t)(sizeof adi - (unsigned)len));
    }
    CHECK_EQ(sdp_write_dir(SDP_BOOK, 0x5D97, 0, &dir), 0);
    CHECK_EQ(fat_done(fat_write(dir, BOOK_LOG_FILE, adi, (uint32_t)len, 0x5D97, 0)), 0);
}

static int sta_there(void)
{
    uint32_t dir, cl, size;

    return !sdp_find(SDP_BOOK, BOOK_STA_FILE, &dir, &cl, &size);
}
static int sta_has(const char *what)
{
    static uint8_t b[16384 + 512] __attribute__((aligned(4)));
    uint32_t dir, cl, size;

    if (sdp_find(SDP_BOOK, BOOK_STA_FILE, &dir, &cl, &size) || size > 16384 || fat_load(cl, size, b, sizeof b))
        return 0;
    for (uint32_t i = 0; i + strlen(what) <= size; i++)
        if (!memcmp(b + i, what, strlen(what)))
            return 1;
    return 0;
}
static int counts(int waiting, int signed_, int doubt, int taken, int byhand)
{
    char b[400];

    lv_snprintf(b, sizeof b, T(COUNTS), waiting, signed_, doubt, taken, byhand, 0, 0);
    return stub_shows(b);
}
static int where(const char *name)      /* the page names the file, and where it is */
{
    char b[400];

    lv_snprintf(b, sizeof b, T(E_WHERE), "\\SHACKBOX\\LOGS", "TQ8", name);
    return stub_shows(b);
}

/* from the list to SEND's page, both switches ON */
static void to_send(void)
{
    CHECK_EQ(u.sc, SC_LIST);
    touch(T(SEND_KEY));
    CHECK_EQ(u.sc, SC_SEND);
}

static void by_back(void) { CHECK_EQ(logsend_ui_back(), 1); }
static void by_stop(void) { CHECK(stub_touch(T(KEY_STOP))); }

static int way_line;
static void (*way_fn)(void);
static void way_out(void)               /* while it connects: the secrets are gone before the way out */
{
    check_gone(way_line);
    no_key(way_line);
    way_fn();
}

/* the operator's STOP is not lost, whenever he touches it (the security
 * review of 2026-12-26): after the last contact was signed and before the
 * screen came round; with "restart" there; and while another
 * touch of SEND waits for a signing that was given up */
static uint8_t *was_image;
static void keep_card(void)
{
    if (!was_image)
        was_image = malloc((size_t)image_size);
    memcpy(was_image, image, (size_t)image_size);
}
static void old_card(void)
{
    memcpy(image, was_image, (size_t)image_size);
    CHECK_EQ(fat_mount(), 0);
}

static void given_up(void)              /* in the middle of the signing */
{
    by_mic();
    CHECK_EQ(u.sc, SC_LIST);
    touch(T(SEND_KEY));
    CHECK_EQ(u.sc, SC_SEND);
    CHECK(stub_shows(T(WHY_BUSY)));
}

static void stops(void)
{
    int opened = srv.opened;

    keep_card();
    for (int by = 0; by < 2; by++) {
        to_send();
        touch(T(SEND_KEY));
        hold = 1;
        type(file_pass, 1);
        CHECK_EQ(u.sc, SC_SENDING);
        worker();                       /* signed to the end; the screen has not come round */
        if (by)
            by_power();
        else
            by_stop();
        hold = 0;
        turn();
        turn();
        CHECK_EQ(srv.opened, opened);
        CHECK_EQ(srv.sent, 0);
        CHECK(sta_has("|SIGNED|") && !sta_has("SENT"));
        CHECK_EQ(u.sc, by ? SC_LIST : SC_SEND);
        if (!by)
            CHECK(stub_shows(T(E_STOPPED)) && where("T261226A.TQ8") && counts(0, 3, 0, 0, 0));
        check_gone(8050 + by);
        no_key(8050 + by);
        again();
        to_send();                      /* and SEND touched once more is a new one: it goes */
        touch(T(SEND_KEY));
        turn();
        CHECK_EQ(srv.opened, opened + 1);
        CHECK(sta_has("SENT") && counts(0, 0, 0, 3, 0));
        srv.opened = opened;
        srv.sent = 0;
        old_card();
        again();
    }

    /* touched while the sending is being started, after the last look for it:
     * put back, not lost */
    to_send();
    touch(T(SEND_KEY));
    hold = 1;
    type(file_pass, 1);
    worker();                           /* signed */
    at_utc = ls_send_stop;
    hold = 0;
    turn();
    turn();
    CHECK(!at_utc);
    CHECK_EQ(srv.opened, opened);
    CHECK(sta_has("|SIGNED|") && !sta_has("SENT"));
    CHECK(stub_shows(T(E_STOPPED)) && counts(0, 3, 0, 0, 0));
    old_card();
    again();

    /* given up at its sums, SEND touched again: nothing is signed after all */
    to_send();
    touch(T(SEND_KEY));
    hold = 1;
    type(file_pass, 1);
    at_card = given_up;
    card_at = 1;
    worker();
    CHECK_EQ(card_at, 0);
    CHECK(!sta_there());
    hold = 0;
    turn();
    check_gone(8060);
    no_key(8060);
    CHECK_EQ(srv.opened, opened);
    old_card();
    again();

    /* the console's CHECK LINK does not take the worker while the
     * passphrase is typed */
    to_send();
    touch(T(SEND_KEY));
    CHECK_EQ(logsend_ui_link(), -1);
    ls_send_ask_link();
    turn();
    CHECK(keys_open() && u.sc == SC_SEND);
    CHECK_EQ(srv.opened, opened);
    ls_send_link_asked();
    /* and with it at work already, a passphrase typed goes nowhere */
    hold = 1;
    CHECK_EQ(ls_job_start(ls_run_link), 0);
    ls_run_pass("the one at work");
    type(file_pass, 1);
    CHECK_EQ(u.sc, SC_SEND);
    CHECK(stub_shows(T(S_WAIT)));
    CHECK(ls_run_secret());             /* what the worker is at is not touched */
    CHECK(left_of("the one at work", 15) != 0);
    ls_run_wipe();
    check_gone(8070);
    pending = 0;
    hold = 0;
    old_card();
    again();
}

static void sending(void)
{
    char b[400];

    srv.checked = 1;
    srv.answer = "HTTP/1.1 200 OK\r\n\r\n<!-- .UPL. accepted -->\n<!-- .UPLMESSAGE. File queued -->\n";
    utc_now = 1798308000;
    find_key();
    put_log(3);

    /* the first time: said what goes, everything OFF, nothing sent */
    touch(T(SEND_KEY));
    CHECK_EQ(u.sc, SC_SEND_FIRST);
    CHECK(!set_flag);
    touch(T(GOTIT));
    CHECK_EQ(u.sc, SC_SEND);
    CHECK(set_flag);
    CHECK(!ls_send_on());
    CHECK(stub_shows(T(OFF)) && !stub_shows(T(FILES_KEY)));
    CHECK(counts(3, 0, 0, 0, 0));
    touch(T(SEND_KEY));
    CHECK(stub_shows(T(S_OFF)) && !keys_open());
    touch(T(MASTER));
    CHECK(!ls_send_on());
    touch(T(SEND_KEY));
    CHECK(stub_shows(T(S_OFF)) && !keys_open());
    touch("LoTW");
    CHECK(ls_send_on());
    by_back();
    CHECK_EQ(u.sc, SC_LIST);
    again();
    to_send();                          /* kept */
    CHECK(ls_send_on());

    /* the card in another radio whose operator has set switches too: OFF,
     * all of it; and back in its own: as it was */
    {
        uint8_t mine = set_flag;

        for (int other = 0; other < 256; other++) {
            if (other == mine)
                continue;
            set_flag = (uint8_t)other;
            again();
            touch(T(SEND_KEY));
            CHECK_EQ(u.sc, SC_SEND_FIRST);
            CHECK(!ls_send_on());
        }
        set_flag = mine;
        again();
        touch(T(SEND_KEY));
        CHECK_EQ(u.sc, SC_SEND);
        CHECK(ls_send_on());
        /* every change has a tag of its own: the file of before is none */
        for (int i = 0; i < 6; i++) {
            uint8_t was = set_flag;

            touch(T(MASTER));
            CHECK(set_flag && set_flag != was);
        }
        CHECK(ls_send_on());
    }

    /* the settings reset, the same card: OFF, all of it, and told anew */
    set_flag = 0;
    again();
    touch(T(SEND_KEY));
    CHECK_EQ(u.sc, SC_SEND_FIRST);
    CHECK(!ls_send_on());
    touch(T(GOTIT));
    touch(T(SEND_KEY));
    CHECK(stub_shows(T(S_OFF)));
    CHECK_EQ(srv.opened, 0);
    touch(T(MASTER));
    touch("LoTW");

    /* turned OFF with a card that does not take it: its file still says ON,
     * and must not be believed */
    CHECK(ls_send_on());
    no_card_task = 1;
    touch(T(MASTER));
    no_card_task = 0;
    CHECK(!ls_send_on());
    again();
    touch(T(SEND_KEY));
    CHECK_EQ(u.sc, SC_SEND_FIRST);
    CHECK(!ls_send_on());
    touch(T(GOTIT));
    touch(T(MASTER));
    touch("LoTW");

    /* no network, no time: said before a passphrase is asked for */
    joined = 0;
    touch(T(SEND_KEY));
    CHECK(stub_shows(T(NEED_WIFI)) && !keys_open());
    joined = 1;
    utc_now = 0;
    touch(T(SEND_KEY));
    CHECK(stub_shows(T(S_NO_TIME)) && !keys_open());
    utc_now = 1798308000;
    again();

    /* every way out: the passphrase half typed; the key at its sums */
    for (int w = 0; w < WAYS; w++) {
        to_send();
        touch(T(SEND_KEY));
        type(file_pass, 0);
        ways[w]();
        check_gone(8000 + w);
        again();
        to_send();
        touch(T(SEND_KEY));
        hold = 1;
        type(file_pass, 1);
        CHECK_EQ(u.sc, SC_SENDING);
        CHECK(ls_run_secret() && holding() && logsend_ui_busy() && remote_secret());
        if (ways[w] == by_time) {       /* its own time does not count */
            by_stop();
        } else if (ways[w] == by_exit) {
            by_back();
        } else {
            ways[w]();
        }
        if (ways[w] == by_power) {
            check_gone(8050 + w);
            no_key(8050 + w);
        }
        hold = 0;
        if (!u.built) {
            logsend_ui_forget();
            check_gone(8060 + w);
        }
        worker();
        turn();
        check_gone(8100 + w);
        no_key(8100 + w);
        CHECK_EQ(srv.opened, 0);
        CHECK(!sta_there());
        again();
    }

    /* the worker hangs: "restart" goes on after a while, with nothing left */
    {
        uint32_t t0;

        to_send();
        touch(T(SEND_KEY));
        hold = 1;
        type(file_pass, 1);
        worker_ms = 1 << 30;
        t0 = host_rtos_ticks;
        logsend_ui_forget();
        CHECK_EQ(killed, 1);
        CHECK(host_rtos_ticks - t0 >= 3000 && host_rtos_ticks - t0 < 4000);
        check_gone(8180);
        CHECK(!ls_run_secret());
        CHECK(remote_secret());         /* its heap may have more: no memory is read any more */
        /* BOOT.BIN is not there, so LOG SEND goes on: it does not promise that
         * a moment helps, and does not wait for that work once more */
        turn();
        CHECK(u.built && stub_shows(T(WHY_RESTART)));
        CHECK(!logsend_ui_busy());
        t0 = host_rtos_ticks;
        logsend_ui_forget();
        CHECK(host_rtos_ticks - t0 < 1000);
        turn();
        for (int i = 0; i < 2; i++) {
            touch(T(SEND_KEY));
            CHECK_EQ(u.sc, SC_SEND);
            CHECK(stub_shows(T(WHY_RESTART)) && !stub_shows(T(WHY_BUSY)) && !stub_shows(T(S_WAIT)));
            CHECK(!keys_open() && !ls_run_secret());
        }
        worker_ms = 200;
        killed = 0;
        hold = 0;
        again();
    }

    /* a wrong one: said, and gone */
    to_send();
    touch(T(SEND_KEY));
    type(phrase, 1);
    turn();
    CHECK_EQ(u.sc, SC_SEND);
    CHECK(stub_shows(T(E_PASS)));
    check_gone(8190);
    again();

    stops();

    /* and while it connects: the secrets went before, nothing is sent */
    {
        static void (*const out[])(void) = { by_back, by_stop, by_menu, by_power };

        for (int w = 0; w < 4; w++) {
            to_send();
            way_fn = out[w];
            way_line = 8200 + w;
            srv.opening = way_out;
            touch(T(SEND_KEY));
            CHECK_EQ(keys_open(), !w);  /* the file made at the first is there still: signed already */
            if (!w)
                type(file_pass, 1);
            turn();
            CHECK_EQ(srv.opened, w + 1);
            CHECK_EQ(srv.sent, 0);
            CHECK(!srv.open);
            CHECK(!sta_has("SENT"));
            check_gone(8300 + w);
            if (w < 2)
                CHECK(stub_shows(T(E_STOPPED)));
            again();
        }
    }
    srv.opened = 0;

    /* a server the radio could not check: nothing sent, where the file is
     * said, and nothing on the page that allows it */
    to_send();
    srv.checked = 0;
    mod.err = -453;
    touch(T(SEND_KEY));
    CHECK(!keys_open());
    turn();
    CHECK_EQ(u.sc, SC_SEND);
    CHECK(stub_shows(T(E_NOT_CHECKED)) && where("T261226A.TQ8"));
    CHECK(counts(0, 3, 0, 0, 0));
    CHECK_EQ(srv.sent, 0);
    CHECK_EQ(srv.secure, TCP_STREAM_TLS);
    /* SET's Root certificates OFF: said, with the module's number, and its key */
    CHECK(stub_shows("(module error -453)") && stub_shows(T(L_ROOTS_OFF)) && stub_shows(T(L_ROOT)));
    CHECK_EQ(to_wlan, 0);
    touch(T(KEY_WLAN));
    CHECK_EQ(to_wlan, 1);
    again();

    /* FILES: that one, sent again as it is; still not checked */
    to_send();
    touch(T(FILES_KEY));
    CHECK_EQ(u.sc, SC_SEND_FILES);
    CHECK(stub_shows("T261226A.TQ8") && stub_shows(T(FILE_SIGNED)) && !stub_touch(T(KEY_ANEW)));
    touch(T(KEY_AGAIN));
    turn();
    CHECK_EQ(u.sc, SC_SEND);
    CHECK(stub_shows(T(E_NOT_CHECKED)));
    CHECK_EQ(srv.opened, 2);
    CHECK_EQ(srv.sent, 0);
    /* with a switch OFF, or no network, it does not even try */
    touch(T(MASTER));
    touch(T(FILES_KEY));
    touch(T(KEY_AGAIN));
    CHECK(stub_shows(T(S_OFF)));
    touch(T(MASTER));
    joined = 0;
    touch(T(FILES_KEY));
    touch(T(KEY_AGAIN));
    CHECK(stub_shows(T(NEED_WIFI)));
    CHECK_EQ(srv.opened, 2);

    /* MARK AS SENT asks first; anything else than its YES forgets it */
    lv_snprintf(b, sizeof b, T(MARK_ASK), "T261226A.TQ8", 3);
    touch(T(FILES_KEY));
    touch(T(KEY_MARK));
    CHECK(stub_shows(b) && !stub_shows(T(KEY_MARK)));
    touch("T261226A.TQ8");
    CHECK(!stub_shows(b) && stub_shows(T(KEY_MARK)));
    touch(T(KEY_MARK));
    by_back();
    CHECK_EQ(u.sc, SC_SEND);
    touch(T(FILES_KEY));
    CHECK(!stub_shows(b));
    CHECK(!sta_has("SENT") && !sta_has("BYHAND"));
    touch(T(KEY_MARK));
    touch(T(KEY_MARK_SURE));
    turn();
    CHECK_EQ(u.sc, SC_SEND);
    CHECK(stub_shows(T(E_MARKED)) && counts(0, 0, 0, 0, 3) && !stub_shows(T(FILES_KEY)));
    CHECK(sta_has("|LOTW|SENT|") && sta_has("BYHAND"));
    joined = 1;
    touch(T(SEND_KEY));                 /* nothing left of it to send */
    CHECK(stub_shows(T(NOTHING)));
    touch(T(SIGN_KEY));                 /* or to sign */
    CHECK(stub_shows(T(NOTHING)) && !keys_open());
    CHECK_EQ(srv.opened, 2);
    again();

    /* SIGN TO CARD: no Wi-Fi and every switch OFF, but a clock; the secrets
     * gone as at SEND, by every way out */
    put_log(5);
    set_flag = 0;
    joined = wifi_on = 0;
    touch(T(SEND_KEY));
    touch(T(GOTIT));
    CHECK(!ls_send_on() && counts(2, 0, 0, 0, 3));
    utc_now = 0;
    touch(T(SIGN_KEY));
    CHECK(stub_shows(T(S_NO_TIME)) && !keys_open());
    utc_now = 1798308000;
    again();
    for (int w = 0; w < WAYS; w++) {
        to_send();
        touch(T(SIGN_KEY));
        type(file_pass, 0);
        ways[w]();
        check_gone(8600 + w);
        again();
        to_send();
        touch(T(SIGN_KEY));
        hold = 1;
        type(file_pass, 1);
        CHECK_EQ(u.sc, SC_SENDING);
        CHECK(stub_shows(T(SIGNING)) && !stub_shows(T(SENDING)));
        CHECK(ls_run_secret() && logsend_ui_busy());
        if (ways[w] == by_time)
            by_stop();
        else if (ways[w] == by_exit)
            by_back();
        else
            ways[w]();
        hold = 0;
        worker();
        if (u.built)
            turn();
        else
            logsend_ui_forget();
        turn();
        check_gone(8700 + w);
        no_key(8700 + w);
        CHECK(!sta_has("T261226B.TQ8"));
        again();
    }
    to_send();
    touch(T(SIGN_KEY));
    type(file_pass, 1);
    turn();
    CHECK_EQ(u.sc, SC_SEND);
    lv_snprintf(b, sizeof b, T(E_SIGNED), 2);
    CHECK(stub_shows(b) && where("T261226B.TQ8") && counts(0, 2, 0, 0, 3));
    CHECK_EQ(srv.opened, 2);            /* not even a connection */
    check_gone(8790);
    no_key(8790);

    /* the file moved to a PC and gone from the card: SIGN ANEW is there,
     * and only then */
    {
        uint32_t logs, tq8, size;

        CHECK_EQ(sdp_new_dir(SDP_LOGS, &logs), 0);
        CHECK_EQ(fat_find_in(logs, SDP_D_TQ8, 1, &tq8, &size), 0);
        CHECK_EQ(fat_done(fat_delete(tq8, "T261226B.TQ8")), 0);
    }
    again();
    to_send();
    touch(T(FILES_KEY));
    CHECK(stub_shows(T(FILE_GONE)) && !stub_touch(T(KEY_AGAIN)));
    touch(T(KEY_ANEW));
    turn();
    CHECK(stub_shows(T(E_ANEW)) && counts(2, 0, 0, 0, 3));
    touch(T(SIGN_KEY));
    type(file_pass, 1);
    turn();
    CHECK(where("T261226C.TQ8") && counts(0, 2, 0, 0, 3));

    /* and at last a server that the radio can check: SEND, no passphrase */
    joined = wifi_on = 1;
    srv.checked = 1;
    srv.opened = 1;
    touch(T(MASTER));
    touch("LoTW");
    touch(T(SEND_KEY));
    CHECK(!keys_open());
    turn();
    CHECK_EQ(srv.secure, TCP_STREAM_TLS);
    lv_snprintf(b, sizeof b, T(E_DONE), 2);
    CHECK(stub_shows(b) && counts(0, 0, 0, 2, 3));
    check_gone(8500);
    no_key(8500);
    touch(T(SEND_KEY));                 /* once more: nothing goes twice */
    CHECK(stub_shows(T(NOTHING)));
    CHECK_EQ(srv.opened, 2);
    touch(T(VIEW_KEY));
    CHECK_EQ(u.sc, SC_SEND_LIST);
    CHECK(stub_shows(T(LIST_EMPTY)));
    by_exit();
    CHECK_EQ(u.sc, SC_LIST);
}

/* CHECK LINK: with both switches OFF, no passphrase asked, no byte sent */
static void linking(void)
{
    int opened;

    memset(&mod, 0, sizeof mod);
    srv.checked = 1;
    srv.opening = 0;
    joined = 1;
    to_send();
    touch(T(MASTER));                   /* OFF again */
    CHECK(!ls_send_on());
    opened = srv.opened;
    srv.sent = 0;
    touch(T(KEY_LINK));
    CHECK(!keys_open());
    turn();
    CHECK_EQ(srv.opened, opened + 1);
    CHECK_EQ(srv.sent, 0);
    CHECK(!srv.open);
    CHECK_EQ(u.sc, SC_SEND);
    CHECK(stub_shows(T(E_LINK)) && stub_shows(T(E_LINK_OWN)) && !stub_shows(T(KEY_WLAN)));
    /* the row ON, and the module's own list does not have our root: in
     * words, and no key to a row that is ON already */
    srv.checked = 0;
    mod.err = -468;
    mod.ca = "shackbox_go_daddy_root_g2.der";
    mod.roots.on = mod.roots.there = 1;
    touch(T(KEY_LINK));
    turn();
    CHECK(stub_shows(T(E_NO_LINK)) && stub_shows(T(L_LIST)) && stub_shows("-468"));
    CHECK(!stub_shows(T(E_LINK)) && !stub_shows(T(KEY_WLAN)) && !stub_shows(T(L_ROOTS_OFF)));
    /* the module did not take them */
    mod.err = -453;
    mod.ca = 0;
    mod.roots.there = 0;
    mod.roots.err = -10322;
    touch(T(KEY_LINK));
    turn();
    CHECK(stub_shows(T(L_ROOT)) && stub_shows("-10322") && !stub_shows(T(KEY_WLAN)));
    /* a name that is not the server's: the row can not help */
    memset(&mod, 0, sizeof mod);
    mod.err = -722;
    touch(T(KEY_LINK));
    turn();
    CHECK(stub_shows(T(L_NAME)) && !stub_shows(T(KEY_WLAN)));
    CHECK_EQ(srv.sent, 0);
    opened = srv.opened;
    joined = 0;
    touch(T(KEY_LINK));
    CHECK(stub_shows(T(L_NEED_WIFI)));
    CHECK_EQ(srv.opened, opened);
    joined = 1;
    /* the console's: from the first page too, at the screen's next turn */
    mod.err = 0;
    srv.checked = 1;
    by_exit();
    CHECK_EQ(u.sc, SC_LIST);
    joined = 0;
    CHECK_EQ(logsend_ui_link(), -2);
    joined = 1;
    turn();
    CHECK_EQ(u.sc, SC_LIST);            /* and nothing is left asked for */
    CHECK_EQ(logsend_ui_link(), 0);
    turn();
    turn();
    CHECK_EQ(srv.opened, opened + 1);
    CHECK_EQ(srv.sent, 0);
    CHECK_EQ(u.sc, SC_SEND);
    CHECK(stub_shows(T(E_LINK)));
    by_exit();
    /* on the radio's own cable only: from the network it asks for nothing */
    opened = srv.opened;
    for (int usb = 0; usb < 2; usb++) {
        char w[] = "link", *arg[] = { w };

        on_usb = usb;
        host_text_clear();
        CHECK_EQ(app_def.commands[0].run(1, arg), CMD_OK);
        CHECK_EQ(host_text_has("over USB only"), !usb);
        turn();
        turn();
        CHECK_EQ(srv.opened, opened + usb);
        CHECK_EQ(u.sc, usb ? SC_SEND : SC_LIST);
    }
    CHECK_EQ(srv.sent, 0);
    by_exit();
    /* not while a certificate is being loaded */
    touch(T(KEY_LOAD_NEW));
    CHECK_EQ(logsend_ui_link(), -1);
    by_exit();
}

/* ---- QRZ, eQSL, Club Log, HamQTH and Wavelog: the screens (what is sent,
 * and what never is, is test_logsend_rec's) */

static const char qrz_key[] = "QZKEY-1111-2222";
static const char of_logins[] = "one phrase for them";

static void none_left(int line)
{
    static const char *const what[] = { qrz_key, of_logins };

    for (int i = 0; i < 2; i++) {
        unsigned n = strlen(what[i]);

        if (left_of(what[i], n) || left_of(what[i], n / 2 + 1) || card_has(what[i], n) || stub_shows(what[i])) {
            printf("line %d: \"%s\" is still there\n", line, what[i]);
            CHECK(!"the login is gone");
        }
        CHECK(!host_text_has(what[i]));
    }
    check_gone(line);
    turn();                             /* a look through the log it began on its way out */
    CHECK(!remote_secret());
}

static void to_others(void)
{
    to_send();
    touch(T(U_ROW));
    CHECK_EQ(u.sc, SC_SVC);
}

static void to_login(void)
{
    to_others();
    touch("QRZ");
    CHECK_EQ(u.sc, SC_SVC_ONE);
    touch(T(U_KEY_LOGIN));
    CHECK_EQ(u.sc, SC_SVC_LOGIN);
}

/* a login being typed, at step @at */
enum { L_TYPING, L_TYPED, L_FIRST, L_REPEAT, L_STEPS };
static void login_to(int at)
{
    to_login();
    CHECK(stub_shows(T(U_EMPTY)));
    touch(T(U_F_KEY));
    type(qrz_key, at != L_TYPING);
    if (at == L_TYPING)
        return;
    CHECK(!keys_open() && !stub_shows(qrz_key) && !stub_shows(T(U_EMPTY)));
    CHECK(ls_rec_secret() && remote_secret());
    if (at == L_TYPED)
        return;
    touch(T(KEY_SAVE));
    type(of_logins, at != L_FIRST);
    if (at == L_FIRST)
        return;
    type(of_logins, at != L_REPEAT);
}

static void others(void)
{
    char b[400];
    int opened, rec = srv.opened;

    srv.checked = 1;
    wifi_on = joined = 1;
    utc_now = 1798308000;
    put_log(3);
    again();
    /* all OFF as it comes, and no login: a touch of SEND asks for nothing */
    to_others();
    for (int i = LSVC_QRZ; i < LSVC_N; i++)
        CHECK(!ls_send_cfg()->on[i] && !ls_send_cfg()->from[i] && !ls_send_cfg()->allow_log_only[i]);
    CHECK(stub_shows(T(OFF)) && stub_shows(T(U_NO_LOGIN)));
    CHECK(stub_shows(T(U_NEEDS_KEY)));          /* Club Log's */
    CHECK(!stub_shows(T(U_KEY_FORGET)));
    CHECK(!ls_send_cfg()->master);
    touch(T(SEND_KEY));
    CHECK(!keys_open() && stub_shows(T(U_MASTER)));
    again();
    to_send();
    touch(T(MASTER));                   /* the one above them ON: each of them stays OFF */
    touch(T(U_ROW));
    touch(T(SEND_KEY));
    CHECK(!keys_open() && stub_shows(T(U_E_OFF)));
    /* Club Log offers nothing until the program has its key */
    touch("Club Log");
    CHECK_EQ(u.sc, SC_SVC_ONE);
    CHECK(stub_shows(T(U_KEY_FIRST)));
    CHECK(!stub_shows(T(SEND_KEY)) && !stub_shows(T(U_KEY_LOGIN)) && !stub_shows(T(U_SWITCH)));
    by_back();
    CHECK_EQ(u.sc, SC_SVC);
    /* the switch does not go ON without a login */
    touch("QRZ");
    touch(T(U_SWITCH));
    CHECK(!ls_send_cfg()->on[LSVC_QRZ] && stub_shows(T(U_W_LOGIN)));
    touch(T(SEND_KEY));
    CHECK(!keys_open() && stub_shows(T(U_E_OFF)));

    /* every way out of typing a login: nothing of it is anywhere */
    for (int at = 0; at < L_STEPS; at++)
        for (int w = 0; w < WAYS; w++) {
            again();
            login_to(at);
            CHECK(remote_secret());
            ways[w]();
            none_left(9000 + at * 10 + w);
        }
    /* the passphrase too short, and the repeat another one */
    again();
    login_to(L_TYPED);
    touch(T(KEY_SAVE));
    type("too short", 1);
    CHECK(stub_shows(T(WHY_PHRASE_SHORT)) && !keys_open());
    touch(T(KEY_SAVE));
    type(of_logins, 1);
    type("something other than it", 1);
    CHECK(stub_shows(T(WHY_NO_MATCH)) && !ls_job_busy());
    CHECK(!left_of(of_logins, sizeof of_logins - 1));
    /* saved: it is for this call, and it did not switch anything ON */
    touch(T(KEY_SAVE));
    type(of_logins, 1);
    type(of_logins, 1);
    CHECK_EQ(u.sc, SC_SVC_ONE);
    CHECK(stub_shows(T(U_E_SAVED)));
    none_left(9100);
    CHECK(!ls_send_cfg()->on[LSVC_QRZ]);
    CHECK_STR(ls_rec_logins()->call[LSVC_QRZ], "Q0XYZ");
    opened = srv.opened;
    CHECK_EQ(opened, rec);

    /* ON: only contacts from today on, until "older too" */
    touch(T(U_SWITCH));
    CHECK(ls_send_cfg()->on[LSVC_QRZ]);
    CHECK_EQ(ls_send_cfg()->from[LSVC_QRZ], 20261226);
    CHECK_EQ(ls_rec_view()->waiting, 0);
    CHECK_EQ(ls_rec_view()->older, 3);
    touch(T(U_OLD));
    CHECK_EQ(ls_rec_view()->waiting, 3);
    CHECK_EQ(ls_rec_view()->older, 0);

    /* every way out while the passphrase is typed, and while it connects */
    srv_host = "logbook.qrz.com";
    srv.answer = "HTTP/1.1 200 OK\r\n\r\nRESULT=OK&COUNT=1";
    keep_card();
    for (int w = 0; w < WAYS; w++) {
        again();
        to_others();
        touch(T(SEND_KEY));
        type(of_logins, 0);
        ways[w]();
        none_left(9200 + w);
        CHECK_EQ(srv.opened, opened);
    }
    for (int w = 0; w < WAYS; w++) {
        if (ways[w] == by_time)
            continue;
        again();
        to_others();
        touch(T(SEND_KEY));
        srv.opening = ways[w] == by_exit ? by_back : ways[w];
        type(of_logins, 1);
        CHECK(!srv.opening);
        killed = 0;                     /* (asked for in the worker's own turn here, it can not end before) */
        if (!u.built)
            logsend_ui_forget();
        turn();
        turn();
        CHECK_EQ(srv.sent, 0);
        CHECK(!sta_has("|QRZ|SENT|"));
        none_left(9300 + w);
        CHECK_EQ(srv.opened, opened + 1);
        srv.opened = opened;
        old_card();
    }
    /* sent: three, each once */
    again();
    to_others();
    touch(T(SEND_KEY));
    type(of_logins, 1);
    for (int i = 0; i < 9 && u.sc == SC_SENDING; i++)
        turn();
    CHECK_EQ(u.sc, SC_SVC);
    lv_snprintf(b, sizeof b, T(U_S_LINE), "QRZ", 3, 0, 0, "");
    CHECK(stub_shows(b));
    CHECK_EQ(srv.opened, opened + 3);
    CHECK(sta_has("|1|QRZ|DONE|"));
    none_left(9400);
    touch(T(SEND_KEY));
    type(of_logins, 1);
    CHECK_EQ(srv.opened, opened + 3);

    /* the radio's settings reset: OFF, all of it, though the card has the login still */
    {
        uint8_t mine = set_flag;

        set_flag = 0;
        again();
        touch(T(SEND_KEY));
        CHECK_EQ(u.sc, SC_SEND_FIRST);
        CHECK(!ls_send_cfg()->master && !ls_send_cfg()->on[LSVC_QRZ] && !ls_send_cfg()->from[LSVC_QRZ]);
        set_flag = mine;
    }
    /* FORGET ALL asks once more, then the logins are gone from the card */
    again();
    to_others();
    CHECK(card_has("SBLG", 4));
    touch(T(U_KEY_FORGET));
    CHECK(stub_shows(T(U_FORGET_ASK)) && card_has("SBLG", 4));
    touch(T(U_KEY_FORGET_SURE));
    CHECK(stub_shows(T(U_FORGOTTEN)) && !card_has("SBLG", 4));
    CHECK_EQ(ls_rec_logins_state(), 1);
    none_left(9500);
    srv_host = "lotw.arrl.org";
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
    given_up_reading();
    again();
    a_test_one();
    again();
    card_faults();
    not_the_keys();
    again();
    place();
    again();
    from_the_web();
    again();
    sealed_too_late();
    no_random();
    sealed_and_deleted();
    again();
    sending();
    linking();
    others();
    CHECK(!host_text_has("Q0XYZ"));             /* nor is the call in the log */
    CHECK_EQ(exited, 0);
    return check_done("test_logsend_flow");
}
#endif
