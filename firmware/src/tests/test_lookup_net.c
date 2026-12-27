/* app/lookup_net.c, the station page's LOOK UP online, whole: the library's
 * PC build, a FAT card image with LOOKUP.TXT and LOOKUP.BIN, and made-up
 * QRZ and HamQTH servers behind a fake Wi-Fi stream (upd_fake_net.h).
 * Nothing real is contacted; calls, names and logins are made up.
 *  - OFF (the default) sends nothing; ON without a login, a clock, Wi-Fi or
 *    a checked link neither;
 *  - login, look-up, the answer in LOOKUP.BIN, the session kept for the
 *    next call, renewed once when the service dropped it;
 *  - the card first: a fresh answer is shown and nothing is sent;
 *  - HamQTH after QRZ, when QRZ can not answer;
 *  - a refused login is not sent again until LOOKUP.TXT is another;
 *  - no password, key or user name in the log, the console or LOOKUP.BIN,
 *    and none left on the heap when it is given back. */
#include <stdio.h>
#include <stdlib.h>
#ifdef LOOKUP_NO_LIB
#include "host.h"
int main(void)
{
    printf("test_lookup_net: not run: no PC build of the library with sbx_lookup_*\n");
    return check_done("test_lookup_net");
}
#else
#include "rtos.h"
#include "upd_fake_net.h"
/* the heap's blocks looked through as they are given back */
static int leaked;
static void watch_free(void *p);
#define vPortFree watch_free
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/http_req.c"
#include "../app/https_get.c"
#include "../app/net_get.c"
#include "../app/lookup_cfg.c"
#undef DATE
#define timeset_unix test_unix            /* the test's clock (timeset.c is linked for the words) */
#include "../app/lookup_net.c"
#undef vPortFree

#define QPASS "Qrz-made;up&1"
#define HPASS "Ham-made-up-2"
#define QPASS_URL "Qrz-made%3Bup%261"
#define KEY1  "0a1b2c3d4e5f60718293a4b5c6d7e8f9"
#define KEY2  "ffeeddccbbaa99887766554433221100"
#define HKEY  "5f4e3d2c1b0a99887766554433221100aabbccdd"
static const char *const secrets_[] = { QPASS, HPASS, QPASS_URL, KEY1, KEY2, HKEY, "Q0USER", "Q9USER" };

static int holds(const uint8_t *p, size_t n, const char *t)
{
    size_t k = strlen(t);

    for (size_t i = 0; i + k <= n; i++)
        if (!memcmp(p + i, t, k))
            return 1;
    return 0;
}

static void watch_free(void *p)
{
    struct host_block *b = (struct host_block *)p - 1;

    for (unsigned k = 0; k < 6; k++)
        leaked += holds(p, b->n, secrets_[k]);
    vPortFree(p);
}

/* ---- the radio round it */

struct gps_state gps;
static uint32_t utc = 1797600000u, ip = 0x0100007F;
static uint8_t on;
static int roots_on = 1, forgets;
static char out[20000];                 /* every line of the log and the console */
static int out_n;

int card_open(void) { return 1; }
uint32_t timeset_unix(const struct gps_state *g, uint32_t now) { return utc; }
uint32_t wifi_address(int *o) { return ip; }
int wifi_roots_wanted(void) { return roots_on; }
void stn_forget(void) { forgets++; }
void settings_read(size_t off, void *dst, size_t n)
{
    CHECK(off == offsetof(struct settings, lookup_on) && n == 1);
    *(uint8_t *)dst = on;
}
static void put_out(const char *fmt, va_list ap)
{
    out_n += vsnprintf(out + out_n, sizeof out - (size_t)out_n, fmt, ap);
    if (out_n > (int)sizeof out - 1000)
        out_n = 0;
}
void log_write(enum log_level level, const char *tag, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    put_out(fmt, ap);
    va_end(ap);
}
void say(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    put_out(fmt, ap);
    va_end(ap);
}
static char masked[2][65];
void log_secret(int slot, const char *t)
{
    CHECK(slot == LOG_SECRET_LOOKUP || slot == LOG_SECRET_LOOKUP + 1);
    CHECK(slot < LOG_SECRETS);
    snprintf(masked[slot - LOG_SECRET_LOOKUP], 65, "%s", t ? t : "");
}

