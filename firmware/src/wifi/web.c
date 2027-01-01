/* The web page (web.h): an HTTP/1.1 server on port 80, every reply
 * "Connection: close", the Wi-Fi task alone calling SimpleLink.
 *
 *   GET  /                    the page (web_page.html, in APP.BIN)
 *                             The pages (/, /hotspot, /bbs) are kept and
 *                             sent gzip-compressed (tools/web_gz.py,
 *                             "Content-Encoding: gzip"); a request whose
 *                             Accept-Encoding does not take gzip (every
 *                             browser's does; curl or wget without options
 *                             send none) gets 406 and a line saying so
 *   POST /login               the console password in the body; a match
 *                             sets the sbxauth session cookie (204), a
 *                             wrong one is 403. Open: 204 (nothing to log
 *                             in to). The pages then rely on the cookie
 *                             and send no p= (web-audit M1, docs/WEB_LOGIN.md)
 *   GET  /stream              the console's output as server-sent events;
 *                             the first, "hello", says "BROWSER TOKEN"
 *   GET  /screen?s=B&t=T&p=PW the tiles drawn since this browser's last
 *                             look (gui/tiles.h): for each, its column
 *                             and row (a byte each), the length of what
 *                             follows (2 bytes, little-endian), then its
 *                             TILE_W x TILE_H RGB565 pixels, row by row,
 *                             run-length coded (encode_tile). No length
 *                             for the whole: it ends with the connection.
 *                             Nothing new: held until there is, at most
 *                             WAIT_MS, then 204
 *   POST /type?s=B&t=T&p=PW   keys typed into the console
 *   POST /ui?s=B&t=T&p=PW     controls, a line each (web_set_input)
 *   GET  /panel.json          the knobs and receive functions as they are
 *   POST /panel/set?k=K&v=N   one of them set (app/panel_ctl.h); 400 not
 *                             there, 409 while transmitting
 *   GET  /panel/pages         the radio's pages by name, a line each
 *   POST /panel/open?n=N      the Nth opened on its screen, as "ui open"
 *   GET  /audio?s=B&t=T&p=PW  the receive audio as it comes: 16 kHz, pairs
 *                             of 16-bit little-endian samples, left then
 *                             right (the same twice but in WFM stereo),
 *                             from AUDIO_BACK ago (the DSP sends it while
 *                             someone listens: radio_want_audio)
 *   GET  /hotspot             the D-STAR hotspot's page (hotspot_page.html),
 *                             read only; before the hotspot has started
 *                             (web_set_hotspot), a line saying so
 *   GET  /hotspot.json?p=PW   its state (app/hotspot_json.h), from the
 *                             hotspot's own copy; 404 before it started
 *   GET  /bbs                 the BBS's page (bbs_page.html), once the BBS
 *                             page has been opened on the radio; before
 *                             that a line saying so (app/bbs.h)
 *   GET  /bbs.json?p=PW       the BBS's monitor, band lock and mail list
 *                             (app/bbs_json.h); {"started":0} before
 *   GET  /bbs/msg?n=N&p=PW    message N as JSON; 404 if there is none
 *                             The BBS's are read only: nothing on the web
 *                             sends, deletes, writes or switches it on.
 *   GET  /hamclock            the HamClock page (hamclock_page.html; its
 *                             script, GET /hamclock.js): a world map drawn
 *                             in the browser (docs/HAMCLOCK_WEB.md)
 *   GET  /hamclock/feed.json?p=PW  its feed: our place, UTC, the frequency,
 *                             the stations decoded, solar values
 *                             (app/hc_feed.h); whole JSON, never half a
 *                             station
 *   GET  /hamclock/space.json     its solar and propagation panel
 *   GET  /hamclock/hotspot.json   the hotspot's callers
 *   GET  /hamclock/heard.json     who heard our own call (heard_run.h)
 *   GET  /hamclock/station.json?c=CALL&g=GRID&p=PW  what the radio's
 *                             station page says of CALL (app/stn_text.h
 *                             stn_json; GRID the place it sent, "" none);
 *                             "whole":0 while the card is still read
 *   GET  /hamclock/world.map?p=PW  WORLD.MAP's bytes from the card
 *                             (app/hc_card.h), held until the remote task
 *                             has read it; 404 if there is none
 *   POST /hamclock/solar?k=KIND&p=PW  an SWPC file (KIND kp, f107, xray,
 *                             dsolar, dgeomag), at most HC_UP_MAX bytes:
 *                             its values kept; 204, or 400 if it does not
 *                             read
 *   POST /hamclock/reload?p=PW  the SWPC files on the card read again
 *                             The HamClock's are read only but for the
 *                             solar values: nothing there transmits.
 *   GET  /kbd                 the web keyboard's page (kbd_page.html): type
 *                             into the text field open on the radio
 *   POST /kbd/keys?p=PW       keys, a byte each (app/web_kbd.h), at most
 *                             WEB_KBD_PUT_MAX: the state as /kbd/state's;
 *                             503 if the gui task has not taken the last
 *                             ones yet (the page sends them again). What
 *                             is typed is never logged
 *   GET  /kbd/state?p=PW      the focused field's name and text (a
 *                             password's as stars) as JSON (web_kbd_json)
 *                             Nothing here transmits: a web Enter reaches
 *                             only a field whose OK sends nothing.
 *   POST /ptt/hello?p=PW      the web PTT (app/web_ptt.h, docs/WEB_PTT.md):
 *                             {"on":0}, or the salt and a new challenge
 *   POST /ptt/login?r=HEX&p=PW the challenge's response (HMAC-SHA256)
 *   POST /ptt/cmd?c=N&o=OP&m=HEX&p=PW  a signed command (keep-alive, PTT
 *                             on, off, log out) with its rising counter.
 *                             Transmit only through tx_guard, with SET >
 *                             Function > Transmit and Web PTT both ON.
 *   POST /mic?p=PW            the page's microphone (app/web_mic.h,
 *                             docs/WEB_MIC_DV.md): one signed 8 kHz audio
 *                             packet (binary body, at most WEB_MIC_POST_MAX;
 *                             longer is 413). Taken in only while a
 *                             logged-in page holds web PTT; a packet with
 *                             no session, a forged one or a replay is
 *                             refused. The answer is JSON {"n":..,"st":..}
 *                             (and "err" on a refusal). THIS NEVER KEYS:
 *                             it only fills a buffer; the air is keyed by
 *                             the web PTT alone, and until a later radio
 *                             session wires the buffer into the transmit
 *                             audio path and Bruce's bench check passes,
 *                             no browser audio is transmitted. The audio
 *                             is never logged.
 *
 * Each event stream is a browser: a console link of its own (the log kept
 * so far first, then what comes) and a screen viewer of its own. A third
 * takes the place of the oldest. Its token (the session's number) goes
 * with every other request; a stale one is answered 409 and the page
 * starts again.
 *
 * With CONSOLE_PASSWORD set, a browser logs in once: POST /login with the
 * password as the request body (never in a URL). A match sets a session
 * cookie (sbxauth: HttpOnly, random, SameSite=Strict, Max-Age 8 h) that
 * authorises its later requests; the server keeps the sessions
 * (web_sess.h) and enforces the lifetime. A wrong one is answered 403 and
 * makes the next guess wait, a wait that GROWS with each wrong guess
 * (web_throttle); no password, no cookie and no
 * session is ever written to the log. A request may instead carry the
 * password as p= in its query (a command-line tool's way; the pages never
 * do this), which still works and is checked the same way. The password
 * goes as plain text, as on port 7050.
 *
 * The NWP's own web server (TI's, port 80 too) is stopped for the
 * module's session: nothing here is persistent. */
#define LOG_TAG "web"
#include "sd_paths.h"
#include "FreeRTOS.h"
#include "task.h"
#include "heap_room.h"
#include "board.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "wifi.h"
#include "nwp.h"
#include "ring.h"
#include "tiles.h"
#include "web_server.h"
#include "web_enc.h"
#include "web_guard.h"
#include "web_sess.h"
#include "tci_server.h"
#include "radio.h"
#include "bt.h"
#include "charger.h"
#include "../app/bbs.h"
#include "../app/bbs_json.h"
#include "../app/web_ptt.h"
#include "../app/web_mic.h"
#include "../app/station_feed.h"
#include "../app/station_live.h"
#include "../app/panel_ctl.h"
#include "../app/menu_nav.h"
#include "../app/menu_ui.h"
#include "../app/web_kbd.h"
#include "scope_rx.h"
#include "../app/hc_card.h"
#include "../app/hc_feed.h"
#include "../app/heard_run.h"
#include "../app/stn_card.h"
#include "../app/stn_ui.h"
#include "../app/timeset.h"
#include "../drivers/gps.h"
#include "../app/world_feed.h"
#include "settings.h"
#include "shackbox_webptt.h"
#include <ti/drivers/net/wifi/simplelink.h>

#define CONNS      8                    /* connections at once; the NWP has 16 sockets */
#define REQ_MAX    1024                 /* a request, header and body */
#define OUT_MAX    1460                 /* one TCP segment */
#define TX_SIZE    16384                /* the console's output, per browser */
#define RX_SIZE    1024                 /* typed, per browser; both powers of 2 */
#define WAIT_MS    20000                /* a screen request with nothing new: 204 after this */
#define PING_MS    15000                /* an event stream with nothing to say: a comment */
#define IDLE_MS    10000                /* a request not complete after this: closed */
#define RETRY_MS   5000                 /* the server socket again after a failure */
#define EVENT_IN   400                  /* console bytes per event: at most 3x that escaped */
#define TILE_PIXELS (TILE_W * TILE_H)
#define TILE_CODED (4 + TILE_PIXELS * 2 + (TILE_PIXELS + 127) / 128)  /* at most */
/* receive audio kept: 1 s at 16 kHz, a power of 2. Upstream keeps 2 s
 * (for its TCI server, not ShackBox's); with its right channel's ring
 * beside it (WFM stereo) that was 64 KB more, and the free RAM fell under
 * its 32 KB floor (build.py). Two 1 s rings take what one 2 s ring did. */
