/* app/heard_run.c, the Heard Map's fetch, whole: the library's PC build, a
 * FAT card image and made-up wspr.live and PSKReporter servers behind a
 * fake Wi-Fi stream (upd_fake_net.h). Nothing real is contacted.
 *  - OFF (the default) nothing is asked, whatever else is there;
 *  - only over a checked link, only the operator's own call in the query;
 *  - each source at its pace, a longer wait after each failure;
 *  - both sources on the map, HEARD.BIN written and read at the next start;
 *  - the station page's LOOK UP goes first; OFF or another call clears it. */
#include <stdio.h>
#include <stdlib.h>
#ifdef HEARD_NO_LIB
#include "host.h"
int main(void)
{
    printf("test_heard_run: not run: no PC build of the library with sbx_heard_*\n");
    return check_done("test_heard_run");
}
#else
#include "rtos.h"
#include "upd_fake_net.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/http_req.c"
#include "../app/https_get.c"
#include "../app/net_get.c"
#include "../app/heard.c"
#undef DATE
#include "../app/heard_run.c"

struct gps_state gps;
static uint32_t base = 1797600000u, ms, ip = 1;
static uint8_t on;
static char call_[13] = "Q0TEST", grid_[8] = "JJ00";
static int lookup;
static int clock_ok = 1;

int card_open(void) { return 1; }
uint32_t timeset_unix(const struct gps_state *g, uint32_t now) { return clock_ok ? base + now / 1000 : 0; }
uint32_t wifi_address(int *o) { return ip; }
int lookup_net_busy(void) { return lookup; }
void wspr_rx_grid(char *g) { strcpy(g, grid_); }
void settings_read(size_t off, void *dst, size_t n)
{
    if (off == offsetof(struct settings, heard))
        *(uint8_t *)dst = on;
    else if (off == offsetof(struct settings, ft8_call) && n == 12)
        memcpy(dst, call_, 12);
    else
        CHECK(!"a setting the Heard Map has no business with");
}
static char said[2000];
void log_write(enum log_level level, const char *tag, const char *fmt, ...) { }
void say(const char *fmt, ...)
{
    va_list ap;
    size_t n = strlen(said);

    va_start(ap, fmt);
    vsnprintf(said + n, sizeof said - n, fmt, ap);
    va_end(ap);
}

static int w_asks, p_asks, down, long_answer;
static uint32_t w_ms, p_ms, w_gap, p_gap;
static char text[60000];

static void route(const char *path, struct fs_answer *a)
{
    uint32_t now = base + ms / 1000;

    a->status = down ? 503 : 200;
    CHECK_EQ(fs.secure, TCP_STREAM_TLS);
    CHECK(fs_strstr(fs.req, "Q0TEST") || fs_strstr(fs.req, "Q1TEST"));
    CHECK(!fs_strstr(fs.req, "JJ00"));                  /* our place is nobody's */
    CHECK(fs_strstr(fs.req, "\r\nUser-Agent: ShackBox\r\n") != 0);
    if (!strcmp(fs.host, "db1.wspr.live")) {
        size_t n = 0;

        w_gap = ms - w_ms, w_ms = ms, w_asks++;
        text[0] = 0;
        for (int k = 0; k < (long_answer ? 500 : 3); k++)
            n += (size_t)snprintf(text + n, sizeof text - n, "{\"t\":%u,\"rx_sign\":\"Q%dRX\",\"rx_loc\":\"JJ11\",\"snr\":-%d,"
                                  "\"band\":7,\"frequency\":7040100}\n", now - 60 - (uint32_t)k, k % 10, k % 30);
    } else {
        CHECK_STR(fs.host, "retrieve.pskreporter.info");
        p_gap = ms - p_ms, p_ms = ms, p_asks++;
        snprintf(text, sizeof text, "<receptionReports><receptionReport receiverCallsign=\"Q5PSK\" receiverLocator=\"JJ22\" "
                 "senderCallsign=\"Q0TEST\" frequency=\"14074500\" flowStartSeconds=\"%u\" mode=\"FT8\" sNR=\"-7\"/></receptionReports>",
                 now - 30);
    }
    a->body = (const uint8_t *)text;
    a->len = strlen(text);
}