/* ---- the two servers */

static const char *qrz_key;             /* the session QRZ takes now; 0 it refuses every login */
static const char *q_pass = QPASS_URL;
static int qrz_gone;                    /* it drops the session each time */
static int qrz_part, qrz_none, qrz_error, qrz_500, ham_none;
static int q_logins, q_calls, h_logins, h_calls;
static char xml[3000];

static void route(const char *path, struct fs_answer *a)
{
    a->status = 200;
    xml[0] = 0;
    CHECK_EQ(fs.secure, TCP_STREAM_TLS);
    CHECK(fs.checked);
    if (!strcmp(fs.host, "xmldata.qrz.com")) {
        if (qrz_500) {
            a->status = 503;
        } else if (!strncmp(path, "/xml/current/?username=", 23)) {
            q_logins++;
            snprintf(xml, sizeof xml, "/xml/current/?username=Q0USER;password=%s;agent=ShackBox", q_pass);
            CHECK_STR(path, xml);
            snprintf(xml, sizeof xml, qrz_key
                     ? "<QRZDatabase><Session><Key>%s</Key><SubExp>x</SubExp>%s</Session></QRZDatabase>"
                     : "<QRZDatabase><Session><Error>Username/password incorrect</Error></Session></QRZDatabase>", qrz_key,
                     qrz_part ? "<Message>A subscription is required to obtain the complete data.</Message>" : "");
        } else {
            char want[100];

            q_calls++;
            snprintf(want, sizeof want, "/xml/current/?s=%s;callsign=", qrz_key);
            if (qrz_gone || strncmp(path, want, strlen(want)))
                snprintf(xml, sizeof xml, "<QRZDatabase><Session><Error>Session Timeout</Error></Session></QRZDatabase>");
            else if (qrz_none)
                snprintf(xml, sizeof xml, "<QRZDatabase><Session><Error>Not found: X</Error><Key>%s</Key></Session></QRZDatabase>", qrz_key);
            else if (qrz_error)
                snprintf(xml, sizeof xml, "<QRZDatabase><Session><Error>Made-up trouble</Error><Key>%s</Key></Session></QRZDatabase>", qrz_key);
            else
                snprintf(xml, sizeof xml, "<QRZDatabase><Callsign><call>%s</call><fname>Pat</fname><name>Example</name>"
                         "<addr1>1 Made Up Lane</addr1><addr2>Testville</addr2><country>Testland</country>%s"
                         "<email>nobody@example.invalid</email></Callsign><Session><Key>%s</Key></Session></QRZDatabase>",
                         path + strlen(want), qrz_part ? "" : "<grid>JJ00aa</grid><lat>0.5</lat><lon>0.5</lon>", qrz_key);
        }
    } else {
        CHECK_STR(fs.host, "www.hamqth.com");
        if (!strncmp(path, "/xml.php?u=", 11)) {
            h_logins++;
            CHECK_STR(path, "/xml.php?u=Q9USER&p=" HPASS);
            snprintf(xml, sizeof xml, "<HamQTH><session><session_id>" HKEY "</session_id></session></HamQTH>");
        } else {
            h_calls++;
            CHECK(!strncmp(path, "/xml.php?id=" HKEY "&callsign=", 12 + 40 + 10));
            snprintf(xml, sizeof xml, ham_none ? "<HamQTH><session><error>Callsign not found</error></session></HamQTH>"
                     : "<HamQTH><search><callsign>q1abc</callsign><nick>Sam</nick><qth>Madeup</qth><grid>JJ11</grid></search></HamQTH>");
        }
    }
    a->body = (const uint8_t *)xml;
    a->len = strlen(xml);
}

/* ---- the card */

