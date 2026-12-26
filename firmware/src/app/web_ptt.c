/* The web page's PTT: see web_ptt.h */
#define LOG_TAG "webptt"
#include "lib.h"
#include "log.h"
#include "radio.h"
#include "tx_guard.h"
#include "gen_tx.h"
#include "shackbox_webptt.h"
#include "web_ptt.h"

static web_ptt_random_fn random_fn;

/* the Wi-Fi task's own */
static int configured;                  /* web_ptt_config called once */
static uint32_t config_sig;             /* ON and the password, as last configured */
static int keyed_gate;                  /* the gate has a key */
static uint8_t salt[16];
static uint8_t key[32];                 /* made from the password and the salt (not the password) */
static int need_release;                /* stopped by us: the page must let go before another */

/* shared with web_ptt_watch's task (words) */
static volatile int asked;              /* radio_tx_ask(WEB_PTT_ASK_S, TXG_SRC_WEB) made, not stopped */
static volatile uint32_t poll_at;       /* the Wi-Fi task's last poll */
static volatile int polled;             /* poll_at is set */
static volatile int watch_cut;          /* web_ptt_watch stopped it; the Wi-Fi task takes it */
static volatile uint32_t ask_seq;       /* counts the transmissions asked for */

/* web_ptt_watch's task's own */
static uint32_t watch_seq;              /* the ask_seq it last saw */
static uint32_t touches_at;             /* tx_guard_touches() when it first saw that one */

static volatile int started;            /* turned ON on the radio since the start; 0 at power-on */

int web_ptt_on_of(int saved)
{
    return saved == WEB_PTT_ON;
}

void web_ptt_start(int on)
{
    started = on == 1;
}

int web_ptt_on(int saved)
{
    return started && web_ptt_on_of(saved);
}

void web_ptt_set_random(web_ptt_random_fn fn)
{
    random_fn = fn;
}

/* what was asked here stopped; @hold: the page must let go before it may
 * key again (stopped by us, not by the page's own PTT off) */
static void stop(const char *why, int hold)
{
    if (asked) {
        radio_tx_ask(0, TXG_SRC_WEB);
        LOGI("transmit stopped: %s", why);
        if (hold)
            need_release = 1;
    }
    asked = 0;
}

/* FNV-1a of the setting and the password: a change is seen, the password
 * is not kept */
static uint32_t sig_of(int on, const char *password)
{
    uint32_t h = 2166136261u ^ (uint32_t)(on ? 0x5A : 0xA5);

    h *= 16777619u;
    for (const char *p = password; p && *p; p++) {
        h ^= (uint8_t)*p;
        h *= 16777619u;
    }
    return h;
}

int web_ptt_config(int on, const char *password)
{
    uint32_t sig = sig_of(on, password);

    if (configured && sig == config_sig)
        return keyed_gate;
    configured = 1;
    config_sig = sig;
    stop("Web PTT or the console password changed", 1);
    keyed_gate = 0;
    if (on && password && password[0] && random_fn && !random_fn(salt, sizeof salt) &&
        sbx_webptt_key_from_password(salt, password, key) == 0) {
        sbx_webptt_init(key, WEB_PTT_HEARTBEAT_MS, WEB_PTT_MAX_KEY_MS, WEB_PTT_LOCKOUT_MS);
        keyed_gate = 1;
    } else {
        sbx_webptt_init(0, WEB_PTT_HEARTBEAT_MS, WEB_PTT_MAX_KEY_MS, WEB_PTT_LOCKOUT_MS);
        memset(key, 0, sizeof key);
        if (on && password && password[0])
            LOGW("no random salt: web PTT not available");
    }
    return keyed_gate;
}

static void hex_of(const uint8_t *b, int n, char *out)
{
    static const char d[] = "0123456789abcdef";

    for (int i = 0; i < n; i++) {
        out[2 * i] = d[b[i] >> 4];
        out[2 * i + 1] = d[b[i] & 15];
    }
    out[2 * n] = 0;
}

