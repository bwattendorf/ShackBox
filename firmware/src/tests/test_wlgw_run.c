/* wlgw_run.c, the Winlink gateway list on the radio, with fat.c and
 * sd_paths.c on a FAT16 card image in RAM and shackbox-modes' gateway
 * list reader on the PC (its host build):
 *
 * - WINLINK.TXT: the defaults without one; the key saved and read back,
 *   masked in the log (log_secret), never shown (only "set"); a bad key
 *   refused; forgotten;
 * - IMPORT: WLGW.JSN (made-up gateways) into WLGW.BIN, read in pieces;
 *   QUERY: the nearest first, distance and bearing, the band filter, the
 *   list's time; a damaged JSN leaves the old list as it was;
 * - REFRESH: the request to api.winlink.org:443 over TLS with the key in
 *   it (and nowhere in the log); a chunked answer read; a server the
 *   Wi-Fi module could not check: refused, nothing sent; no key, no
 *   clock: not tried; the API's error said; an answer cut short leaves
 *   the old list;
 * - CATALOG: an inbox message (a made-up reply) read by wl_cat into a
 *   list, its source marked 2;
 * - the automatic refresh's rule (wlgw_due); the heap back at close.
 *
 * Calls and places made up (K1ABC, N0CALL, W1XYZ; grids FN42, FN31). */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "settings.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../apps/winlink/wlgw_run.c"

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static uint8_t filebuf[256 * 1024] __attribute__((aligned(4)));

#define UTC 1797600000u                 /* 2026-12-18 13:20 UTC */
#define KEY "0123456789ABCDEF-made-up-key"

static const char *find_str(const char *h, const char *s)
{
    for (; h && *h; h++) {
        int i = 0;

        while (s[i] && h[i] == s[i])
            i++;
        if (!s[i])
            return h;
    }
    return 0;
}

/* ------------------------------------------------------------ stand-ins */

static struct settings set;
void settings_get(struct settings *s) { *s = set; }

static int secret_slot = -1;
static char secret[80];
void log_secret(int slot, const char *t)
{
    secret_slot = slot;
    format(secret, sizeof secret, "%s", t ? t : "");
}

/* the inbox (wl_run.c's wl_body_of): one made-up catalog reply */
static const char *inbox_body;
int wl_body_of(uint32_t num, void (*fn)(const char *t, int n, void *ctx), void *ctx)
{
    if (num != 3 || !inbox_body)
        return WLR_NOT_FOUND;
    for (int i = 0, n = (int)strlen(inbox_body); i < n; i += 50)
        fn(inbox_body + i, n - i < 50 ? n - i : 50, ctx);
    return WLR_OK;
}

/* the web: a scripted server */
static int net_state = TCPS_IDLE, net_verify_fails, opens;
static char net_host[64], sent[2048];
static int net_port, net_secure, sent_n;
static uint32_t net_utc;
static const char *answer;
static int answer_n, answer_at, answer_cut;

int tcp_stream_open(const char *host, uint16_t port, int secure, uint32_t utc)
{
    opens++;
    format(net_host, sizeof net_host, "%s", host);
    net_port = port;
    net_secure = secure;
    net_utc = utc;
    sent_n = 0;
    answer_at = 0;
    net_state = net_verify_fails ? TCPS_NOT_VERIFIED : TCPS_OPEN;
    return 0;
}
enum tcp_stream_state tcp_stream_state(int *err)
{
    if (err)
        *err = 0;
    return net_state;
}
int tcp_stream_write(const uint8_t *d, int n)
{
    if (net_state != TCPS_OPEN || sent_n + n > (int)sizeof sent)
        return 0;
    memcpy(sent + sent_n, d, (size_t)n);
    sent_n += n;
    return n;
}
int tcp_stream_read(uint8_t *out, int cap)
{
    int n;

    if (net_state != TCPS_OPEN || !sent_n)
        return 0;
    n = (answer_cut ? answer_cut : answer_n) - answer_at;
    if (n > 700)
        n = 700;                        /* in pieces */
    if (n > cap)
        n = cap;
    if (n <= 0) {
        net_state = TCPS_CLOSED;        /* the server closes at the end (HTTP/1.0) */
        return 0;
    }
    memcpy(out, answer + answer_at, (size_t)n);
    answer_at += n;
    return n;
}
int tcp_stream_unsent(void) { return 0; }
void tcp_stream_close(void) { net_state = TCPS_IDLE; }
const char *tcp_stream_name(enum tcp_stream_state s) { return s == TCPS_NOT_VERIFIED ? "server not verified" : "other"; }