static uint8_t image[16 << 20];
static uint32_t config_dir;

static void make_card(void)
{
    uint32_t shack;
    FILE *fp;

    if (system("rm -f heard_run.img; mkfs.vfat -C -F 16 heard_run.img 16384 >/dev/null") ||
        !(fp = fopen("heard_run.img", "rb"))) {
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

/* the remote task for @s seconds */
static void run(int s)
{
    for (int k = 0; k < s * 100; k++) {
        ms += 10;
        fs_nap();
        heard_run_poll(ms);
    }
}

static int count(void)
{
    struct heard_map m;

    heard_run_snapshot(&m);
    return m.n;
}

/* switched on again: nothing of the last run but the card */
static void power_on(void)
{
    memset(&map, 0, sizeof map);
    memset(&plan, 0, sizeof plan);
    memset((void *)&seen, 0, sizeof seen);
    memset(fails, 0, sizeof fails);
    memset(of, 0, sizeof of);
    started = file_read = unfiled = 0;
    filed_s = 0;
    w_asks = p_asks = 0;
}

static void test_off(void)
{
    static const uint8_t v[] = { 0, 1, 0x5B, 255 };

    for (unsigned k = 0; k < sizeof v; k++) {
        on = v[k];
        run(700);
    }
    CHECK_EQ(fs.opens, 0);
    heard_run_info();
    CHECK(fs_strstr(said, "heard: off") != 0);
    on = HEARD_SAVED_ON;
    ip = 0;
    run(400);
    ip = 1, call_[0] = 0;
    run(400);
    call_[0] = 'Q', grid_[0] = 0;
    run(400);
    grid_[0] = 'J', clock_ok = 0;
    run(400);
    clock_ok = 1;
    CHECK_EQ(fs.opens, 0);
}

static void test_fetch(void)
{
    struct heard_map m;
    uint32_t cl, n;

    /* not checked: not a byte */
    fs.checked = 0;
    run(30);
    CHECK(fs.opens > 0);
    CHECK_EQ(fs.requests, 0);
    CHECK_EQ(count(), 0);
    power_on();
    fs.checked = 1;
    run(30);
    CHECK_EQ(w_asks, 1);
    CHECK_EQ(p_asks, 1);
    heard_run_snapshot(&m);
    CHECK_EQ(m.n, 4);
    CHECK_STR(m.s[0].call, "Q5PSK");    /* the newest first, whichever source */
    CHECK_EQ(m.s[0].source, SBX_HEARD_SRC_PSKREPORTER);
    CHECK_EQ(m.s[1].source, SBX_HEARD_SRC_WSPR_LIVE);
    CHECK_EQ(m.have_own, 1);
    CHECK(m.own_lat_e6 > 0 && m.own_lat_e6 < 1000000);
    CHECK_EQ(host_heap_blocks, 0);
    CHECK(!fat_find_in(config_dir, "HEARD.BIN", 0, &cl, &n) && n > 32);
    /* the pace: neither again within 300 s */
    run(250);
    CHECK_EQ(w_asks + p_asks, 2);
    run(100);
    CHECK_EQ(w_asks, 2);
    CHECK_EQ(p_asks, 2);
    CHECK(w_gap >= 299000 && p_gap >= 299000);
    CHECK_EQ(count(), 4);               /* a new answer in the old one's place */
    said[0] = 0;
    heard_run_info();
    CHECK(fs_strstr(said, "4 stations on the map; 4 queries, 4 answers, the last: an answer") != 0);
    /* failures: the wait grows, the map stays */
    down = 1;
    run(330);
    CHECK_EQ(w_asks, 3);
    CHECK_EQ(count(), 4);
    run(620);
    CHECK_EQ(w_asks, 4);
    CHECK(w_gap >= 599000);
    run(1000);
    CHECK_EQ(w_asks, 4);
    down = 0;
    run(300);
    CHECK_EQ(w_asks, 5);
    run(310);
    CHECK_EQ(w_asks, 6);                /* an answer: its own pace again */
    CHECK_EQ(host_heap_blocks, 0);
}

static void test_start_again(void)
{
    power_on();
    down = 1;
    run(3);
    CHECK_EQ(count(), 4);               /* HEARD.BIN's */
    down = 0;
    memcpy(call_, "Q1TEST", 7);         /* another call: not that one's spots */
    run(3);
    CHECK_EQ(count(), 0);
    run(700);
    CHECK_EQ(count(), 4);
    on = 0;
    run(2);
    CHECK_EQ(count(), 0);               /* OFF: gone from the map */
    memcpy(call_, "Q0TEST", 7);
}

static void test_lookup_first(void)
{
    power_on();
    on = HEARD_SAVED_ON;
    fs.never_opens = 1;
    run(2);
    CHECK(f != 0);                      /* one under way */
    lookup = 1;
    run(1);
    CHECK(!f);
    CHECK_EQ(fs.opens, fs.closes);
    run(700);
    CHECK_EQ(fs.opens, fs.closes);
    CHECK_EQ(w_asks + p_asks, 0);
    lookup = 0;
    fs.never_opens = 0;
    run(30);
    CHECK(w_asks + p_asks > 0);
    /* an answer longer than the room: its first rows, whole */
    power_on();
    long_answer = 1;
    run(30);
    CHECK_EQ(count(), HEARD_MAX);
    /* no memory: nothing, and no harm */
    power_on();
    host_heap_largest = 5000;
    run(400);
    CHECK_EQ(w_asks + p_asks, 0);
    host_heap_largest = (size_t)-1;
    run(400);
    CHECK(w_asks + p_asks > 0);
    CHECK_EQ(host_heap_blocks, 0);
}

/* for the pages: one station's report, the list as JSON */
static void test_pages(void)
{
    static char out[HEARD_JSON_MAX + 1];
    sbx_heard_spot s, got;
    int64_t as_of = 0;
    int n;

    memset(&s, 0, sizeof s);
    memcpy(s.call, "ABCDEFGHIJKL", sizeof s.call);      /* no NUL: the whole field */
    s.has_time = 1;
    s.time_utc = base;
    heard_run_feed(&s, 1, 0, 0, 0, base);
    CHECK(heard_run_find("ABCDEFGHIJKL", &got, &as_of) && as_of == base);
    CHECK(!heard_run_find("ABCDEFGHIJK", &got, &as_of));
    CHECK(!heard_run_find("ABCDEFGHIJKLM", &got, &as_of));
    CHECK(!heard_run_find("", &got, &as_of));
    memset(s.call, 0, sizeof s.call);
    strcpy(s.call, "K1ABC");
    heard_run_feed(&s, 1, 0, 0, 0, base);
    CHECK(heard_run_find("K1ABC", &got, &as_of));
    CHECK(!heard_run_find("K1AB", &got, &as_of));
    CHECK(!heard_run_find("K1ABC/P", &got, &as_of));
    clock_ok = 0;
    n = heard_run_json(out, HEARD_JSON_MAX);
    clock_ok = 1;
    CHECK(n > 0);
    out[n > 0 ? n : 0] = 0;
    CHECK(fs_strstr(out, "\"call\":\"K1ABC\"") != 0);
    CHECK_EQ(heard_run_json(out, 10), 0);
}

int main(void)
{
    fs_reset();
    fs_route = route;
    fs.checked = 1;
    make_card();
    test_off();
    test_fetch();
    test_start_again();
    test_lookup_first();
    test_pages();
    return check_done("test_heard_run");
}
#endif