static int nibble(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
           : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* exactly 2 @n hex digits into @b; 0, or -1 */
static int bytes_of(const char *hex, uint8_t *b, int n)
{
    if (!hex || (int)strlen(hex) != 2 * n)
        return -1;
    for (int i = 0; i < n; i++) {
        int hi = nibble(hex[2 * i]), lo = nibble(hex[2 * i + 1]);

        if (hi < 0 || lo < 0)
            return -1;
        b[i] = (uint8_t)(hi << 4 | lo);
    }
    return 0;
}

static int answer(char *out, int size, int n)
{
    return n > 0 && n < size ? n : -1;
}

int web_ptt_hello(uint32_t now_ms, char *out, int size)
{
    uint8_t rnd[16], ch[16];
    char s[33], c[33];

    if (keyed_gate && gen_tx_locked(GEN_TX_WEBPTT))    /* the bench lock: no login */
        return answer(out, size, format(out, size, "{\"on\":0,\"lk\":1}"));
    if (!keyed_gate || !random_fn || random_fn(rnd, sizeof rnd) ||
        sbx_webptt_challenge(now_ms, rnd, ch) != 0)
        return answer(out, size, format(out, size, "{\"on\":0}"));
    hex_of(salt, 16, s);
    hex_of(ch, 16, c);
    return answer(out, size, format(out, size, "{\"on\":1,\"salt\":\"%s\",\"ch\":\"%s\"}", s, c));
}

int web_ptt_login(uint32_t now_ms, const char *resp_hex, char *out, int size)
{
    uint8_t r[32];
    int e = gen_tx_locked(GEN_TX_WEBPTT) ? WEB_PTT_ERR_LOCKED : bytes_of(resp_hex, r, 32) ? -8
            : sbx_webptt_login(now_ms, r);

    if (e)
        return answer(out, size, format(out, size, "{\"ok\":0,\"err\":%d}", e));
    LOGI("a page logged in");
    return answer(out, size, format(out, size, "{\"ok\":1}"));
}

int web_ptt_cmd(uint32_t now_ms, uint32_t counter, int op, const char *mac_hex, char *out, int size)
{
    uint8_t m[16];
    int e = gen_tx_locked(GEN_TX_WEBPTT) ? WEB_PTT_ERR_LOCKED : bytes_of(mac_hex, m, 16) ? -8
            : sbx_webptt_command(now_ms, counter, op, m);

    if (e)
        return answer(out, size, format(out, size, "{\"ok\":0,\"err\":%d}", e));
    return answer(out, size, format(out, size, "{\"ok\":1,\"ptt\":%d}", sbx_webptt_ptt(now_ms) ? 1 : 0));
}

void web_ptt_poll(uint32_t now_ms)
{
    int want;

    if (watch_cut) {                    /* the other task stopped it while we were away */
        watch_cut = 0;
        asked = 0;
        need_release = 1;
    }
    want = keyed_gate && !gen_tx_locked(GEN_TX_WEBPTT) && sbx_webptt_ptt(now_ms) == 1;
    if (!want)
        need_release = 0;               /* let go: the next PTT on may key */
    if (want && !asked && !need_release) {
        ask_seq++;                      /* before asked: the watch takes its touch count anew */
        asked = 1;
        radio_tx_ask(WEB_PTT_ASK_S, TXG_SRC_WEB);       /* tx_poll asks tx_guard_may_key */
        LOGI("transmit asked (web page PTT)");
    } else if (!want && asked) {
        stop("PTT let go, or the page's heartbeat lost", 0);
    }
    poll_at = now_ms;
    polled = 1;
}

void web_ptt_drop(void)
{
    stop("the web server stopped", 1);
    if (keyed_gate && sbx_webptt_logged_in())   /* every page logged out, the key kept */
        sbx_webptt_init(key, WEB_PTT_HEARTBEAT_MS, WEB_PTT_MAX_KEY_MS, WEB_PTT_LOCKOUT_MS);
}

void web_ptt_watch(uint32_t now_ms, uint32_t touches)
{
    int stale, touched;
    uint32_t seq;

    if (!asked || watch_cut)
        return;
    seq = ask_seq;
    if (seq != watch_seq) {             /* a new one: a touch before it began does not stop it */
        watch_seq = seq;
        touches_at = touches;
    }
    stale = polled && now_ms - poll_at > WEB_PTT_STALE_MS;
    touched = touches != touches_at;    /* the radio's own PTT, a key, the screen, a dial */
    if (stale || touched) {
        watch_cut = 1;
        radio_tx_ask(0, TXG_SRC_WEB);
        LOGI("transmit stopped: %s", touched ? "the radio's own PTT or a key" : "the Wi-Fi task stopped polling");
    }
}

int web_ptt_keyed(void)
{
    return asked && !watch_cut;
}