#define AUDIO_N    16384
#define AUDIO_BACK 1600                 /* a new listener starts 100 ms back */
#define HC_UP_MAX  16384                /* an SWPC file sent to the HamClock page, at most */

extern const char web_page[], web_page_end[];
extern const char hotspot_page[], hotspot_page_end[];
static const char no_password[] =
    "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>IC-705</title></head>"
    "<body>No console password is set, so this page is closed. Put a line "
    "CONSOLE_PASSWORD=... in " SDP_IN_OLD(WIFI_FILE) " on the card and restart the radio.</body></html>";
static const char hotspot_none[] =
    "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>IC-705 hotspot</title></head>"
    "<body>Hotspot not started: open MENU &gt; DV &gt; DV GW on the radio</body></html>";
extern const char bbs_page[], bbs_page_end[];
extern const char kbd_page[], kbd_page_end[];
_Static_assert(WEB_KBD_JSON_MAX <= REQ_MAX && WEB_KBD_PUT_MAX <= REQ_MAX,
               "the web keyboard's keys and answer fit a request's buffer");
extern const char station_page[], station_page_end[];
extern const char hamclock_page[], hamclock_page_end[], hamclock_js[], hamclock_js_end[];

enum conn_state {
    C_FREE,
    C_REQUEST,                          /* the request coming */
    C_REPLY,                            /* the answer going, then closed */
    C_STREAM,                           /* an event stream: open while the browser is */
    C_PARKED,                           /* a screen request: waiting for a change */
    C_AUDIO,                            /* the receive audio: open while the browser is */
    C_UPLOAD,                           /* a solar file coming (POST /hamclock/solar) */
    C_LIVE,                             /* the station page's live line: open while the page is */
};

enum body { B_NONE, B_PAGE, B_SCREEN, B_EVENTS, B_AUDIO, B_BBS,
            B_LIVE,                     /* station_live.h's frames */
            B_HC,                       /* from hc_buf (the feed's JSON) */
            B_MAP,                      /* WORLD.MAP, held (hc_map_want) */
            B_MAPWAIT };                /* parked: WORLD.MAP being read */

struct conn {
    int sd;
    enum conn_state st;
    uint32_t at;                        /* when it came; a stream: when it last said something */
    uint32_t ip;
    char req[REQ_MAX + 1];
    int req_len;
    uint8_t out[OUT_MAX];               /* going: out[out_off..out_len) */
    int out_len, out_off;
    enum body body;                     /* what comes after out */
    int gzip;                           /* its Accept-Encoding takes gzip (web_enc.h) */
    const uint8_t *src;                 /* B_PAGE */
    uint32_t src_left;
    uint32_t tiles[TILE_WORDS];         /* B_SCREEN: the tiles left to send */
    uint8_t coded[TILE_CODED];          /* the one going, coded (encode_tile) */
    int coded_len, coded_off;
    int browser;                        /* a stream's, a screen request's */
    uint32_t audio_at;                  /* B_AUDIO: the next sample, as audio_in counts */
    uint8_t up_kind;                    /* C_UPLOAD: UP_SOLAR or UP_MIC */
};

/* what a C_UPLOAD connection is receiving (its own buffer and done step) */
enum { UP_SOLAR, UP_MIC };

struct browser {
    volatile unsigned session;          /* the console's: 0 none */
    unsigned token;                     /* the page's proof: its session's number */
    int stream;                         /* its event stream (conns[]), -1 none */
    struct ring rx, tx;
    uint32_t crc[TILES];                /* each tile as last sent */
    uint32_t known[TILE_WORDS];         /* which crc[] are */
    int leds;                           /* the LEDs as last sent (leds_now); -1 not yet */
};

static uint8_t rx_bufs[WEB_BROWSERS][RX_SIZE], tx_bufs[WEB_BROWSERS][TX_SIZE];
static struct browser browsers[WEB_BROWSERS] = {
    { .stream = -1, .rx = { rx_bufs[0], RX_SIZE, 0, 0 }, .tx = { tx_bufs[0], TX_SIZE, 0, 0 } },
    { .stream = -1, .rx = { rx_bufs[1], RX_SIZE, 0, 0 }, .tx = { tx_bufs[1], TX_SIZE, 0, 0 } },
};
static unsigned sessions;               /* the last number given */

/* the Wi-Fi task's own */
static struct conn conns[CONNS];
static int conns_ready;
static int listen_sd = -1;
static int failed;
static uint32_t failed_at;
static int ti_server_stopped;
static char password[WIFI_PASS_MAX + 1];
static int (*input)(char *line);
static int (*hotspot_json)(char *out, int size);     /* 0: the hotspot not started */
static int audio_on;                    /* asked of the DSP */
/* a wrong console password makes the next password check wait, and the
 * wait GROWS with each wrong guess (web_guard, finding 2). It is checked
 * only for password checks, never for a request already carrying a live
 * session cookie, so a logged-in browser is never slowed. */
static struct web_throttle pass_throttle;

/* the BBS's answers: taken the first time one is asked once the BBS has
 * started (none before), one connection at a time sending from it */
struct bbs_web {
    struct bbs_snap snap;
    sbx_bbs_msg msg;
    char json[BBS_JSON_MAX];
};
static struct bbs_web *bbs_web;
static int bbs_web_user = -1;           /* the connection sending json[]; -1 none */
/* the HamClock page's feed or a solar file coming: taken from the heap
 * when asked, one connection at a time, given back when it closes */
static char *hc_buf;
static int hc_user = -1;                /* the connection using hc_buf; -1 none */
static uint32_t hc_up_len, hc_up_need;  /* C_UPLOAD: come so far, the whole */
static int hc_up_kind;
/* the page's microphone: one packet comes into mic_buf (C_UPLOAD, up_kind
 * UP_MIC), one connection at a time; a mic packet is larger than REQ_MAX,
 * so it streams in like a solar file. Never logged. */
static uint8_t mic_buf[WEB_MIC_POST_MAX];
static int mic_user = -1;               /* the connection filling mic_buf; -1 none */
static uint32_t mic_up_len, mic_up_need;

static const char bbs_off_page[] =
    "<!DOCTYPE html><meta charset=\"utf-8\"><title>ShackBox BBS</title>"
    "<p>BBS not started: open it on the radio (MENU &gt; PACKET &gt; BBS).</p>";

/* the receive audio: the radio task writes (web_audio_sample), the Wi-Fi
 * task reads behind it, each listener at its own place. audio[] is the
 * left channel (or mono), audio_r[] the right: a copy of the left, then
 * the DSP's right when one comes (web_audio_right). A listener reads a
 * sample a little behind the newest (AUDIO_BACK), so its right is in. */
static int16_t audio[AUDIO_N], audio_r[AUDIO_N];
static volatile uint32_t audio_in;      /* samples so far */

void web_audio_sample(int16_t s)
{
    audio[audio_in % AUDIO_N] = s;
    audio_r[audio_in % AUDIO_N] = s;
    __asm__ volatile("" ::: "memory");  /* the sample in place before the count */
    audio_in++;
}

void web_audio_right(int16_t s)
{
    if (audio_in)
        audio_r[(audio_in - 1) % AUDIO_N] = s;  /* the last left's partner */
}

uint32_t web_audio_count(void)
{
    return audio_in;
}

int16_t web_audio_at(uint32_t i)
{
    return audio[i % AUDIO_N];
}

static uint32_t now_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* ------------------------------------------------------------ the console's links */

static int link_write(int b, const void *p, int n)
{
    int k = (int)ring_put(&browsers[b].tx, p, n);

    if (k)
        nwp_wake();                     /* the Wi-Fi task sends it */
    return k;
}

static void link_wait(void)
{
    vTaskDelay(1);                      /* the Wi-Fi task sends meanwhile */
}

#define LINK(b)                                                                           \
    static unsigned session_##b(void) { return browsers[b].session; }                    \
    static int read_##b(void *p, int n) { return (int)ring_get(&browsers[b].rx, p, n); } \
    static int write_##b(const void *p, int n) { return link_write(b, p, n); }
LINK(0)
LINK(1)

const struct remote_link web_links[WEB_BROWSERS] = {
    { session_0, read_0, write_0, link_wait },
    { session_1, read_1, write_1, link_wait },
};

/* ------------------------------------------------------------ connections */

static void say_ip(const char *what, uint32_t ip, int b)
{
    LOGI("%s %lu.%lu.%lu.%lu (%d)", what, ip >> 24 & 255, ip >> 16 & 255, ip >> 8 & 255,
         ip & 255, b);
}

static void conn_close(struct conn *c)
{
    if (c->sd >= 0)
        sl_Close(c->sd);
    if (c->st == C_STREAM) {
        struct browser *w = &browsers[c->browser];

        w->session = 0;                 /* the console sees the browser gone */
        w->stream = -1;
        say_ip("browser gone:", c->ip, c->browser);
    }
    if (c->body == B_BBS && bbs_web_user == c - conns)
        bbs_web_user = -1;              /* json[] free again */
    if (hc_user == c - conns) {         /* the feed sent, or an upload gone */
        vPortFree(hc_buf);
        hc_buf = 0;
        hc_user = -1;
    }
    if (mic_user == c - conns)          /* a mic packet half-received, gone */
        mic_user = -1;
    if (c->body == B_MAP)
        hc_map_drop();
    c->sd = -1;
    c->st = C_FREE;
    c->body = B_NONE;
}