/* ------------------------------------------------------------ the card */

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f gw.img; mkfs.vfat -C -F 16 gw.img 16384 >/dev/null") || !(fp = fopen("gw.img", "rb"))) {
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
    CHECK_EQ(sdp_start(), 0);
}

static void put_config(const char *name, const char *text)
{
    uint32_t dir;
    int n = (int)strlen(text);

    memcpy(filebuf, text, (size_t)n);
    CHECK_EQ(sdp_file_dir(SDF_WLGW, &dir), 0);
    CHECK_EQ(fat_write(dir, name, filebuf, (uint32_t)n, 0x5D92, 0), 0);
}

static int get_config(const char *name, char *out, int cap)
{
    uint32_t dir, cl, size;

    if (sdp_file_dir(SDF_WLGW, &dir) || fat_find_in(dir, name, 0, &cl, &size) || size >= (uint32_t)cap ||
        fat_load(cl, size, filebuf, sizeof filebuf))
        return -1;
    memcpy(out, filebuf, size);
    out[size] = 0;
    return (int)size;
}

static int config_has(const char *name)
{
    uint32_t dir, cl, size;

    return !sdp_file_dir(SDF_WLGW, &dir) && !fat_find_in(dir, name, 0, &cl, &size);
}

/* ------------------------------------------------------------ helpers */

static struct wlgw_status S(void)
{
    struct wlgw_status s;

    wlgw_status(&s);
    return s;
}

static int finish(void)
{
    for (int i = 0; i < 100000 && (S().job != WG_NONE || ask); i++) {
        wlgw_poll();
        host_rtos_ticks += 1;
    }
    return S().result;
}

static void open_page(void)
{
    CHECK_EQ(wlgw_open(), 0);
    CHECK_EQ(finish(), WGR_OK);
}

static void close_page(void)
{
    wlgw_close();
    wlgw_poll();
    CHECK(G == 0);
}

/* three gateways: one near FN42 (Boston-ish), one in FN31, one far */
static const char *const JSON =
    "{\"Gateways\":["
    "{\"Callsign\":\"K1ABC-10\",\"BaseCallsign\":\"K1ABC\",\"Latitude\":42.36,\"Longitude\":-71.06,"
    "\"GatewayChannels\":[{\"Frequency\":7101500,\"SupportedModes\":\"ARDOP 2000\",\"Gridsquare\":\"FN42li\","
    "\"ServiceCode\":\"PUBLIC\",\"Mode\":56},"
    "{\"Frequency\":14105000,\"SupportedModes\":\"ARDOP 500\",\"Gridsquare\":\"FN42li\",\"ServiceCode\":\"PUBLIC\",\"Mode\":51}]},"
    "{\"Callsign\":\"W1XYZ-10\",\"BaseCallsign\":\"W1XYZ\",\"Latitude\":41.3,\"Longitude\":-72.9,"
    "\"GatewayChannels\":[{\"Frequency\":7102000,\"SupportedModes\":\"Pactor 3\",\"Gridsquare\":\"FN31pi\","
    "\"ServiceCode\":\"PUBLIC\",\"Mode\":13}]},"
    "{\"Callsign\":\"N0CALL-10\",\"BaseCallsign\":\"N0CALL\",\"Latitude\":34.0,\"Longitude\":-118.2,"
    "\"GatewayChannels\":[{\"Frequency\":14108000,\"SupportedModes\":\"ARDOP 2000\",\"Gridsquare\":\"DM04\","
    "\"ServiceCode\":\"PUBLIC\",\"Mode\":56}]}"
    "],\"ResponseStatus\":{}}";

static struct wlgw_query near_boston(void)
{
    struct wlgw_query q;

    memset(&q, 0, sizeof q);
    q.lat_e7 = 423600000;
    q.lon_e7 = -710600000;
    q.now_unix = UTC;
    return q;
}