static uint8_t image[16 << 20], file[16384] __attribute__((aligned(4)));
static uint32_t config_dir;

static void make_card(void)
{
    uint32_t shack;
    FILE *fp;

    if (system("rm -f lookup_net.img; mkfs.vfat -C -F 16 lookup_net.img 16384 >/dev/null") ||
        !(fp = fopen("lookup_net.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &ic705_dir), 0);
    CHECK_EQ(fat_mkdir(0, SDP_NEW_HOME, 0x5B87, 0, &shack), 0);
    CHECK_EQ(fat_mkdir(shack, SDP_D_CONFIG, 0x5B87, 0, &config_dir), 0);
}

static void put_text(const char *name, const char *t)
{
    memcpy(file, t, strlen(t));
    CHECK_EQ(fat_done(fat_write(config_dir, name, file, (uint32_t)strlen(t), 0x5B87, 0)), 0);
}

static uint32_t get_bin(void)
{
    uint32_t cl, n;

    if (fat_find_in(config_dir, "LOOKUP.BIN", 0, &cl, &n))
        return 0;
    CHECK(n <= sizeof file);
    CHECK_EQ(fat_load(cl, n, file, sizeof file), 0);
    return n;
}

#define QLOGIN "QRZ_USER=Q0USER\r\nQRZ_PASSWORD=" QPASS "\r\n"
#define HLOGIN "HAMQTH_USER=Q9USER\r\nHAMQTH_PASSWORD=" HPASS "\r\n"

/* back to a radio just switched on, with this LOOKUP.TXT (0 none) */
static void power_on(const char *txt)
{
    if (rules) {
        sbx_lookup_work_done(rules);
        watch_free(rules);
        rules = 0;
    }
    memset(ses, 0, sizeof ses);
    memset(&q, 0, sizeof q);
    make_card();
    if (txt)
        put_text("LOOKUP.TXT", txt);
    fs_reset();
    fs.checked = 1;
    fs_route = route;
    on = LOOKUP_SAVED_ON;
    ip = 1;
    roots_on = 1;
    utc += 86400;
    qrz_key = KEY1;
    qrz_gone = qrz_part = qrz_none = qrz_error = qrz_500 = ham_none = 0;
    q_logins = q_calls = h_logins = h_calls = forgets = 0;
}



/* LOOK UP touched for @call, the remote task's turns to its end: STN_WHY_* */
static int look(const char *call)
{
    CHECK_EQ(lookup_net_ask(call), 0);
    CHECK_EQ(lookup_net_said(call), stn_norm(call, (char[STN_CALL]){ 0 }) ? STN_WHY_NO_CALL : STN_WHY_ASKING);
    for (int k = 0; k < 40000 && lookup_net_busy(); k++) {
        lookup_net_poll();
        host_rtos_ticks += 10;
        fs_nap();
    }
    CHECK(!lookup_net_busy());
    CHECK(!j);
    CHECK_EQ(fs.opens, fs.closes);
    CHECK_EQ(host_heap_blocks, rules ? 1 : 0);
    return lookup_net_said(call);
}

static void test_off(void)
{
    static const uint8_t v[] = { 0, 1, 0x5B, 0xA5, 255 };

    power_on(QLOGIN HLOGIN);
    for (unsigned k = 0; k < sizeof v; k++) {
        on = v[k];
        CHECK_EQ(look("Q1ABC"), STN_WHY_OFF);
    }
    CHECK_EQ(fs.opens, 0);
    CHECK_EQ(get_bin(), 0);
    on = LOOKUP_SAVED_ON;
    for (int k = 0; k < 5000; k++) {    /* ON alone asks nothing either */
        lookup_net_poll();
        host_rtos_ticks += 10;
    }
    CHECK_EQ(fs.opens, 0);
    CHECK_EQ(lookup_net_said("Q1ABC"), STN_WHY_OFF);
    CHECK_EQ(lookup_net_said("Q2ABC"), -1);
    CHECK_EQ(lookup_net_ask("no call"), 0);
    CHECK(!lookup_net_busy());
}

static void test_not_sent(void)
{
    power_on(0);
    CHECK_EQ(look("Q1ABC"), STN_WHY_NO_ACCOUNT);
    power_on("QRZ_USER=Q0USER\n");
    CHECK_EQ(look("Q1ABC"), STN_WHY_NO_ACCOUNT);
    power_on(QLOGIN);
    ip = 0;
    CHECK_EQ(look("Q1ABC"), STN_WHY_NO_WIFI);
    ip = 1;
    {
        uint32_t t = utc;

        utc = 0;
        CHECK_EQ(look("Q1ABC"), STN_WHY_NO_CLOCK);
        utc = t;
    }
    CHECK_EQ(fs.opens, 0);
    /* a link the module did not check: not one byte */
    fs.checked = 0;
    CHECK_EQ(look("Q1ABC"), STN_WHY_NOT_CHECKED);
    roots_on = 0;
    fs.open_fails = TCPS_NOT_VERIFIED;
    CHECK_EQ(look("Q1ABC"), STN_WHY_NO_TLS);
    CHECK_EQ(fs.req_n, 0);
    CHECK_EQ(fs.requests, 0);
    /* and none of it counts as a request: the next try may go at once */
    fs.open_fails = 0;
    fs.checked = 1;
    CHECK_EQ(look("Q1ABC"), STN_WHY_SAVED);
    power_on(QLOGIN);
    fs.refuse_open = 1;
    CHECK_EQ(look("Q1ABC"), STN_WHY_BUSY);
    fs.refuse_state = TCPS_NO_MEM;
    CHECK_EQ(look("Q1ABC"), STN_WHY_NO_MEM);
    power_on(QLOGIN);
    host_heap_largest = 5000;
    CHECK_EQ(look("Q1ABC"), STN_WHY_NO_MEM);
    host_heap_largest = (size_t)-1;
}

static void test_good(void)
{
    struct sbx_lookup_rec r;
    uint32_t n;

    power_on(QLOGIN HLOGIN);
    CHECK_EQ(look("q1abc/p"), STN_WHY_SAVED);   /* asked by its home call */
    CHECK_EQ(q_logins, 1);
    CHECK_EQ(q_calls, 1);
    CHECK_EQ(h_logins, 0);              /* QRZ had it */
    CHECK_EQ(forgets, 1);
    CHECK_EQ(lookup_net_said("Q1ABC"), STN_WHY_SAVED);
    n = get_bin();
    CHECK_EQ(n, SBX_LOOKUP_CACHE_LEN);
    CHECK_EQ(sbx_lookup_cache_find(file, n, SBX_LOOKUP_QRZ, "Q1ABC", &r), 0);
    CHECK_STR(r.name, "Pat Example");
    CHECK_STR(r.qth, "Testville");
    CHECK_STR(r.grid, "JJ00aa");
    CHECK_EQ(r.fetched, utc);
    CHECK(!holds(file, n, "Made Up Lane") && !holds(file, n, "example.invalid"));
    /* the card first */
    CHECK_EQ(look("Q1ABC"), STN_WHY_FRESH);
    CHECK_EQ(fs.requests, 2);
    /* the session goes on for another call; both are in the file */
    utc += 60;
    CHECK_EQ(look("Q2ABC"), STN_WHY_SAVED);
    CHECK_EQ(q_logins, 1);
    CHECK_EQ(q_calls, 2);
    CHECK_EQ(get_bin(), 2 * SBX_LOOKUP_CACHE_LEN);
    /* too soon after the last: HamQTH is asked meanwhile */
    CHECK_EQ(look("Q3ABC"), STN_WHY_SAVED);
    CHECK_EQ(q_calls, 2);
    CHECK_EQ(h_calls, 1);
    /* 30 days on it may be asked again, in its own place */
    utc += 31 * 86400;
    CHECK_EQ(look("Q1ABC"), STN_WHY_SAVED);
    CHECK_EQ(get_bin(), 3 * SBX_LOOKUP_CACHE_LEN);
    /* one at a time */
    CHECK_EQ(lookup_net_ask("Q4ABC"), 0);
    CHECK_EQ(lookup_net_ask("Q5ABC"), -1);
    CHECK_EQ(lookup_net_said("Q5ABC"), -1);
    /* turned OFF under way: the link closed, nothing of a login kept */
    for (int k = 0; k < 4; k++)
        lookup_net_poll();
    CHECK(j != 0);
    on = 0;
    lookup_net_poll();
    CHECK(!j);
    CHECK_EQ(lookup_net_said("Q4ABC"), STN_WHY_OFF);
    CHECK_EQ(fs.opens, fs.closes);
    CHECK(!ses[0].key[0] && !ses[1].key[0] && !ses[0].of && !masked[0][0] && !masked[1][0]);
    /* ... and with nothing asked */
    on = LOOKUP_SAVED_ON;
    utc += 60;
    CHECK_EQ(look("Q6ABC"), STN_WHY_SAVED);
    CHECK(ses[0].key[0] != 0);
    CHECK_STR(masked[0], QPASS);        /* the log's stars cover it */
    on = 0;
    host_rtos_ticks += 2000;
    lookup_net_poll();
    CHECK(!ses[0].key[0] && !ses[0].of);
}

static void test_session(void)
{
    power_on(QLOGIN);
    CHECK_EQ(look("Q1ABC"), STN_WHY_SAVED);
    qrz_key = KEY2;                     /* QRZ dropped the first */
    utc += 60;
    CHECK_EQ(look("Q2ABC"), STN_WHY_SAVED);
    CHECK_EQ(q_logins, 2);
    CHECK_EQ(q_calls, 3);
    qrz_gone = 1;                       /* and drops each one: one new login, no more */
    utc += 60;
    CHECK_EQ(look("Q3ABC"), STN_WHY_ANSWER);
    CHECK_EQ(q_logins, 3);
    CHECK_EQ(q_calls, 5);
    /* HamQTH's hour */
    power_on(HLOGIN);
    CHECK_EQ(look("Q1ABC"), STN_WHY_SAVED);
    utc += 3299;
    CHECK_EQ(look("Q2ABC"), STN_WHY_SAVED);
    CHECK_EQ(h_logins, 1);
    utc += 60;
    CHECK_EQ(look("Q3ABC"), STN_WHY_SAVED);
    CHECK_EQ(h_logins, 2);
}

static void test_refused(void)
{
    char w[64];

    power_on(QLOGIN);
    qrz_key = 0;
    CHECK_EQ(look("Q1ABC"), STN_WHY_REFUSED);
    lookup_net_words(w, sizeof w);
    CHECK_STR(w, "Username/password incorrect");
    CHECK_EQ(q_logins, 1);
    utc += 600;
    CHECK_EQ(look("Q1ABC"), STN_WHY_REFUSED);
    CHECK_EQ(q_logins, 1);              /* not sent again */
    qrz_key = KEY1;
    put_text("LOOKUP.TXT", QLOGIN HLOGIN);      /* the same QRZ login: still not; HamQTH answers */
    CHECK_EQ(look("Q1ABC"), STN_WHY_SAVED);
    CHECK_EQ(q_logins, 1);
    CHECK_EQ(h_calls, 1);
    ham_none = 1;                       /* it has not: the refusal is what the operator must know */
    utc += 60;
    CHECK_EQ(look("Q2ABC"), STN_WHY_REFUSED);
    q_pass = QPASS_URL "x";             /* typed anew: this one is sent */
    put_text("LOOKUP.TXT", "QRZ_USER= Q0USER\nQRZ_PASSWORD=" QPASS "x\n");
    CHECK_EQ(look("Q2ABC"), STN_WHY_SAVED);
    CHECK_EQ(q_logins, 2);
    q_pass = QPASS_URL;
    utc += 60;
    put_text("LOOKUP.TXT", "HAMQTH_USER=Q9USER\nHAMQTH_PASSWORD=with a blank\n");
    CHECK_EQ(look("Q7ABC"), STN_WHY_NO_ACCOUNT);        /* the library has no place for one */
}

static void test_other_ends(void)
{
    char w[64];

    power_on(QLOGIN HLOGIN);
    qrz_none = 1;
    CHECK_EQ(look("Q1ABC"), STN_WHY_SAVED);     /* HamQTH's */
    CHECK_EQ(h_calls, 1);
    ham_none = 1;
    utc += 60;
    CHECK_EQ(look("Q2ABC"), STN_WHY_NOT_LISTED);
    power_on(QLOGIN);
    qrz_none = 1;
    CHECK_EQ(look("Q1ABC"), STN_WHY_NOT_LISTED);        /* no HamQTH login is no news */
    CHECK_EQ(look("Q2ABC"), STN_WHY_WAIT);
    CHECK_EQ(get_bin(), 0);
    power_on(QLOGIN);
    qrz_error = 1;
    CHECK_EQ(look("Q1ABC"), STN_WHY_ANSWER);
    lookup_net_words(w, sizeof w);
    CHECK_STR(w, "Made-up trouble");
    power_on(QLOGIN);
    qrz_500 = 1;
    CHECK_EQ(look("Q1ABC"), STN_WHY_ANSWER);
    CHECK_EQ(look("Q1ABC"), STN_WHY_WAIT);      /* the wait after a failure */
    utc += 40;
    qrz_500 = 0;
    CHECK_EQ(look("Q1ABC"), STN_WHY_SAVED);
    power_on(QLOGIN);
    qrz_part = 1;                       /* no subscription: what there is is saved, and why there is no more */
    CHECK_EQ(look("Q1ABC"), STN_WHY_NO_SUBSCRIPTION);
    CHECK_EQ(get_bin(), SBX_LOOKUP_CACHE_LEN);
    power_on(QLOGIN);
    fs.stall_at = 30;
    CHECK_EQ(look("Q1ABC"), STN_WHY_NO_LINK);
    power_on(QLOGIN);                   /* a damaged LOOKUP.BIN is used again, whole records kept */
    put_text("LOOKUP.BIN", "not a record at all");
    CHECK_EQ(look("Q1ABC"), STN_WHY_SAVED);
    CHECK_EQ(get_bin(), SBX_LOOKUP_CACHE_LEN);
}

static void test_day(void)
{
    int n = 0;

    power_on(QLOGIN);
    utc = (utc / 86400 + 1) * 86400;
    for (char c[8] = "Q0AAA"; n < 600; n++, utc += 11) {
        c[2] = (char)('A' + n / 26 % 26);
        c[3] = (char)('A' + n % 26);
        if (look(c) != STN_WHY_SAVED)
            break;
    }
    CHECK_EQ(n, 499);                   /* 500 requests a day: the login is one */
    CHECK_EQ(lookup_net_said("Q0TFA"), STN_WHY_DAILY);
    CHECK_EQ(get_bin(), LOOKUP_FILE_MAX);       /* 64 records, never more */
}

static void test_secrets(void)
{
    lookup_net_report();
    CHECK(holds((uint8_t *)out, (size_t)out_n, "QRZ login"));   /* it did say something */
    CHECK(holds((uint8_t *)out, (size_t)out_n, "QRZ"));
    for (unsigned k = 0; k < sizeof secrets_ / sizeof secrets_[0]; k++)
        CHECK(!holds((uint8_t *)out, (size_t)out_n, secrets_[k]));
    for (uint32_t n = get_bin(), k = 0; k < 8; k++)
        CHECK(!holds(file, n, secrets_[k]));
    CHECK_EQ(leaked, 0);
}

int main(void)
{
    test_off();
    test_not_sent();
    test_good();
    test_session();
    test_refused();
    test_other_ends();
    test_secrets();
    test_day();
    test_secrets();
    return check_done("test_lookup_net");
}
#endif