static void set_nonblocking(int sd)
{
    SlSockNonblocking_t nb = { .NonBlockingEnabled = 1 };

    sl_SetSockOpt(sd, SL_SOL_SOCKET, SL_SO_NONBLOCKING, &nb, sizeof nb);
}

static struct conn *free_conn(void)
{
    for (int i = 0; i < CONNS; i++)
        if (conns[i].st == C_FREE)
            return &conns[i];
    return 0;
}

static void accept_one(void)
{
    SlSockAddrIn_t from;
    SlSocklen_t len = sizeof from;
    struct conn *c = free_conn();
    int sd;

    if (!c)
        return;
    sd = sl_Accept(listen_sd, (SlSockAddr_t *)&from, &len);
    if (sd < 0) {
        if (sd != SL_ERROR_BSD_EAGAIN) {
            LOGW("accept: %d", sd);
            sl_Close(listen_sd);        /* a new server socket next time */
            listen_sd = -1;
        }
        return;
    }
    set_nonblocking(sd);
    c->sd = sd;
    c->st = C_REQUEST;
    c->at = now_ms();
    c->ip = __builtin_bswap32(from.sin_addr.s_addr);
    c->req_len = 0;
}

/* ------------------------------------------------------------ answers */

/* the status line and header into out; @len < 0: no length (a stream);
 * @more: further header lines, each ending "\r\n" (0: none) */
static void reply_head(struct conn *c, const char *status, const char *type, long len, const char *more)
{
    char *o = (char *)c->out;
    int n = format(o, OUT_MAX, "HTTP/1.1 %s\r\n", status);

    if (type)
        n += format(o + n, OUT_MAX - n, "Content-Type: %s\r\n", type);
    if (more)
        n += format(o + n, OUT_MAX - n, "%s", more);
    if (len >= 0)
        n += format(o + n, OUT_MAX - n, "Content-Length: %lu\r\n", (unsigned long)len);
    n += format(o + n, OUT_MAX - n, "Cache-Control: no-store\r\nConnection: close\r\n\r\n");
    c->out_len = n;
    c->out_off = 0;
    c->st = C_REPLY;
    c->body = B_NONE;
}

static void reply_start(struct conn *c, const char *status, const char *type, long len)
{
    reply_head(c, status, type, len, 0);
}

static void reply_short(struct conn *c, const char *status)
{
    reply_start(c, status, 0, 0);
}

/* an HTML page kept in APP.BIN */
static void reply_page(struct conn *c, const char *page, long len)
{
    reply_start(c, "200 OK", "text/html; charset=utf-8", len);
    c->body = B_PAGE;
    c->src = (const uint8_t *)page;
    c->src_left = (uint32_t)len;
}

static const char gzip_needed[] =
    "This page is sent gzip-compressed, and this request does not take gzip "
    "(Accept-Encoding). Every web browser does; curl needs --compressed.\n";

/* a file of @type kept gzip-compressed in APP.BIN (web_page.S,
 * bbs_page.S, hamclock_page.S), sent as it is; 406 and why to a request
 * that does not take gzip */
static void reply_gz(struct conn *c, const char *type, const char *page, long len)
{
    if (!c->gzip) {
        reply_head(c, "406 Not Acceptable", "text/plain; charset=utf-8", sizeof gzip_needed - 1,
                   "Vary: Accept-Encoding\r\n");
        page = gzip_needed;
        len = sizeof gzip_needed - 1;
    } else {
        reply_head(c, "200 OK", type, len,
                   "Content-Encoding: gzip\r\nVary: Accept-Encoding\r\n");
    }
    c->body = B_PAGE;
    c->src = (const uint8_t *)page;
    c->src_left = (uint32_t)len;
}

/* an HTML page so */
static void reply_gz_page(struct conn *c, const char *page, long len)
{
    reply_gz(c, "text/html; charset=utf-8", page, len);
}

/* ui/secret_kbd.c's; none in a program without it (tools/test_secret_kbd.py) */
int ui_private(void);
__attribute__((weak)) int ui_private(void)
{
    return 0;
}

/* Of the tiles drawn since the last look, those that look different from
 * what this browser was sent: LVGL draws again more than changed (areas
 * next to each other are joined). Returns how many are left in c->tiles. */
static int changed_tiles(struct conn *c)
{
    struct browser *w = &browsers[c->browser];
    int n = 0;

    if (ui_private())                   /* a password's keys: nothing of the screen until they are gone */
        return 0;
    if (!tiles_take(c->browser, c->tiles))
        return 0;
    for (int t = 0; t < TILES; t++) {
        const uint8_t *fb;
        uint32_t crc = 0;

        if (!(c->tiles[t / 32] & 1u << (t % 32)))
            continue;
        fb = (const uint8_t *)FB + ((t / TILE_COLS) * TILE_H * LCD_W + (t % TILE_COLS) * TILE_W) * 2;
        for (int y = 0; y < TILE_H; y++)
            crc = crc32_more(crc, fb + y * LCD_W * 2, TILE_W * 2);
        if ((w->known[t / 32] & 1u << (t % 32)) && w->crc[t] == crc) {
            c->tiles[t / 32] &= ~(1u << (t % 32));      /* as it was */
            continue;
        }
        w->crc[t] = crc;
        w->known[t / 32] |= 1u << (t % 32);
        n++;
    }
    return n;
}

static void reply_screen(struct conn *c)
{
    reply_start(c, "200 OK", "application/octet-stream", -1);   /* the close ends it */
    c->body = B_SCREEN;
    c->coded_len = c->coded_off = 0;
}

/* the next tile still to send; -1 none */
static int next_tile(struct conn *c)
{
    for (int i = 0; i < TILE_WORDS; i++)
        if (c->tiles[i])
            return i * 32 + __builtin_ctz(c->tiles[i]);
    return -1;
}

/* Tile t from the frame buffer into d, as /screen sends it: its column,
 * its row, the length of the rest (2 bytes, little-endian), then its
 * pixels (RGB565, little-endian) row by row in pieces, each after a byte:
 *   0..127    that many plus one pixels, each as it is
 *   128..255  one pixel, that many less 126 times (2..129)
 * The screen is mostly even areas: a tile is often a few dozen bytes,
 * where it was 1026. Returns the length of the whole. */
static int encode_tile(int t, uint8_t *d)
{
    uint16_t px[TILE_PIXELS];
    int col = t % TILE_COLS, row = t / TILE_COLS, n = 4, lit = -1, lits = 0;

    for (int y = 0; y < TILE_H; y++)
        memcpy(px + y * TILE_W, (const void *)(FB + (row * TILE_H + y) * LCD_W + col * TILE_W),
               TILE_W * 2);
    for (int i = 0; i < TILE_PIXELS; ) {
        int run = 1;

        while (i + run < TILE_PIXELS && px[i + run] == px[i] && run < 129)
            run++;
        if (run >= 2) {                 /* a run */
            d[n++] = (uint8_t)(128 + run - 2);
            lit = -1;
        } else {                        /* one more as it is */
            if (lit < 0 || lits == 128) {
                lit = n++;
                lits = 0;
            }
            d[lit] = (uint8_t)lits++;
        }
        d[n++] = (uint8_t)px[i];
        d[n++] = (uint8_t)(px[i] >> 8);
        i += run;
    }
    d[0] = (uint8_t)col;
    d[1] = (uint8_t)row;
    d[2] = (uint8_t)(n - 4);
    d[3] = (uint8_t)((n - 4) >> 8);
    return n;
}

/* B_SCREEN: tiles into out, each coded as it is taken from the frame
 * buffer. One drawn again meanwhile is marked again, and goes with the
 * next answer. */
static void fill_screen(struct conn *c)
{
    while (c->out_len < OUT_MAX) {
        int n;

        if (c->coded_off == c->coded_len) {
            int t = next_tile(c);

            if (t < 0)
                return;
            if (ui_private()) {         /* opened since: the rest later, the whole screen again */
                memset(c->tiles, 0, sizeof c->tiles);
                memset(browsers[c->browser].known, 0, sizeof browsers[c->browser].known);
                tiles_all(c->browser);
                return;
            }
            c->tiles[t / 32] &= ~(1u << (t % 32));
            c->coded_len = encode_tile(t, c->coded);
            c->coded_off = 0;
        }
        n = c->coded_len - c->coded_off;
        if (n > OUT_MAX - c->out_len)
            n = OUT_MAX - c->out_len;
        memcpy(c->out + c->out_len, c->coded + c->coded_off, n);
        c->out_len += n;
        c->coded_off += n;
    }
}

/* B_EVENTS: the console's output as one event, '%' and control
 * characters as %XX (the page undoes it); with nothing for a while, a
 * comment, which finds a browser gone */
/* the front panel's LEDs as they are: bit 0 RX, bit 1 TX, as written to
 * the sub-CPU (radio_sub2_send); bit 2 CHARGE (charger.c); and bit 3 the
 * page's STEREO, WFM's pilot found (radio.stereo) */
static int leds_now(void)
{
    uint8_t r2 = radio_sub2_sent;

    return (r2 == 0xFF ? 0 : r2 & 3) | (charger.charging ? 4 : 0) |
           (radio.stereo && radio.mode == RADIO_WFM ? 8 : 0);
}