/* a list with modems that go by name, VARA's place taken by one */
static const char *const NAMED =
    "{\"Gateways\":["
    "{\"Callsign\":\"K1ABC-10\",\"Latitude\":42.36,\"Longitude\":-71.06,\"GatewayChannels\":["
    "{\"Frequency\":7101500,\"SupportedModes\":\"ARDOP 2000\",\"ServiceCode\":\"PUBLIC\"},"
    "{\"Frequency\":7103500,\"SupportedModes\":\"VARA 2300\",\"ServiceCode\":\"MERCURY\"},"
    "{\"Frequency\":7105500,\"SupportedModes\":\"VARA 2300\",\"ServiceCode\":\"PUBLIC\"},"
    "{\"Frequency\":7107500,\"SupportedModes\":\"DATA2G 500\",\"ServiceCode\":\"PUBLIC\"},"
    "{\"Frequency\":7109500,\"SupportedModes\":\"VARA 2300\",\"ServiceCode\":\"EMCOMM\"}]}"
    "],\"ResponseStatus\":{}}";

/* ------------------------------------------------------------ tests */

/* the modems the list names, and one of them alone */
__attribute__((unused)) static void modems(size_t used0)
{
    struct wlgw_query q = near_boston();
    struct sbx_wlgw g;
    char m[SBX_WLGW_MODEM];

    make_card();
    open_page();
    CHECK_EQ(wlgw_other(0, m), -1);
    put_config(WLGW_IMPORT, NAMED);
    CHECK_EQ(wlgw_ask_import(UTC), 0);
    CHECK_EQ(finish(), WGR_OK);
    q.public_only = 1;
    CHECK_EQ(wlgw_ask_query(&q), 0);
    CHECK_EQ(finish(), WGR_OK);
    CHECK_EQ(S().n, 4);                 /* not the group's own */
    CHECK_EQ(S().others, 2);
    CHECK_EQ(wlgw_other(0, m), 0);
    CHECK_STR(m, "MERCURY");
    CHECK_EQ(wlgw_other(1, m), 0);
    CHECK_STR(m, "DATA2G");
    CHECK_EQ(wlgw_other(2, m), -1);
    memcpy(q.modem, "MERCURY", 8);
    CHECK_EQ(wlgw_ask_query(&q), 0);
    CHECK_EQ(finish(), WGR_OK);
    CHECK_EQ(S().n, 1);
    CHECK_EQ(S().others, 2);            /* the other still on offer */
    CHECK_EQ(wlgw_get(0, &g), 0);
    CHECK_EQ(g.family, SBX_WLGW_OTHER);
    CHECK_STR(g.modem, "MERCURY");
    CHECK_EQ(g.dial_hz, 7102000u);
    /* VARA is VARA's own */
    q.modem[0] = 0;
    q.family_mask = 1u << SBX_WLGW_VARA_HF;
    CHECK_EQ(wlgw_ask_query(&q), 0);
    CHECK_EQ(finish(), WGR_OK);
    CHECK_EQ(S().n, 1);
    CHECK_EQ(wlgw_get(0, &g), 0);
    CHECK_STR(g.modem, "VARA");
    CHECK_EQ(g.freq_hz, 7105500u);
    close_page();
    CHECK_EQ(host_heap_used, used0);
}

static void config(size_t used0)
{
    char t[1024];

    make_card();
    open_page();
    CHECK(!S().key_set);
    CHECK_EQ(S().auto_refresh, 0);      /* OFF by default */
    CHECK_EQ(S().hours, 24);            /* once a day */
    /* saved */
    host_text_clear();
    CHECK_EQ(wlgw_ask_save(KEY, 1, 48), 0);
    CHECK_EQ(finish(), WGR_OK);
    CHECK(S().key_set);
    CHECK_EQ(S().auto_refresh, 1);
    CHECK_EQ(S().hours, 48);
    CHECK_EQ(secret_slot, LOG_SECRET_WLKEY);
    CHECK_STR(secret, KEY);
    CHECK(get_config(WINLINK_FILE, t, sizeof t) > 0);
    CHECK(find_str(t, "KEY=" KEY) != 0);
    CHECK(find_str(t, "AUTO_REFRESH=ON") != 0);
    CHECK(find_str(t, "REFRESH_HOURS=48") != 0);
    CHECK(!host_text_has(KEY));
    /* read back after a restart */
    close_page();
    secret[0] = 0;
    open_page();
    CHECK(S().key_set);
    CHECK_EQ(S().hours, 48);
    CHECK_STR(secret, KEY);             /* masked again from the start */
    /* settings changed, the key kept (0) */
    CHECK_EQ(wlgw_ask_save(0, 0, 24), 0);
    CHECK_EQ(finish(), WGR_OK);
    CHECK(S().key_set);
    CHECK_EQ(S().auto_refresh, 0);
    /* a bad key refused, the old one kept */
    CHECK_EQ(wlgw_ask_save("has space", 0, 24), 0);
    CHECK_EQ(finish(), WGR_NO_KEY);
    CHECK(S().key_set);
    CHECK(get_config(WINLINK_FILE, t, sizeof t) > 0 && find_str(t, KEY));
    close_page();
    CHECK_EQ(host_heap_used, used0);
}