static void fill_events(struct conn *c)
{
    static const char hex[] = "0123456789ABCDEF";
    struct browser *w = &browsers[c->browser];
    uint8_t in[EVENT_IN];
    uint32_t n;
    char *o = (char *)c->out;
    int k = 0, leds = leds_now();

    if (leds != w->leds) {              /* an "led" event first: "RX TX CHARGE STEREO", 0 or 1 each */
        w->leds = leds;
        c->out_len = format(o, OUT_MAX, "event: led\ndata: %d %d %d %d\n\n", leds & 1, leds >> 1 & 1,
                            leds >> 2 & 1, leds >> 3 & 1);
        c->at = now_ms();
        return;
    }
    n = ring_get(&w->tx, in, sizeof in);
    if (!n) {
        if (now_ms() - c->at > PING_MS) {
            c->at = now_ms();
            c->out_len = format(o, OUT_MAX, ": ping\n\n");
        }
        return;
    }
    memcpy(o, "data: ", 6);
    k = 6;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t ch = in[i];

        if (ch == '%' || ch < 32 || ch == 127) {
            o[k++] = '%';
            o[k++] = hex[ch >> 4];
            o[k++] = hex[ch & 15];
        } else {
            o[k++] = ch;
        }
    }
    o[k++] = '\n';
    o[k++] = '\n';
    c->out_len = k;
    c->at = now_ms();
}

/* B_AUDIO: the samples that came since, left and right, little-endian.
 * Not the newest: its right may not be in yet */
static void fill_audio(struct conn *c)
{
    uint32_t in = audio_in - 1, n = in - c->audio_at;

    if (n > AUDIO_N - AUDIO_BACK) {     /* fallen behind by most of the ring: catch up */
        c->audio_at = in - AUDIO_BACK;
        n = AUDIO_BACK;
    }
    if (n > OUT_MAX / 4)
        n = OUT_MAX / 4;
    for (uint32_t i = 0; i < n; i++) {
        int16_t v = audio[(c->audio_at + i) % AUDIO_N];
        int16_t u = audio_r[(c->audio_at + i) % AUDIO_N];

        c->out[4 * i] = (uint8_t)v;
        c->out[4 * i + 1] = (uint8_t)(v >> 8);
        c->out[4 * i + 2] = (uint8_t)u;
        c->out[4 * i + 3] = (uint8_t)(u >> 8);
    }
    c->audio_at += n;
    c->out_len = 4 * n;
}

#define LIVE_MS   100                   /* a frame at most this often */
#define LIVE_IDLE 500                   /* no new sweep: the frequency and the meter all the same */
#define LIVE_MAX  2                     /* pages at once */
_Static_assert(STATION_BINS == SCOPE_BINS && STATION_FRAME <= OUT_MAX, "a sweep a frame, a frame a segment");

/* B_LIVE: a frame, when there is something to say. c->audio_at: the sweeps
 * at the last one */
static void fill_live(struct conn *c)
{
    uint32_t t = now_ms() - c->at, sweeps = scope_sweeps;
    struct station_now n;

    if (t < LIVE_MS || (sweeps == c->audio_at && t < LIVE_IDLE))
        return;
    station_now(&n, sweeps);
    station_frame(&n, scope_line(), c->out);
    c->out_len = STATION_FRAME;
    c->audio_at = sweeps;
    c->at = now_ms();
}

/* the next of the answer into out; 0 if there is no more (for now) */
static int refill(struct conn *c)
{
    c->out_len = c->out_off = 0;
    switch (c->body) {
    case B_PAGE:
    case B_BBS:
    case B_HC:
    case B_MAP: {
        uint32_t n = c->src_left < OUT_MAX ? c->src_left : OUT_MAX;

        memcpy(c->out, c->src, n);
        c->src += n;
        c->src_left -= n;
        c->out_len = n;
        break;
    }
    case B_SCREEN:
        fill_screen(c);
        break;
    case B_EVENTS:
        fill_events(c);
        break;
    case B_AUDIO:
        fill_audio(c);
        break;
    case B_LIVE:
        fill_live(c);
        break;
    default:
        break;
    }
    return c->out_len > 0;
}

/* ------------------------------------------------------------ requests */

/* a browser for a new event stream: a free one, or the oldest's place.
 * -1 when the NWP's TRNG fails: the page's proof must be true random, so no
 * token is issued and no browser is taken (finding 3), rather than a
 * guessable fallback; the caller answers 500. The random bytes are drawn
 * FIRST, before any state is touched, so a TRNG failure disturbs no
 * existing browser. */
static int browser_take(void)
{
    struct browser *w;
    int b = -1;
    uint8_t r[4];

    if (nwp_random(r, 4))
        return -1;
    for (int i = 0; i < WEB_BROWSERS && b < 0; i++)
        if (!browsers[i].session)
            b = i;
    if (b < 0) {
        b = 0;
        for (int i = 1; i < WEB_BROWSERS; i++)
            if (browsers[i].session < browsers[b].session)
                b = i;
    }
    for (int i = 0; i < CONNS; i++)     /* the one before: its stream, its screen requests */
        if (conns[i].st != C_FREE && conns[i].st != C_REQUEST && conns[i].browser == b &&
            (conns[i].st == C_STREAM || conns[i].st == C_PARKED || conns[i].st == C_AUDIO ||
             conns[i].body == B_SCREEN))
            conn_close(&conns[i]);
    w = &browsers[b];
    ring_empty(&w->rx);
    ring_empty(&w->tx);
    w->session = ++sessions;            /* the console sees a new client */
    /* the page's proof: not to be guessed by another site's page (a POST
     * to /type or /ui carries it); all 32 of the NWP's true random bits */
    w->token = web_token_from(r);
    memset(w->known, 0, sizeof w->known);
    w->leds = -1;
    tiles_all(b);                       /* the whole screen first */
    return b;
}