__attribute__((unused)) static void import(size_t used0)
{
    struct wlgw_query q = near_boston();
    struct sbx_wlgw g;

    make_card();
    open_page();
    /* nothing yet */
    CHECK_EQ(wlgw_ask_query(&q), 0);
    CHECK_EQ(finish(), WGR_NOFILE);
    CHECK_EQ(wlgw_ask_import(UTC), 0);
    CHECK_EQ(finish(), WGR_NOFILE);
    /* the file */
    put_config(WLGW_IMPORT, JSON);
    CHECK_EQ(wlgw_ask_import(UTC), 0);
    CHECK_EQ(finish(), WGR_OK);
    CHECK_EQ(S().gateways, 3);
    CHECK(config_has(WLGW_FILE));
    CHECK(!config_has(WLGW_TMP));
    CHECK_EQ(wlgw_ask_query(&q), 0);
    CHECK_EQ(finish(), WGR_OK);
    CHECK(S().have_list);
    CHECK_EQ(S().fetched, UTC);
    CHECK_EQ(S().source, 1);
    CHECK_EQ(S().total, 4);
    CHECK_EQ(S().n, 4);
    CHECK_EQ(wlgw_get(0, &g), 0);
    CHECK_STR(g.call, "K1ABC-10");      /* nearest first */
    CHECK(g.dist_m < 2000);
    CHECK_EQ(wlgw_get(2, &g), 0);
    CHECK_STR(g.call, "W1XYZ-10");
    CHECK(g.dist_m > 100000 && g.dist_m < 250000);
    CHECK(g.bearing > 180 && g.bearing < 270);  /* south-west */
    CHECK_EQ(g.family, SBX_WLGW_PACTOR);
    CHECK_EQ(wlgw_get(3, &g), 0);
    CHECK_STR(g.call, "N0CALL-10");
    CHECK_EQ(wlgw_get(4, &g), -1);
    /* the 20 m band only */
    q.band_mask = SBX_WLGW_BAND_20M;
    CHECK_EQ(wlgw_ask_query(&q), 0);
    CHECK_EQ(finish(), WGR_OK);
    CHECK_EQ(S().n, 2);
    CHECK_EQ(wlgw_get(0, &g), 0);
    CHECK_EQ(g.freq_hz, 14105000u);
    CHECK(g.dial_hz != 0);
    /* ARDOP within 500 km */
    q.band_mask = 0;
    q.family_mask = 1u << SBX_WLGW_ARDOP;
    q.max_km = 500;
    CHECK_EQ(wlgw_ask_query(&q), 0);
    CHECK_EQ(finish(), WGR_OK);
    CHECK_EQ(S().n, 2);
    /* a damaged file: refused, the old list as it was */
    put_config(WLGW_IMPORT, "{\"Gateways\":[{\"Callsign\":\"K1ABC-10\",");
    CHECK_EQ(wlgw_ask_import(UTC + 100), 0);
    CHECK(finish() != WGR_OK);
    q = near_boston();
    CHECK_EQ(wlgw_ask_query(&q), 0);
    CHECK_EQ(finish(), WGR_OK);
    CHECK_EQ(S().fetched, UTC);
    CHECK_EQ(S().n, 4);
    /* no position */
    q.lat_e7 = 999999999;
    CHECK_EQ(wlgw_ask_query(&q), 0);
    CHECK_EQ(finish(), WGR_NO_POS);
    close_page();
    CHECK_EQ(host_heap_used, used0);
}

static char http_answer[16384];

__attribute__((unused)) static void refresh(size_t used0)
{
    struct wlgw_query q = near_boston();
    int n, len = (int)strlen(JSON), at;

    make_card();
    open_page();
    /* no key */
    opens = 0;
    CHECK_EQ(wlgw_ask_refresh(UTC), 0);
    CHECK_EQ(finish(), WGR_NO_KEY);
    CHECK_EQ(opens, 0);
    CHECK_EQ(wlgw_ask_save(KEY, 0, 24), 0);
    CHECK_EQ(finish(), WGR_OK);
    /* no clock */
    CHECK_EQ(wlgw_ask_refresh(0), 0);
    CHECK_EQ(finish(), WGR_NO_CLOCK);
    CHECK_EQ(opens, 0);
    /* a server the module could not check: nothing sent */
    net_verify_fails = 1;
    CHECK_EQ(wlgw_ask_refresh(UTC), 0);
    CHECK_EQ(finish(), WGR_NET);
    CHECK_EQ(sent_n, 0);
    CHECK(find_str(S().line, "not verified") != 0);
    CHECK_EQ(S().last_try, UTC);
    net_verify_fails = 0;
    /* a chunked answer, in pieces */
    n = format(http_answer, sizeof http_answer,
               "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nTransfer-Encoding: chunked\r\n\r\n");
    for (at = 0; at < len; at += 300) {
        int k = len - at < 300 ? len - at : 300;

        n += format(http_answer + n, (int)sizeof http_answer - n, "%x\r\n", k);
        memcpy(http_answer + n, JSON + at, (size_t)k);
        n += k;
        n += format(http_answer + n, (int)sizeof http_answer - n, "\r\n");
    }
    n += format(http_answer + n, (int)sizeof http_answer - n, "0\r\n\r\n");
    answer = http_answer;
    answer_n = n;
    host_text_clear();
    CHECK_EQ(wlgw_ask_refresh(UTC + 3600), 0);
    CHECK_EQ(finish(), WGR_OK);
    CHECK_STR(net_host, "api.winlink.org");
    CHECK_EQ(net_port, 443);
    CHECK_EQ(net_secure, 1);
    CHECK_EQ(net_utc, UTC + 3600);
    sent[sent_n < (int)sizeof sent ? sent_n : (int)sizeof sent - 1] = 0;
    CHECK(find_str(sent, "POST /gateway/status.json HTTP/1.0\r\n") == sent);
    CHECK(find_str(sent, "key=" KEY) != 0);
    CHECK(!host_text_has(KEY));
    CHECK_EQ(S().gateways, 3);
    CHECK_EQ(wlgw_ask_query(&q), 0);
    CHECK_EQ(finish(), WGR_OK);
    CHECK_EQ(S().fetched, UTC + 3600);
    CHECK_EQ(S().n, 4);
    /* cut short: the old list stays */
    answer_cut = n - 400;
    CHECK_EQ(wlgw_ask_refresh(UTC + 7200), 0);
    CHECK_EQ(finish(), WGR_HTTP);
    answer_cut = 0;
    CHECK_EQ(wlgw_ask_query(&q), 0);
    CHECK_EQ(finish(), WGR_OK);
    CHECK_EQ(S().fetched, UTC + 3600);
    /* the API says no */
    n = format(http_answer, sizeof http_answer,
               "HTTP/1.0 200 OK\r\nContent-Length: 80\r\n\r\n%s",
               "{\"ResponseStatus\":{\"ErrorCode\":\"401\",\"Message\":\"Bad access key\"}}            ");
    answer_n = n;
    CHECK_EQ(wlgw_ask_refresh(UTC + 7300), 0);
    CHECK(finish() != WGR_OK);
    CHECK_EQ(wlgw_ask_query(&q), 0);
    CHECK_EQ(finish(), WGR_OK);
    CHECK_EQ(S().fetched, UTC + 3600);
    /* not 200 */
    n = format(http_answer, sizeof http_answer, "HTTP/1.0 503 Busy\r\nContent-Length: 0\r\n\r\n");
    answer_n = n;
    CHECK_EQ(wlgw_ask_refresh(UTC + 7400), 0);
    CHECK_EQ(finish(), WGR_HTTP);
    CHECK(find_str(S().line, "503") != 0);
    close_page();
    CHECK_EQ(host_heap_used, used0);
}