static int hex_digit(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
           : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

static const char *header(const char *h, const char *name);     /* defined below */

/* the query's @name, URL-decoded into @v; 0 if it is not there */
static int param(const char *q, const char *name, char *v, int size)
{
    int len = (int)strlen(name);

    while (q && *q) {
        if (!strncmp(q, name, len) && q[len] == '=') {
            int n = 0;

            for (q += len + 1; *q && *q != '&'; q++) {
                char ch = *q;

                if (ch == '+')
                    ch = ' ';
                else if (ch == '%' && hex_digit(q[1]) >= 0 && hex_digit(q[2]) >= 0) {
                    ch = (char)(hex_digit(q[1]) << 4 | hex_digit(q[2]));
                    q += 2;
                }
                if (n < size - 1)
                    v[n++] = ch;
            }
            v[n] = 0;
            return 1;
        }
        q = strchr(q, '&');
        if (q)
            q++;
    }
    return 0;
}

/* the request carries a live login cookie (POST /login made it: the usual
 * way, the password never in a URL), or its p= is the console password (a
 * command-line tool's way: the pages never send it). None set: closed,
 * nothing but the no-password page (web_guard_open). A live cookie is
 * checked FIRST, so a logged-in browser is never caught by the throttle. A
 * wrong p=: the next password check waits, a wait that grows with each
 * wrong guess (web_throttle). A request simply without the cookie (a probe,
 * a login about to come) is not a wrong guess and does not slow the next. */
static int authorised(const char *q, const char *cookie)
{
    char pass[WIFI_PASS_MAX + 1];
    uint32_t now = now_ms();

    if (!web_guard_open(password))
        return 0;
    if (!password[0])
        return 1;
    if (web_sess_ok(cookie, now))       /* already logged in: never throttled */
        return 1;
    if (!web_throttle_allow(&pass_throttle, now))
        return 0;
    if (param(q, "p", pass, sizeof pass)) {
        if (web_guard_secret_eq(pass, password)) {
            web_throttle_ok(&pass_throttle);
            return 1;
        }
        web_throttle_fail(&pass_throttle, now);
        LOGW("a wrong web password");
    }
    return 0;
}

/* POST /login: the body is the console password (trailing CR/LF ignored).
 * On a match a session cookie (sbxauth) is set and the browser authorises
 * its later requests by it, so the password never travels in a URL, the
 * log or the page source. Wrong: 403 and the slow-down; open: nothing to
 * log in to. The password is never logged. */
static void serve_login(struct conn *c, char *body, int body_len)
{
    char tok[WEB_SESS_TOK_HEX + 1], more[128];
    uint32_t now = now_ms();
    uint8_t rnd[16];
    int n = body_len;

    if (!web_guard_open(password)) {    /* no password set: closed, nothing to log in to */
        reply_short(c, "403 Forbidden");
        return;
    }
    if (!web_throttle_allow(&pass_throttle, now)) {
        reply_short(c, "429 Too Many Requests");
        return;
    }
    while (n > 0 && (body[n - 1] == '\r' || body[n - 1] == '\n'))
        n--;
    body[n] = 0;
    if (!web_guard_secret_eq(body, password)) {
        web_throttle_fail(&pass_throttle, now);
        LOGW("a wrong web password");   /* never the password itself */
        reply_short(c, "403 Forbidden");
        return;
    }
    web_throttle_ok(&pass_throttle);
    if (nwp_random(rnd, sizeof rnd) || !web_sess_new(rnd, now, tok, sizeof tok)) {
        reply_short(c, "500 Internal Server Error");
        return;
    }
    format(more, sizeof more,
           "Set-Cookie: " WEB_SESS_COOKIE "=%s; Max-Age=28800; Path=/; HttpOnly; SameSite=Strict\r\n",
           tok);
    reply_head(c, "204 No Content", 0, 0, more);
}

/* the BBS's pages; 0 if @path is not one. Read only. */
static int serve_bbs(struct conn *c, const char *path, const char *q, int authorised)
{
    char v[16];
    int n = -1, ok;
    uint32_t num;

    if (!strcmp(path, "/bbs")) {
        if (bbs_started())
            reply_gz_page(c, bbs_page, bbs_page_end - bbs_page);
        else
            reply_page(c, bbs_off_page, sizeof bbs_off_page - 1);
        return 1;
    }
    if (strcmp(path, "/bbs.json") && strcmp(path, "/bbs/msg"))
        return 0;
    if (!authorised) {
        reply_short(c, "403 Forbidden");
        return 1;
    }
    if (!bbs_started()) {
        if (path[4] == '/') {
            reply_short(c, "404 Not Found");
            return 1;
        }
        n = bbs_json_off(v, sizeof v);     /* {"started":0} */
        if (n < 0) {
            reply_short(c, "500 Internal Server Error");
            return 1;
        }
        reply_start(c, "200 OK", "application/json", n);
        memcpy(c->out + c->out_len, v, (unsigned)n);
        c->out_len += n;
        return 1;
    }
    if (!bbs_web && (!heap_room(sizeof *bbs_web) || !(bbs_web = pvPortMalloc(sizeof *bbs_web)))) {
        reply_short(c, "503 Service Unavailable");
        return 1;
    }
    if (bbs_web_user >= 0) {            /* another is sending: the page asks again */
        reply_short(c, "503 Service Unavailable");
        return 1;
    }
    if (path[4] == '/') {
        num = param(q, "n", v, sizeof v) ? parse_number(v, 10, &ok) : 0;
        if (!num || num > 65535 || !ok || bbs_get((uint16_t)num, &bbs_web->msg)) {
            reply_short(c, "404 Not Found");
            return 1;
        }
        n = bbs_json_msg(&bbs_web->msg, bbs_web->json, BBS_JSON_MAX);
    } else {
        bbs_snap(&bbs_web->snap);
        n = bbs_json_snap(&bbs_web->snap, bbs_web->json, BBS_JSON_MAX);
    }
    if (n < 0) {
        reply_short(c, "500 Internal Server Error");
        return 1;
    }
    reply_start(c, "200 OK", "application/json", n);
    c->body = B_BBS;
    c->src = (const uint8_t *)bbs_web->json;
    c->src_left = (uint32_t)n;
    bbs_web_user = c - conns;
    return 1;
}

/* hc_buf for connection @c, @size bytes: 0 if another has it or there is
 * not the room */
static int hc_take(struct conn *c, uint32_t size)
{
    if (hc_user >= 0 || !heap_room(size) || !(hc_buf = pvPortMalloc(size)))
        return 0;
    hc_user = c - conns;
    return 1;
}

static void hc_give_back(void)
{
    vPortFree(hc_buf);
    hc_buf = 0;
    hc_user = -1;
}

/* WORLD.MAP for the HamClock page: sent, waited for (parked), or 404 */
static void hc_map_reply(struct conn *c)
{
    const uint8_t *data;
    uint32_t len;
    int r = hc_map_want(world_feed_now(), &data, &len);

    if (r == HC_MAP_OK) {
        reply_start(c, "200 OK", "application/octet-stream", len);
        c->body = B_MAP;
        c->src = data;
        c->src_left = len;
    } else if (r == HC_MAP_READING) {
        if (c->st != C_PARKED)
            c->at = now_ms();
        c->st = C_PARKED;               /* until the remote task has read it */
        c->body = B_MAPWAIT;
        c->out_len = c->out_off = 0;
    } else {
        reply_short(c, "404 Not Found");
    }
}

/* one station from every source (stn_card.h), for the page's own pop-up:
 * the radio's screen and what it shows are left alone */
static void hc_station_reply(struct conn *c, const char *q)
{
    struct stn_view v;
    struct stn_info i;
    struct stn_q s;
    char typed[24];
    int n;

    memset(&v, 0, sizeof v);
    memset(&s, 0, sizeof s);
    if (!param(q, "c", typed, sizeof typed) || stn_norm(typed, s.call)) {
        reply_short(c, "400 Bad Request");
        return;
    }
    (void)param(q, "g", s.grid, sizeof s.grid);
    v.whole = stn_ask(&s, STN_ASK_LOGS, &i);
    v.i = &i;
    v.now = timeset_unix(&gps, now_ms());
    v.have_own = stn_own_place(&v.own_lat_e6, &v.own_lon_e6);
    if (!hc_take(c, STN_JSON_MAX)) {
        reply_short(c, "503 Service Unavailable");      /* the page asks again */
        return;
    }
    n = stn_json(&v, hc_buf, STN_JSON_MAX);
    if (n <= 0) {
        hc_give_back();
        reply_short(c, "500 Internal Server Error");
        return;
    }
    reply_start(c, "200 OK", "application/json", n);
    c->body = B_HC;
    c->src = (const uint8_t *)hc_buf;
    c->src_left = (uint32_t)n;
}

/* the HamClock page's (docs/HAMCLOCK_WEB.md); 0 if @path is not one. The
 * page and its script for anyone, as the other pages; the rest with the
 * password when one is set. */
static int serve_hamclock(struct conn *c, const char *path, const char *q, int authorised, int post)
{
    static const struct {
        const char *name;
        int (*get)(char *out, uint32_t cap);
        uint32_t max;
    } docs[] = {
        { "feed.json", hc_feed_json, HC_JSON_MAX },
        { "space.json", hc_feed_space, HC_SPACE_MAX },
        { "hotspot.json", hc_feed_callers, HC_HOT_MAX },
        { "heard.json", heard_run_json, HEARD_JSON_MAX },
    };
    int n;

    if (!strcmp(path, "/hamclock") || !strcmp(path, "/hamclock.html")) {
        reply_gz_page(c, hamclock_page, hamclock_page_end - hamclock_page);
        return 1;
    }
    if (!strcmp(path, "/hamclock.js")) {
        reply_gz(c, "text/javascript; charset=utf-8", hamclock_js, hamclock_js_end - hamclock_js);
        return 1;
    }
    if (strncmp(path, "/hamclock/", 10))
        return 0;
    c->browser = -1;                    /* no browser's: browser_take leaves it */
    if (!authorised) {
        reply_short(c, "403 Forbidden");
        return 1;
    }
    path += 10;
    for (unsigned i = 0; !post && i < sizeof docs / sizeof docs[0]; i++) {
        if (strcmp(path, docs[i].name))
            continue;
        if (!hc_take(c, docs[i].max)) {
            reply_short(c, "503 Service Unavailable");      /* the page asks again */
            return 1;
        }
        n = docs[i].get(hc_buf, docs[i].max);
        if (n <= 0) {
            hc_give_back();
            reply_short(c, n == HC_FEED_OFF ? "503 Service Unavailable" : "500 Internal Server Error");
            return 1;
        }
        reply_start(c, "200 OK", "application/json", n);
        c->body = B_HC;
        c->src = (const uint8_t *)hc_buf;
        c->src_left = (uint32_t)n;
        return 1;
    }
    if (!post && !strcmp(path, "station.json")) {
        hc_station_reply(c, q);
        return 1;
    }
    if (!post && !strcmp(path, "world.map")) {
        hc_map_reply(c);
        return 1;
    }
    if (post && !strcmp(path, "reload")) {
        hc_solar_reload();
        reply_short(c, "204 No Content");
        return 1;
    }
    reply_short(c, "404 Not Found");
    return 1;
}

/* a solar file kept (POST /hamclock/solar), the answer made */
static void hc_upload_done(struct conn *c)
{
    int r = hc_feed_solar(hc_up_kind, (const uint8_t *)hc_buf, hc_up_len);

    hc_give_back();
    LOGI("solar file %d from %lu.%lu.%lu.%lu: %s", hc_up_kind, c->ip >> 24 & 255, c->ip >> 16 & 255,
         c->ip >> 8 & 255, c->ip & 255, r == HC_FEED_OFF ? "no room to keep it" : r ? "not read" : "read");
    reply_short(c, r == HC_FEED_OFF ? "503 Service Unavailable" : r ? "400 Bad Request" : "204 No Content");
}

/* POST /hamclock/solar?k=KIND&p=PW: its header read (the request line in
 * c->req, ended), @have bytes of its body at @body. The body may be
 * longer than a request: it comes into hc_buf (C_UPLOAD). */
static void hc_upload_begin(struct conn *c, const char *body, long have, long body_len)
{
    char *path = c->req + 5, *e, *q, v[12];
    const char *cookie = header(c->req, "Cookie");      /* before the line is cut */
    int kind;

    c->browser = -1;
    if ((e = strchr(path, ' ')))
        *e = 0;
    if ((q = strchr(path, '?')))
        *q++ = 0;
    if (strcmp(path, "/hamclock/solar")) {
        reply_short(c, "404 Not Found");
        return;
    }
    if (!authorised(q, cookie)) {
        reply_short(c, "403 Forbidden");
        return;
    }
    kind = param(q, "k", v, sizeof v) ? hc_solar_kind(v) : -1;
    if (kind < 0) {
        reply_short(c, "400 Bad Request");
        return;
    }
    if (body_len <= 0 || body_len > HC_UP_MAX) {
        reply_short(c, "413 Content Too Large");
        return;
    }
    if (!hc_take(c, (uint32_t)body_len)) {
        reply_short(c, "503 Service Unavailable");
        return;
    }
    hc_up_kind = kind;
    hc_up_need = (uint32_t)body_len;
    hc_up_len = (uint32_t)(have < body_len ? have : body_len);
    memcpy(hc_buf, body, hc_up_len);
    c->up_kind = UP_SOLAR;
    c->st = C_UPLOAD;
    c->at = now_ms();
    if (hc_up_len == hc_up_need)
        hc_upload_done(c);
}

/* more of a solar file */
static void hc_upload_in(struct conn *c)
{
    int r = sl_Recv(c->sd, hc_buf + hc_up_len, (_i16)(hc_up_need - hc_up_len), 0);

    if (r == SL_ERROR_BSD_EAGAIN)
        return;
    if (r <= 0) {
        conn_close(c);                  /* hc_buf back with it */
        return;
    }
    hc_up_len += (uint32_t)r;
    c->at = now_ms();
    if (hc_up_len >= hc_up_need)
        hc_upload_done(c);
}

/* a mic packet taken in (POST /mic): forward it to the glue (it is
 * refused unless a logged-in page holds PTT), and answer JSON with the
 * samples taken, the stream state and the level, so the page can show the
 * bar; a refusal carries "err". The answer is built where the request
 * was (c->req): it is read. The audio is never logged. */
static void mic_upload_done(struct conn *c)
{
    uint32_t now = now_ms(), peak = 0;
    int r = web_mic_push(now, mic_buf, mic_up_len);
    int n;

    mic_user = -1;                      /* mic_buf free for the next */
    web_mic_level(&peak, 0);
    if (r >= 0)
        n = format(c->req, sizeof c->req, "{\"n\":%d,\"st\":%d,\"pk\":%lu}",
                   r, web_mic_state(), (unsigned long)peak);
    else
        n = format(c->req, sizeof c->req, "{\"n\":0,\"err\":%d,\"st\":%d}", r, web_mic_state());
    if (n <= 0 || n >= (int)sizeof c->req) {
        reply_short(c, "500 Internal Server Error");
        return;
    }
    reply_start(c, "200 OK", "application/json", n);
    c->body = B_PAGE;
    c->src = (const uint8_t *)c->req;
    c->src_left = (uint32_t)n;
}

/* POST /mic?p=PW: its header read (the request line in c->req, ended),
 * @have bytes of its body at @body, @body_len the whole. A mic packet is
 * larger than a request may be, so it comes into mic_buf (C_UPLOAD). */
static void mic_upload_begin(struct conn *c, const char *body, long have, long body_len)
{
    char *path = c->req + 5, *e, *q;
    const char *cookie = header(c->req, "Cookie");      /* before the line is cut */

    c->browser = -1;
    if ((e = strchr(path, ' ')))
        *e = 0;
    if ((q = strchr(path, '?')))
        *q++ = 0;
    if (strcmp(path, "/mic")) {
        reply_short(c, "404 Not Found");
        return;
    }
    if (!authorised(q, cookie)) {
        reply_short(c, "403 Forbidden");
        return;
    }
    if (body_len <= 0 || body_len > WEB_MIC_POST_MAX) {
        reply_short(c, "413 Content Too Large");
        return;
    }
    if (mic_user >= 0) {                /* another packet is coming in */
        reply_short(c, "503 Service Unavailable");
        return;
    }
    mic_user = (int)(c - conns);
    c->up_kind = UP_MIC;
    mic_up_need = (uint32_t)body_len;
    mic_up_len = (uint32_t)(have < body_len ? have : body_len);
    memcpy(mic_buf, body, mic_up_len);
    c->st = C_UPLOAD;
    c->at = now_ms();
    if (mic_up_len == mic_up_need)
        mic_upload_done(c);
}

/* more of a mic packet */
static void mic_upload_in(struct conn *c)
{
    int r = sl_Recv(c->sd, mic_buf + mic_up_len, (_i16)(mic_up_need - mic_up_len), 0);

    if (r == SL_ERROR_BSD_EAGAIN)
        return;
    if (r <= 0) {
        conn_close(c);                  /* mic_buf free again */
        return;
    }
    mic_up_len += (uint32_t)r;
    c->at = now_ms();
    if (mic_up_len >= mic_up_need)
        mic_upload_done(c);
}

/* the web PTT's requests (app/web_ptt.h): a JSON answer each, made where
 * the request was (it is read) */
static void serve_ptt(struct conn *c, const char *what, const char *q)
{
    char v[72], m[40];
    int n = -1, ok1 = 0, ok2 = 0;
    uint32_t counter = 0, op = 0;

    if (!strcmp(what, "hello")) {
        n = web_ptt_hello(now_ms(), c->req, sizeof c->req);
    } else if (!strcmp(what, "login")) {
        n = web_ptt_login(now_ms(), param(q, "r", v, sizeof v) ? v : "", c->req, sizeof c->req);
    } else if (!strcmp(what, "cmd")) {
        if (param(q, "c", v, sizeof v))
            counter = parse_number(v, 10, &ok1);
        if (param(q, "o", v, sizeof v))
            op = parse_number(v, 10, &ok2);
        if (ok1 && ok2 && op <= 3 && param(q, "m", m, sizeof m))
            n = web_ptt_cmd(now_ms(), counter, (int)op, m, c->req, sizeof c->req);
        else
            n = web_ptt_cmd(now_ms(), 0, -1, "", c->req, sizeof c->req);     /* refused: -8 */
    } else {
        reply_short(c, "404 Not Found");
        return;
    }
    if (n <= 0) {
        reply_short(c, "500 Internal Server Error");
        return;
    }
    reply_start(c, "200 OK", "application/json", n);
    c->body = B_PAGE;
    c->src = (const uint8_t *)c->req;
    c->src_left = (uint32_t)n;
}

/* B and T name a browser whose page is still the one served. T is the
 * page token in hex: 8 hex digits carry all 32 of its random bits, which a
 * decimal t= could not round-trip (parse_number caps base 10 at 9 digits,
 * under 2^32); the hello emits it as %x and the page echoes it unchanged. */
static int browser_of(const char *q)
{
    char s[12], t[12];
    int ok1, ok2;
    uint32_t b, token;

    if (!param(q, "s", s, sizeof s) || !param(q, "t", t, sizeof t))
        return -1;
    b = parse_number(s, 10, &ok1);
    token = parse_number(t, 16, &ok2);
    if (!ok1 || !ok2 || b >= WEB_BROWSERS || !browsers[b].session || browsers[b].token != token)
        return -1;
    return (int)b;
}

/* a header's value (case ignored in the name); 0 if not there */
static const char *header(const char *h, const char *name)
{
    int len = (int)strlen(name);

    for (const char *p = h; (p = strchr(p, '\n')); ) {
        int i;

        p++;
        for (i = 0; i < len; i++) {
            char a = p[i], b = name[i];

            if (a >= 'A' && a <= 'Z')
                a += 32;
            if (b >= 'A' && b <= 'Z')
                b += 32;
            if (a != b)
                break;
        }
        if (i == len && p[len] == ':') {
            p += len + 1;
            while (*p == ' ')
                p++;
            return p;
        }
    }
    return 0;
}

/* the pages anyone may load, from any link (each its own script): every
 * other path controls the radio or reads it */
static int a_page(const char *path)
{
    static const char *const pages[] = {
        "/", "/index.html", "/kbd", "/hotspot", "/bbs", "/hamclock", "/hamclock.html", "/hamclock.js",
        "/station",
    };

    for (unsigned i = 0; i < sizeof pages / sizeof pages[0]; i++)
        if (!strcmp(path, pages[i]))
            return 1;
    return 0;
}

/* 0 (and the answer made) if the request is another site's (web_guard.h):
 * a Host that is not the radio's (DNS rebinding), or, but for a page, a
 * browser's request from another page than the radio's own */
static int guarded(struct conn *c, const char *host, const char *origin, const char *site, const char *path)
{
    if (!web_guard_host_ok(host) || (!a_page(path) && !web_guard_same_origin(host, origin, site))) {
        LOGW("a request from another site refused: %s", path);
        reply_short(c, "403 Forbidden");
        return 0;
    }
    return 1;
}

/* the station page's (docs/STATION_PAGE.md), the password given. Receiving
 * only: it tunes, and nothing it can ask keys the radio */
static void serve_station(struct conn *c, const char *path, const char *q, int post)
{
    char v[12];
    int ok = 1, live = 0, mode = -1, khz = 0;
    uint32_t hz = 0;

    c->browser = -1;                    /* no browser's: browser_take leaves it */
    if (!post && !strcmp(path, "/station/live")) {
        for (int i = 0; i < CONNS; i++)
            live += conns[i].st == C_LIVE;
        if (live >= LIVE_MAX) {
            reply_short(c, "503 Service Unavailable");
            return;
        }
        reply_start(c, "200 OK", "application/octet-stream", -1);
        c->st = C_LIVE;
        c->body = B_LIVE;
        c->at = now_ms();
        c->audio_at = scope_sweeps;
        return;
    }
    if (!post && !strcmp(path, "/station/feed.json")) {
        int n = -1;

        if (hc_take(c, STATION_JSON_MAX) && (n = station_feed_get(hc_buf, STATION_JSON_MAX)) <= 0)
            hc_give_back();
        if (n <= 0) {
            reply_short(c, "503 Service Unavailable");  /* not made yet: the page asks again */
            return;
        }
        reply_start(c, "200 OK", "application/json", n);
        c->body = B_HC;
        c->src = (const uint8_t *)hc_buf;
        c->src_left = (uint32_t)n;
        return;
    }
    if (!post || strcmp(path, "/station/tune")) {
        reply_short(c, "404 Not Found");
        return;
    }
    if (param(q, "hz", v, sizeof v)) {
        hz = parse_number(v, 10, &ok);
        ok = ok && radio_can_tune(hz);
    }
    if (ok && param(q, "m", v, sizeof v))
        ok = (mode = station_mode(v)) >= 0;
    if (ok && param(q, "khz", v, sizeof v)) {
        khz = (int)parse_number(v, 10, &ok);
        ok = ok && station_span_ok(khz) && khz <= radio_scope_max_khz();
    }
    if (!ok || (!hz && mode < 0 && !khz)) {
        reply_short(c, "400 Bad Request");
        return;
    }
    if ((hz || mode >= 0) && station_on_air()) {
        reply_short(c, "409 Conflict");
        return;
    }
    if (hz && mode >= 0)
        ok = radio_mode_ok(mode, hz);   /* both or neither */
    if (ok && hz && mode >= 0)
        radio_request(hz, mode);
    else if (ok && hz)
        ok = radio_request_hz(hz);
    else if (ok && mode >= 0)
        ok = radio_request_mode(mode, -1);
    if (ok && khz)
        radio_want_scope_khz = khz;
    reply_short(c, ok ? "204 No Content" : "400 Bad Request");
}

/* the page's own controls, the password given: see panel_ctl.h. A page is
 * opened as a touch on its tile would, nothing on it pressed */
static void serve_panel(struct conn *c, const char *path, const char *q, int post)
{
    char k[12], v[8];
    int ok = 1, n = 0;

    if (!post && !strcmp(path, "/panel.json")) {
        _Static_assert(PANEL_JSON_MAX <= REQ_MAX, "made where the request was");
        if ((n = panel_json(c->req, sizeof c->req)) <= 0) {
            reply_short(c, "500 Internal Server Error");
            return;
        }
        reply_start(c, "200 OK", "application/json", n);
        c->body = B_PAGE;
        c->src = (const uint8_t *)c->req;
        c->src_left = (uint32_t)n;
        return;
    }
    if (!post && !strcmp(path, "/panel/pages")) {
        const char *name;

        if (!hc_take(c, STATION_JSON_MAX)) {
            reply_short(c, "503 Service Unavailable");
            return;
        }
        for (int i = 0; (name = menu_nav_open_name(i)) && n < STATION_JSON_MAX - 48; i++)
            n += format(hc_buf + n, STATION_JSON_MAX - n, "%s\n", name);
        reply_start(c, "200 OK", "text/plain; charset=utf-8", n);
        c->body = B_HC;
        c->src = (const uint8_t *)hc_buf;
        c->src_left = (uint32_t)n;
        return;
    }
    if (post && !strcmp(path, "/panel/open") && param(q, "n", v, sizeof v)) {
        const char *name;
        int sub;
        enum page p = P_NONE;

        n = (int)parse_number(v, 10, &ok);
        if (ok && n >= 0 && n < 1000 && (name = menu_nav_open_name(n)))
            p = menu_nav_find(name, &sub);
        if (p != P_NONE)
            menu_ui_ask(p, sub);
        reply_short(c, p != P_NONE ? "204 No Content" : "400 Bad Request");
        return;
    }
    if (post && !strcmp(path, "/panel/set") && param(q, "k", k, sizeof k) && param(q, "v", v, sizeof v)) {
        n = (int)parse_number(v[0] == '-' ? v + 1 : v, 10, &ok);
        n = ok ? panel_set(k, v[0] == '-' ? -n : n) : PANEL_BAD;
        reply_short(c, n == PANEL_OK ? "204 No Content" : n == PANEL_ON_AIR ? "409 Conflict" : "400 Bad Request");
        return;
    }
    reply_short(c, "404 Not Found");
}

static void serve(struct conn *c, char *body, int body_len)
{
    /* the headers first: header() reads from the request line's end */
    const char *host = header(c->req, "Host"), *origin = header(c->req, "Origin"),
               *site = header(c->req, "Sec-Fetch-Site"), *cookie = header(c->req, "Cookie");
    char *path = strchr(c->req, ' '), *q, *e;
    int post = !strncmp(c->req, "POST ", 5), b;

    if (!path) {
        reply_short(c, "400 Bad Request");
        return;
    }
    path++;
    if ((e = strchr(path, ' ')))
        *e = 0;
    if ((q = strchr(path, '?')))
        *q++ = 0;
    if (!guarded(c, host, origin, site, path))
        return;
    if (!web_guard_open(password) && a_page(path)) {     /* closed: say why */
        reply_page(c, no_password, sizeof no_password - 1);
        return;
    }
    if (!strcmp(path, "/") || !strcmp(path, "/index.html")) {
        reply_gz_page(c, web_page, web_page_end - web_page);
        return;
    }
    if (!strcmp(path, "/station")) {
        reply_gz_page(c, station_page, station_page_end - station_page);
        return;
    }
    if (!strcmp(path, "/kbd")) {
        reply_gz_page(c, kbd_page, kbd_page_end - kbd_page);
        return;
    }
    if (!strcmp(path, "/hotspot")) {
        if (hotspot_json)
            reply_gz_page(c, hotspot_page, hotspot_page_end - hotspot_page);
        else
            reply_page(c, hotspot_none, sizeof hotspot_none - 1);
        return;
    }
    if (post && !strcmp(path, "/login")) {
        serve_login(c, body, body_len);
        return;
    }
    if (serve_hamclock(c, path, q, a_page(path) || authorised(q, cookie), post))
        return;
    if (serve_bbs(c, path, q, a_page(path) || authorised(q, cookie)))
        return;
    if (!authorised(q, cookie)) {
        reply_short(c, "403 Forbidden");
        return;
    }
    if (!strncmp(path, "/station/", 9)) {
        serve_station(c, path, q, post);
        return;
    }
    if (!strncmp(path, "/panel", 6)) {
        serve_panel(c, path, q, post);
        return;
    }
    if (post && !strncmp(path, "/ptt/", 5)) {
        serve_ptt(c, path + 5, q);
        return;
    }
    if (!strcmp(path, "/kbd/state") || (post && !strcmp(path, "/kbd/keys"))) {
        /* the keys (never logged: a password may be typed), then the
         * state, made where the request was: it is read */
        int n;

        if (path[5] == 'k' && body_len > WEB_KBD_PUT_MAX) {
            reply_short(c, "413 Content Too Large");
            return;
        }
        if (path[5] == 'k' && web_kbd_put((const uint8_t *)body, body_len, now_ms())) {
            reply_short(c, "503 Service Unavailable");
            return;
        }
        if ((n = web_kbd_json(c->req, sizeof c->req, now_ms())) <= 0) {
            reply_short(c, "500 Internal Server Error");
            return;
        }
        reply_start(c, "200 OK", "application/json", n);
        c->body = B_PAGE;
        c->src = (const uint8_t *)c->req;
        c->src_left = (uint32_t)n;
        return;
    }
    if (!strcmp(path, "/hotspot.json")) {
        /* built where the request was: it is read, and REQ_MAX is enough */
        int n = hotspot_json ? hotspot_json(c->req, sizeof c->req) : -1;

        if (n <= 0) {
            reply_short(c, "404 Not Found");
            return;
        }
        reply_start(c, "200 OK", "application/json", n);
        c->body = B_PAGE;
        c->src = (const uint8_t *)c->req;
        c->src_left = (uint32_t)n;
        return;
    }
    if (!strcmp(path, "/stream")) {
        b = browser_take();
        if (b < 0) {                    /* no true random: issue no token, no stream */
            reply_short(c, "500 Internal Server Error");
            return;
        }
        reply_start(c, "200 OK", "text/event-stream", -1);
        c->out_len += format((char *)c->out + c->out_len, OUT_MAX - c->out_len,
                             "retry: 2000\nevent: hello\ndata: %d %x\n\n", b, browsers[b].token);
        c->st = C_STREAM;
        c->body = B_EVENTS;
        c->browser = b;
        c->at = now_ms();
        browsers[b].stream = c - conns;
        say_ip("browser", c->ip, b);
        return;
    }
    if (!strcmp(path, "/screen") || !strcmp(path, "/audio") ||
        (post && (!strcmp(path, "/type") || !strcmp(path, "/ui")))) {
        if ((b = browser_of(q)) < 0) {
            reply_short(c, "409 Conflict");     /* the page starts again */
            return;
        }
        c->browser = b;
        if (path[1] == 'a') {
            reply_start(c, "200 OK", "application/octet-stream", -1);
            c->st = C_AUDIO;
            c->body = B_AUDIO;
            c->audio_at = audio_in - AUDIO_BACK;
            return;
        }
        if (path[1] == 's') {
            if (changed_tiles(c))
                reply_screen(c);
            else {
                c->st = C_PARKED;       /* until something is drawn */
                c->at = now_ms();
            }
            return;
        }
        if (path[1] == 't') {
            ring_put(&browsers[b].rx, body, body_len);
        } else {
            for (char *line = body; line && *line; ) {
                char *next = strchr(line, '\n');

                if (next)
                    *next++ = 0;
                if (input && *line && !input(line))
                    LOGW("not a control: %s", line);
                line = next;
            }
        }
        reply_short(c, "204 No Content");
        return;
    }
    reply_short(c, "404 Not Found");
}

/* more of a request; once whole, the answer */
static void request_in(struct conn *c)
{
    const char *cl;
    char *end;
    int r = sl_Recv(c->sd, c->req + c->req_len, REQ_MAX - c->req_len, 0);
    long body_len = 0;

    if (r == SL_ERROR_BSD_EAGAIN)
        return;
    if (r <= 0) {
        conn_close(c);
        return;
    }
    c->req_len += r;
    c->req[c->req_len] = 0;
    for (end = c->req; (end = strchr(end, '\r')); end++)
        if (!strncmp(end, "\r\n\r\n", 4))
            break;
    if (!end) {
        if (c->req_len >= REQ_MAX)
            reply_short(c, "431 Request Header Fields Too Large");
        return;
    }
    end[2] = 0;                         /* the header alone, for header() */
    if ((cl = header(c->req, "Content-Length")))
        for (; *cl >= '0' && *cl <= '9' && body_len <= HC_UP_MAX; cl++)
            body_len = body_len * 10 + (*cl - '0');     /* the line goes on: "\r\n" */
    if (!strncmp(c->req, "POST /hamclock/solar?", 21) || !strncmp(c->req, "POST /hamclock/solar ", 21)) {
        /* a solar file: longer than a request may be */
        if (!guarded(c, header(c->req, "Host"), header(c->req, "Origin"), header(c->req, "Sec-Fetch-Site"),
                     "/hamclock/solar"))
            return;
        hc_upload_begin(c, end + 4, (long)(c->req + c->req_len - (end + 4)), body_len);
        return;
    }
    if (!strncmp(c->req, "POST /mic?", 10) || !strncmp(c->req, "POST /mic ", 10)) {
        /* a mic packet: longer than a request may be (up to 200 ms of
         * audio); streamed in like a solar file */
        if (!guarded(c, header(c->req, "Host"), header(c->req, "Origin"), header(c->req, "Sec-Fetch-Site"),
                     "/mic"))
            return;
        mic_upload_begin(c, end + 4, (long)(c->req + c->req_len - (end + 4)), body_len);
        return;
    }
    if ((end + 4 - c->req) + body_len > REQ_MAX) {
        reply_short(c, "413 Content Too Large");
        return;
    }
    if (c->req + c->req_len < end + 4 + body_len) {
        end[2] = '\r';                  /* not all here yet */
        return;
    }
    end[4 + body_len] = 0;
    c->gzip = web_takes_gzip(header(c->req, "Accept-Encoding"));
    serve(c, end + 4, (int)body_len);
}

/* ------------------------------------------------------------ the Wi-Fi task's calls */

void web_set_input(int (*fn)(char *line))
{
    input = fn;
}

void web_set_hotspot(int (*json)(char *out, int size))
{
    hotspot_json = json;
}

int web_listening(void)
{
    return listen_sd >= 0;
}

/* called inside the Wi-Fi task's critical section (wifi.c): the password
 * only; the web PTT takes it in web_send(), where SimpleLink may be called */
void web_config(const char *pass)
{
    char was[WIFI_PASS_MAX + 1];

    format(was, sizeof was, "%s", password);
    format(password, sizeof password, "%s", pass ? pass : "");
    if (!web_guard_secret_eq(was, password))
        web_sess_reset();               /* no login outlives the password it was made under */
}

void web_open(void)
{
    SlSockAddrIn_t a;
    int sd, r;

    if (!conns_ready) {
        for (int i = 0; i < CONNS; i++)
            conns[i].sd = -1;
        conns_ready = 1;
    }
    if (listen_sd >= 0 || (failed && now_ms() - failed_at < RETRY_MS))
        return;
    if (!ti_server_stopped) {
        /* TI's own server has port 80: stopped until the module's next start */
        r = sl_NetAppStop(SL_NETAPP_HTTP_SERVER_ID);
        if (r < 0)
            LOGI("TI's web server: %d", r);
        ti_server_stopped = 1;
    }
    sd = sl_Socket(SL_AF_INET, SL_SOCK_STREAM, SL_IPPROTO_TCP);
    if (sd < 0) {
        r = sd;
        goto fail;
    }
    memset(&a, 0, sizeof a);
    a.sin_family = SL_AF_INET;
    a.sin_port = __builtin_bswap16(WEB_PORT);       /* network order */
    a.sin_addr.s_addr = SL_INADDR_ANY;
    if ((r = sl_Bind(sd, (SlSockAddr_t *)&a, sizeof a)) < 0 || (r = sl_Listen(sd, 4)) < 0) {
        sl_Close(sd);
        goto fail;
    }
    set_nonblocking(sd);
    listen_sd = sd;
    failed = 0;
    web_mic_init();                     /* the page's mic buffer starts empty */
    LOGI("listening on port %d", WEB_PORT);
    return;
fail:
    if (!failed)
        LOGW("no web server (%d); again in %d s", r, RETRY_MS / 1000);
    failed = 1;
    failed_at = now_ms();
}

int web_send(void)
{
    struct settings s;
    /* the TCI server's clients taking the audio count too: one owner of
     * radio_want_audio, or each would stop it under the other */
    int left = 0, listeners = tci_server_listeners();

    /* the web PTT's gate keyed from SET > Function > Web PTT and the console
     * password (a new salt from the NWP's TRNG when either changed) */
    settings_get(&s);
    web_ptt_set_random(nwp_random);
    web_ptt_config(web_ptt_on(s.web_ptt), password);

    for (int i = 0; i < CONNS; i++) {
        struct conn *c = &conns[i];

        if ((c->st == C_REQUEST || c->st == C_UPLOAD) && now_ms() - c->at > IDLE_MS) {
            conn_close(c);
            continue;
        }
        if (c->st == C_PARKED && c->body == B_MAPWAIT) {     /* WORLD.MAP being read */
            if (now_ms() - c->at > WAIT_MS)
                reply_short(c, "503 Service Unavailable");
            else
                hc_map_reply(c);
            if (c->st == C_PARKED)
                continue;
        } else if (c->st == C_PARKED) {
            if (changed_tiles(c))
                reply_screen(c);
            else if (now_ms() - c->at > WAIT_MS)
                reply_short(c, "204 No Content");   /* the page asks again */
            else
                continue;
        }
        listeners += c->st == C_AUDIO;
        if (c->st != C_REPLY && c->st != C_STREAM && c->st != C_AUDIO && c->st != C_LIVE)
            continue;
        for (int k = 0; ; k++) {
            int r;

            if (c->out_off == c->out_len && !refill(c)) {
                if (c->st == C_REPLY)
                    conn_close(c);      /* all of it went */
                break;
            }
            if (k == 16) {
                left = 1;               /* more: again soon, the others meanwhile */
                break;
            }
            r = sl_Send(c->sd, c->out + c->out_off, (_i16)(c->out_len - c->out_off), 0);
            if (r == SL_ERROR_BSD_EAGAIN || r == SL_ERROR_BSD_ENOBUFS) {
                left = 1;
                break;
            }
            if (r < 0) {
                conn_close(c);
                break;
            }
            c->out_off += r;
        }
    }
    web_ptt_poll(now_ms());             /* the web PTT: asks, or stops what it asked */
    if (!!listeners != audio_on) {      /* the DSP sends the audio while someone listens */
        audio_on = !!listeners;
        radio_audio_use(RADIO_AUDIO_WEB, audio_on);
    }
    return left;
}

void web_fds(SlFdSet_t *rd, int *nfds)
{
    if (listen_sd >= 0 && free_conn()) {
        SL_SOCKET_FD_SET(listen_sd, rd);
        if (listen_sd + 1 > *nfds)
            *nfds = listen_sd + 1;
    }
    for (int i = 0; i < CONNS; i++) {
        struct conn *c = &conns[i];

        if (c->st == C_REQUEST || c->st == C_STREAM || c->st == C_PARKED || c->st == C_AUDIO ||
            c->st == C_UPLOAD || c->st == C_LIVE) {
            SL_SOCKET_FD_SET(c->sd, rd);
            if (c->sd + 1 > *nfds)
                *nfds = c->sd + 1;
        }
    }
}

void web_reads(SlFdSet_t *rd)
{
    if (listen_sd >= 0 && (!rd || SL_SOCKET_FD_ISSET(listen_sd, rd)))
        for (int i = 0; i < 4 && listen_sd >= 0 && free_conn(); i++)
            accept_one();
    for (int i = 0; i < CONNS; i++) {
        struct conn *c = &conns[i];

        if (c->st == C_FREE || c->st == C_REPLY || (rd && !SL_SOCKET_FD_ISSET(c->sd, rd)))
            continue;
        if (c->st == C_REQUEST) {
            request_in(c);
        } else if (c->st == C_UPLOAD) {
            if (c->up_kind == UP_MIC)
                mic_upload_in(c);
            else
                hc_upload_in(c);
        } else {
            /* a stream, the audio or a waiting screen request: nothing
             * more should come; the browser closing it does */
            uint8_t junk[64];
            int r = sl_Recv(c->sd, junk, sizeof junk, 0);

            if (r == 0 || (r < 0 && r != SL_ERROR_BSD_EAGAIN))
                conn_close(c);
        }
    }
}

void web_stop(void)
{
    for (int i = 0; i < CONNS; i++)
        if (conns[i].st != C_FREE)
            conn_close(&conns[i]);
    if (listen_sd >= 0) {
        sl_Close(listen_sd);
        listen_sd = -1;
        LOGI("server closed");
    }
    failed = 0;
    if (audio_on)
        radio_audio_use(RADIO_AUDIO_WEB, audio_on = 0);
    web_ptt_drop();                     /* no page: no web PTT */
}

void web_lost(void)
{
    for (int i = 0; i < CONNS; i++) {
        conns[i].sd = -1;               /* the module stopped: its sockets with it */
        conn_close(&conns[i]);
    }
    listen_sd = -1;
    failed = 0;
    ti_server_stopped = 0;
    if (audio_on)
        radio_audio_use(RADIO_AUDIO_WEB, audio_on = 0);
    web_ptt_drop();                     /* no page: no web PTT */
}

int web_browsers(void)
{
    int n = 0;

    for (int i = 0; i < WEB_BROWSERS; i++)
        n += browsers[i].session != 0;
    return n;
}