__attribute__((unused)) static void catalog(size_t used0)
{
    struct wlgw_query q = near_boston();
    struct sbx_wlgw g;

    make_card();
    open_page();
    inbox_body = "Winlink public Pactor gateways\r\n"
                 "Some words we do not understand at all\r\n"
                 "K1ABC-10  FN42li  7.1015 MHz [Pactor 3] 14.105 [Pactor 2]\r\n"
                 "W1XYZ  41.30N 72.90W  7102.0 kHz\r\n"
                 "-- end --\r\n";
    CHECK_EQ(wlgw_ask_catalog(3, UTC - 86400), 0);
    CHECK_EQ(finish(), WGR_OK);
    CHECK_EQ(S().gateways, 2);
    CHECK_EQ(wlgw_ask_query(&q), 0);
    CHECK_EQ(finish(), WGR_OK);
    CHECK_EQ(S().source, 2);
    CHECK_EQ(S().fetched, UTC - 86400);
    CHECK_EQ(S().n, 3);
    CHECK_EQ(wlgw_get(0, &g), 0);
    CHECK_STR(g.call, "K1ABC-10");
    CHECK_EQ(g.family, SBX_WLGW_PACTOR);
    /* a message that is not one */
    inbox_body = "Hello, nothing here.\r\n";
    CHECK_EQ(wlgw_ask_catalog(3, UTC), 0);
    CHECK_EQ(finish(), WGR_EMPTY);
    CHECK_EQ(wlgw_ask_catalog(9, UTC), 0);
    CHECK_EQ(finish(), WGR_NOFILE);
    CHECK_EQ(wlgw_ask_query(&q), 0);
    CHECK_EQ(finish(), WGR_OK);
    CHECK_EQ(S().source, 2);            /* the list as it was */
    close_page();
    CHECK_EQ(host_heap_used, used0);
}

static void due(void)
{
    struct wlgw_status s;
    uint32_t day = 86400;

    memset(&s, 0, sizeof s);
    s.open = s.queried = s.key_set = 1;
    s.hours = 24;
    CHECK_EQ(wlgw_due(&s, UTC, 1), 0); /* OFF */
    s.auto_refresh = 1;
    CHECK_EQ(wlgw_due(&s, UTC, 1), 1); /* no list */
    CHECK_EQ(wlgw_due(&s, UTC, 0), 0); /* no Wi-Fi */
    CHECK_EQ(wlgw_due(&s, 0, 1), 0);   /* no clock */
    s.key_set = 0;
    CHECK_EQ(wlgw_due(&s, UTC, 1), 0); /* no key */
    s.key_set = 1;
    s.fetched = UTC - day + 60;
    CHECK_EQ(wlgw_due(&s, UTC, 1), 0); /* younger than a day */
    s.fetched = UTC - day;
    CHECK_EQ(wlgw_due(&s, UTC, 1), 1);
    s.last_try = UTC - 3600;
    CHECK_EQ(wlgw_due(&s, UTC, 1), 0); /* tried an hour ago: not again today */
    s.last_try = UTC - day;
    CHECK_EQ(wlgw_due(&s, UTC, 1), 1);
    s.hours = 72;
    CHECK_EQ(wlgw_due(&s, UTC, 1), 0);
    s.hours = 24;
    s.job = WG_QUERY;
    CHECK_EQ(wlgw_due(&s, UTC, 1), 0); /* busy */
    s.job = WG_NONE;
    s.queried = 0;
    CHECK_EQ(wlgw_due(&s, UTC, 1), 0); /* the card's list not looked at yet */
}

int main(void)
{
    size_t used0 = host_heap_used;

    memset(&set, 0, sizeof set);
    config(used0);
#ifdef WL_FAKE_LIB
    printf("test_wlgw_run: no PC build of shackbox-modes: the lists not read (the stand-in, sim/fake_winlink.c)\n");
#else
    import(used0);
    modems(used0);
    refresh(used0);
    catalog(used0);
#endif
    due();
    return check_done("test_wlgw_run");
}
