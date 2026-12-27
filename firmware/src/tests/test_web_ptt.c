/* The web page's PTT (app/web_ptt.c, docs/WEB_PTT.md): it asks for
 * transmit only through radio_tx_ask(.., TXG_SRC_WEB), only with SET >
 * Function > Web PTT ON, a console password, a random salt and the gate
 * saying so; it stops what it asked for when the gate's heartbeat is lost,
 * the page lets go, the setting or the password changes, the server stops,
 * or the Wi-Fi task stops polling. tx_guard then refuses TXG_SRC_WEB while
 * Transmit is OFF, holds it to the power ceiling, its key-down limit and
 * the automatic-transmit watchdog. shackbox-modes' gate itself is tested
 * there (crates/webptt, c/test_webptt.c); here a stand-in with the same
 * contract: no key, nothing; a login; PTT on/off by command; dropped after
 * the heartbeat and the longest key-down. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../drivers/tx_guard.c"
#include "../app/web_ptt.c"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

/* -- radio.c's radio_tx_ask, as tx_poll takes it: a request to key asks
 * tx_guard_may_key on 2 m FM */
static int asks, stops, last_src = -1, last_s = -1, last_why = -1, other_src;
void radio_tx_ask(int seconds, int src)
{
    last_src = src;
    last_s = seconds;
    if (src != TXG_SRC_WEB)
        other_src++;
    if (seconds > 0) {
        asks++;
        last_why = tx_guard_may_key(src, MHZ(146.52), RADIO_FM, 0);
    } else {
        stops++;
    }
}

/* -- gen_tx's bench lock (gen_tx.c gen_tx_locked): GEN_TX_BENCH_WEBPTT 0,
 * so shut unless the USB console unlocked it; most tests here run as on
 * the bench, unlocked */
static int bench_locked;
int gen_tx_locked(int kind)
{
    return kind != GEN_TX_WEBPTT || bench_locked;
}

/* -- the gate's stand-in */
static struct {
    int key, logged, ptt, inits;
    uint32_t hb, max_key, last, on_at;
    uint8_t key32[32];
} g;

void sbx_webptt_init(const uint8_t *key, uint32_t hb, uint32_t max_key, uint32_t lockout)
{
    g.key = key != 0;
    if (key)
        memcpy(g.key32, key, 32);
    g.logged = g.ptt = 0;
    g.hb = hb;
    g.max_key = max_key;
    g.inits++;
    (void)lockout;
}

int sbx_webptt_key_from_password(const uint8_t *salt, const char *pw, uint8_t *out)
{
    for (int i = 0; i < 32; i++)
        out[i] = (uint8_t)(salt[i % 16] ^ pw[i % strlen(pw)]);
    return 0;
}

int sbx_webptt_challenge(uint32_t now, const uint8_t *rnd, uint8_t *ch)
{
    if (!g.key)
        return -1;
    memcpy(ch, rnd, 16);
    g.logged = g.ptt = 0;
    return 0;
}

int sbx_webptt_login(uint32_t now, const uint8_t *resp)
{
    if (!g.key)
        return -1;
    if (resp[0] != 0xAA)
        return -4;
    g.logged = 1;
    g.last = now;
    return 0;
}

int sbx_webptt_command(uint32_t now, uint32_t counter, int op, const uint8_t *mac)
{
    if (!g.logged)
        return -5;
    if (mac[0] != 0x55)
        return -4;
    g.last = now;
    if (op == SBX_WEBPTT_PTT_ON && !g.ptt) {
        g.ptt = 1;
        g.on_at = now;
    } else if (op == SBX_WEBPTT_PTT_OFF) {
        g.ptt = 0;
    } else if (op == SBX_WEBPTT_LOGOUT) {
        g.logged = g.ptt = 0;
    }
    return 0;
}

int sbx_webptt_logged_in(void)
{
    return g.logged;
}

int sbx_webptt_ptt(uint32_t now)
{
    if (g.ptt && (now - g.last > g.hb || now - g.on_at >= g.max_key))
        g.ptt = 0;
    return g.logged && g.ptt;
}

static int rnd_calls, rnd_fail;
static int fake_random(uint8_t *out, int n)
{
    rnd_calls++;
    if (rnd_fail)
        return -1;
    for (int i = 0; i < n; i++)
        out[i] = (uint8_t)(0x10 + i + rnd_calls);
    return 0;
}

static const char good_resp[] = "aa00000000000000000000000000000000000000000000000000000000000000";
static const char good_mac[] = "55000000000000000000000000000000";

/* where @n starts in @s, 0 if nowhere */
static const char *has(const char *s, const char *n)
{
    for (; *s; s++) {
        int i = 0;

        while (n[i] && s[i] == n[i])
            i++;
        if (!n[i])
            return s;
    }
    return 0;
}

static char out[200];
static uint32_t counter;

/* a fresh start: the module's statics, the gate, tx_guard with Transmit @on */
static void fresh(int tx_on)
{
    configured = 0;
    keyed_gate = 0;
    need_release = 0;
    asked = 0;
    polled = 0;
    watch_cut = 0;
    watch_seq = ask_seq;
    memset(&g, 0, sizeof g);
    asks = stops = other_src = 0;
    last_src = last_s = last_why = -1;
    rnd_fail = 0;
    bench_locked = 0;
    web_ptt_set_random(fake_random);
    tx_guard_init();
    tx_guard_ptt(0);                    /* the PTT at rest, and a hand on the radio since the start (tx_guard.h) */
    tx_guard_operator();
    tx_guard_set_ptt_lock(0);
    if (tx_on)
        tx_guard_set_enabled(1);
}

static int cmd(uint32_t now, int op)
{
    return web_ptt_cmd(now, ++counter, op, good_mac, out, sizeof out);
}

/* logged in and PTT on at @now */
static void press(uint32_t now)
{
    CHECK(web_ptt_hello(now, out, sizeof out) > 0);
    CHECK(has(out, "\"on\":1") != 0);
    CHECK(web_ptt_login(now, good_resp, out, sizeof out) > 0);
    CHECK_STR(out, "{\"ok\":1}");
    CHECK(cmd(now, SBX_WEBPTT_PTT_ON) > 0);
    CHECK_STR(out, "{\"ok\":1,\"ptt\":1}");
}

static void setting(void)
{
    CHECK_EQ(web_ptt_on_of(WEB_PTT_ON), 1);
    for (int v = 0; v < 256; v++)
        if (v != WEB_PTT_ON)
            CHECK_EQ(web_ptt_on_of(v), 0);
    CHECK_EQ(web_ptt_on_of(-1), 0);
}

/* OFF, no password, no random salt: the gate has no key, every login
 * refused, nothing asked */
static void refused_without_everything(void)
{
    static const struct { int on; const char *pw; int rnd_fail; } t[] = {
        { 0, "secret", 0 }, { 0, "", 0 }, { 1, "", 0 }, { 1, 0, 0 }, { 1, "secret", 1 },
    };

    for (int i = 0; i < (int)(sizeof t / sizeof t[0]); i++) {
        fresh(1);
        rnd_fail = t[i].rnd_fail;
        CHECK_EQ(web_ptt_config(t[i].on, t[i].pw), 0);
        CHECK_EQ(g.key, 0);
        CHECK(web_ptt_hello(1000, out, sizeof out) > 0);
        CHECK_STR(out, "{\"on\":0}");
        web_ptt_login(1000, good_resp, out, sizeof out);
        CHECK(has(out, "\"ok\":0") != 0);
        cmd(1000, SBX_WEBPTT_PTT_ON);
        CHECK(has(out, "\"ok\":0") != 0);
        for (uint32_t ms = 1000; ms < 5000; ms += 100)
            web_ptt_poll(ms);
        CHECK_EQ(asks, 0);
        CHECK_EQ(web_ptt_keyed(), 0);
    }
}

/* ON with a password: asked once with TXG_SRC_WEB, 30 s at most, while
 * held; stopped when the page lets go and when the heartbeat is lost */
static void keys_and_stops(void)
{
    fresh(1);
    CHECK_EQ(web_ptt_config(1, "secret"), 1);
    CHECK_EQ(g.hb, WEB_PTT_HEARTBEAT_MS);
    CHECK_EQ(g.max_key, WEB_PTT_MAX_KEY_MS);
    CHECK(WEB_PTT_ASK_S <= 30 && WEB_PTT_ASK_S <= tx_guard_rules[TXG_SRC_WEB].key_s);
    CHECK(WEB_PTT_MAX_KEY_MS <= WEB_PTT_ASK_S * 1000);
    /* the same configuration every turn changes nothing */
    for (int i = 0; i < 10; i++)
        CHECK_EQ(web_ptt_config(1, "secret"), 1);
    CHECK_EQ(g.inits, 1);
    CHECK(web_ptt_hello(1000, out, sizeof out) > 0);
    CHECK(has(out, "\"salt\":\"") != 0 && strlen(out) == strlen("{\"on\":1,\"salt\":\"\",\"ch\":\"\"}") + 64);
    web_ptt_poll(1000);
    CHECK_EQ(asks, 0);                  /* logged in is not PTT */
    press(1000);
    web_ptt_poll(1010);
    CHECK_EQ(asks, 1);
    CHECK_EQ(last_src, TXG_SRC_WEB);
    CHECK_EQ(last_s, WEB_PTT_ASK_S);
    CHECK_EQ(last_why, TXG_OK);         /* Transmit ON, 2 m FM: tx_guard allows */
    CHECK_EQ(web_ptt_keyed(), 1);
    /* held with keep-alives: asked no more */
    for (uint32_t ms = 1500; ms < 20000; ms += 500) {
        cmd(ms, SBX_WEBPTT_KEEPALIVE);
        web_ptt_poll(ms);
    }
    CHECK_EQ(asks, 1);
    CHECK_EQ(stops, 0);
    /* let go */
    cmd(20000, SBX_WEBPTT_PTT_OFF);
    web_ptt_poll(20000);
    CHECK_EQ(stops, 1);
    CHECK_EQ(last_s, 0);
    CHECK_EQ(last_src, TXG_SRC_WEB);
    CHECK_EQ(web_ptt_keyed(), 0);
    /* again, then the keep-alives stop: dropped one heartbeat later */
    cmd(21000, SBX_WEBPTT_PTT_ON);
    web_ptt_poll(21000);
    CHECK_EQ(asks, 2);
    web_ptt_poll(21000 + WEB_PTT_HEARTBEAT_MS);
    CHECK_EQ(stops, 1);
    web_ptt_poll(21000 + WEB_PTT_HEARTBEAT_MS + 1);
    CHECK_EQ(stops, 2);
    CHECK_EQ(web_ptt_keyed(), 0);
    /* the longest key-down: dropped though keep-alives come */
    cmd(30000, SBX_WEBPTT_PTT_ON);
    web_ptt_poll(30000);
    CHECK_EQ(asks, 3);
    for (uint32_t ms = 30500; ms <= 30000 + WEB_PTT_MAX_KEY_MS; ms += 500) {
        cmd(ms, SBX_WEBPTT_KEEPALIVE);
        web_ptt_poll(ms);
    }
    CHECK_EQ(stops, 3);
    CHECK_EQ(asks, 3);
    CHECK_EQ(other_src, 0);             /* never another source's name */
}

/* the setting turned OFF, or the password changed, while held: stopped,
 * the gate started again without (or with a new) key */
static void config_change_stops(void)
{
    fresh(1);
    web_ptt_config(1, "secret");
    press(1000);
    web_ptt_poll(1000);
    CHECK_EQ(asks, 1);
    CHECK_EQ(web_ptt_config(0, "secret"), 0);
    CHECK_EQ(stops, 1);
    CHECK_EQ(g.key, 0);
    web_ptt_poll(1100);
    CHECK_EQ(asks, 1);
    web_ptt_hello(1200, out, sizeof out);
    CHECK_STR(out, "{\"on\":0}");

    fresh(1);
    web_ptt_config(1, "secret");
    press(1000);
    web_ptt_poll(1000);
    CHECK_EQ(web_ptt_config(1, "other"), 1);
    CHECK_EQ(stops, 1);
    CHECK_EQ(g.logged, 0);              /* logged out: a new login needed */
    web_ptt_poll(1100);
    CHECK_EQ(asks, 1);
    /* the console password removed */
    CHECK_EQ(web_ptt_config(1, ""), 0);
    web_ptt_hello(1200, out, sizeof out);
    CHECK_STR(out, "{\"on\":0}");
}

/* the server stopped (the network lost): stopped, logged out */
static void drop_stops(void)
{
    fresh(1);
    web_ptt_config(1, "secret");
    press(1000);
    web_ptt_poll(1000);
    web_ptt_drop();
    CHECK_EQ(stops, 1);
    CHECK_EQ(g.logged, 0);              /* logged out */
    web_ptt_poll(1100);
    CHECK_EQ(asks, 1);
    CHECK_EQ(web_ptt_keyed(), 0);
    /* dropped again and again (the server stays off): nothing more */
    for (int i = 0; i < 5; i++)
        web_ptt_drop();
    CHECK_EQ(stops, 1);
    /* a new login with the same key works: no new salt was needed */
    CHECK_EQ(web_ptt_config(1, "secret"), 1);
    CHECK_EQ(g.inits, 2);
    press(2000);
    web_ptt_poll(2000);
    CHECK_EQ(asks, 2);
}

/* the Wi-Fi task stuck: the other task stops it once; when the Wi-Fi task
 * comes back with the page still holding, nothing is asked until it lets
 * go and presses again */
static void watch_stops(void)
{
    fresh(1);
    web_ptt_config(1, "secret");
    web_ptt_watch(100000, 0);              /* nothing asked: nothing done */
    CHECK_EQ(stops, 0);
    press(1000);
    web_ptt_poll(1000);
    web_ptt_watch(1000 + WEB_PTT_STALE_MS, 0);
    CHECK_EQ(stops, 0);
    web_ptt_watch(1000 + WEB_PTT_STALE_MS + 1, 0);
    CHECK_EQ(stops, 1);
    CHECK_EQ(last_src, TXG_SRC_WEB);
    CHECK_EQ(web_ptt_keyed(), 0);
    web_ptt_watch(1000 + 3 * WEB_PTT_STALE_MS, 0);
    CHECK_EQ(stops, 1);                 /* once */
    /* back, the gate still holding (keep-alives): not keyed again */
    for (uint32_t ms = 3200; ms < 6000; ms += 200) {
        cmd(ms, SBX_WEBPTT_KEEPALIVE);
        web_ptt_poll(ms);
        web_ptt_watch(ms, 0);
    }
    CHECK_EQ(asks, 1);
    cmd(6000, SBX_WEBPTT_PTT_OFF);
    web_ptt_poll(6000);
    cmd(6100, SBX_WEBPTT_PTT_ON);
    web_ptt_poll(6100);
    CHECK_EQ(asks, 2);
}

/* text that is not hex, answers that do not fit */
static void bad_input(void)
{
    fresh(1);
    web_ptt_config(1, "secret");
    web_ptt_hello(1000, out, sizeof out);
    CHECK(web_ptt_login(1000, "zz", out, sizeof out) > 0);
    CHECK_STR(out, "{\"ok\":0,\"err\":-8}");
    CHECK(web_ptt_login(1000, 0, out, sizeof out) > 0);
    CHECK_STR(out, "{\"ok\":0,\"err\":-8}");
    CHECK(web_ptt_login(1000, "ab00000000000000000000000000000000000000000000000000000000000000", out, sizeof out) > 0);
    CHECK_STR(out, "{\"ok\":0,\"err\":-4}");
    web_ptt_login(1000, good_resp, out, sizeof out);
    CHECK(web_ptt_cmd(1000, 1, SBX_WEBPTT_PTT_ON, "5500", out, sizeof out) > 0);
    CHECK_STR(out, "{\"ok\":0,\"err\":-8}");
    CHECK(web_ptt_cmd(1000, 1, SBX_WEBPTT_PTT_ON, "45000000000000000000000000000000", out, sizeof out) > 0);
    CHECK_STR(out, "{\"ok\":0,\"err\":-4}");
    web_ptt_poll(1000);
    CHECK_EQ(asks, 0);
    CHECK_EQ(web_ptt_hello(1000, out, 10), -1);
    CHECK_EQ(web_ptt_login(1000, good_resp, out, 5), -1);
}

/* Bruce (2026-12-20): unkeyed within 1 s of the page's last keep-alive
 * (the page closed, the network gone), the Wi-Fi task turning every 10 ms
 * as it does (wifi.c: nwp_wait(10)) */
#define WIFI_TURN_MS 10
static void heartbeat_lost_within_1s(void)
{
    for (uint32_t last = 1000; last < 1400; last += 130) {
        uint32_t cut = 0;

        fresh(1);
        web_ptt_config(1, "secret");
        press(1000);
        for (uint32_t ms = 1000; ms <= last; ms += WIFI_TURN_MS) {
            if (ms == last)
                cmd(ms, SBX_WEBPTT_KEEPALIVE);
            web_ptt_poll(ms);
        }
        CHECK_EQ(asks, 1);
        for (uint32_t ms = last + WIFI_TURN_MS; ms <= last + 3000 && !cut; ms += WIFI_TURN_MS) {
            web_ptt_poll(ms);
            if (stops)
                cut = ms;
        }
        CHECK(cut > last);
        CHECK(cut - last <= 1000);
        CHECK_EQ(web_ptt_keyed(), 0);
    }
}

/* the Wi-Fi task stuck (no turn at all): the app's main loop, every 100 ms
 * (main.c), stops it within 1 s of the Wi-Fi task's last turn */
static void stuck_wifi_within_1s(void)
{
    uint32_t cut = 0;

    fresh(1);
    web_ptt_config(1, "secret");
    press(1000);
    web_ptt_poll(1000);
    CHECK_EQ(asks, 1);
    for (uint32_t ms = 1099; ms <= 4000 && !cut; ms += 100) {
        web_ptt_watch(ms, 0);
        if (stops)
            cut = ms;
    }
    CHECK(cut > 1000 && cut - 1000 <= 1000);
}

/* Web PTT ON and a password, but no page logged in (or a wrong login):
 * PTT on refused, nothing asked */
static void refused_without_login(void)
{
    fresh(1);
    CHECK_EQ(web_ptt_config(1, "secret"), 1);
    CHECK(web_ptt_hello(1000, out, sizeof out) > 0);
    CHECK(has(out, "\"on\":1") != 0);
    CHECK(cmd(1000, SBX_WEBPTT_PTT_ON) > 0);
    CHECK_STR(out, "{\"ok\":0,\"err\":-5}");
    CHECK(web_ptt_login(1010, "bb00000000000000000000000000000000000000000000000000000000000000", out, sizeof out) > 0);
    CHECK_STR(out, "{\"ok\":0,\"err\":-4}");
    CHECK(cmd(1020, SBX_WEBPTT_PTT_ON) > 0);
    CHECK_STR(out, "{\"ok\":0,\"err\":-5}");
    for (uint32_t ms = 1000; ms < 5000; ms += 10)
        web_ptt_poll(ms);
    CHECK_EQ(asks, 0);
    CHECK_EQ(web_ptt_keyed(), 0);
}

/* Bruce (2026-12-20): the radio's own PTT or any key on the radio cancels
 * the web PTT. tx_guard counts every touch (a key, the screen, a dial, a
 * press of the PTT); the gui task's watch (main.c, every 100 ms) stops
 * the transmission at the first touch after it began; the page must let
 * go and press again */
static void by_hand(void);
static void touch_cancels(void)
{
    uint32_t t0;

    by_hand();
    /* the count: a touch and a PTT press each add one, a PTT held does not */
    fresh(1);
    t0 = tx_guard_touches();
    tx_guard_operator();
    CHECK_EQ(tx_guard_touches(), t0 + 1);
    tx_guard_ptt(1);
    tx_guard_ptt(1);
    CHECK_EQ(tx_guard_touches(), t0 + 2);
    tx_guard_ptt(0);
    CHECK_EQ(tx_guard_touches(), t0 + 2);

    /* touches before the key-up do not stop it; one while keyed does */
    for (int how = 0; how < 2; how++) {
        fresh(1);
        web_ptt_config(1, "secret");
        tx_guard_operator();            /* the operator's hand just before */
        press(1000);
        web_ptt_poll(1000);
        CHECK_EQ(asks, 1);
        for (uint32_t ms = 1000; ms <= 1500; ms += 100) {
            cmd(ms, SBX_WEBPTT_KEEPALIVE);
            web_ptt_poll(ms);
            web_ptt_watch(ms, tx_guard_touches());
        }
        CHECK_EQ(stops, 0);
        if (how)
            tx_guard_ptt(1);            /* the radio's own PTT pressed */
        else
            tx_guard_operator();        /* any key, the screen or a dial */
        cmd(1550, SBX_WEBPTT_KEEPALIVE);
        web_ptt_poll(1550);
        web_ptt_watch(1600, tx_guard_touches());
        CHECK_EQ(stops, 1);
        CHECK_EQ(last_src, TXG_SRC_WEB);
        CHECK_EQ(last_s, 0);
        CHECK_EQ(web_ptt_keyed(), 0);
        /* the page still holding: not asked again */
        for (uint32_t ms = 1600; ms <= 3000; ms += 100) {
            cmd(ms, SBX_WEBPTT_KEEPALIVE);
            web_ptt_poll(ms);
            web_ptt_watch(ms, tx_guard_touches());
        }
        CHECK_EQ(asks, 1);
        CHECK_EQ(stops, 1);
        if (how)
            tx_guard_ptt(0);
        /* let go and press again: keyed again, and a touch long ago does
         * not stop the new one */
        cmd(3100, SBX_WEBPTT_PTT_OFF);
        web_ptt_poll(3100);
        web_ptt_watch(3100, tx_guard_touches());
        cmd(3200, SBX_WEBPTT_PTT_ON);
        web_ptt_poll(3200);
        CHECK_EQ(asks, 2);
        for (uint32_t ms = 3200; ms <= 3800; ms += 100) {
            cmd(ms, SBX_WEBPTT_KEEPALIVE);
            web_ptt_poll(ms);
            web_ptt_watch(ms, tx_guard_touches());
        }
        CHECK_EQ(stops, 1);
        CHECK_EQ(web_ptt_keyed(), 1);
    }
}

/* the bench lock (gen_tx.h GEN_TX_BENCH_WEBPTT 0): shut, the page cannot
 * log in and nothing is asked whatever it sends; shut while keyed, the
 * transmission is stopped and not asked again until unlocked and pressed
 * again */
static void bench_lock(void)
{
    CHECK_EQ(GEN_TX_BENCH_WEBPTT, 0);
    fresh(1);
    bench_locked = 1;
    CHECK_EQ(web_ptt_config(1, "secret"), 1);
    CHECK(web_ptt_hello(1000, out, sizeof out) > 0);
    CHECK_STR(out, "{\"on\":0,\"lk\":1}");
    web_ptt_login(1000, good_resp, out, sizeof out);
    CHECK_STR(out, "{\"ok\":0,\"err\":-20}");
    CHECK_EQ(g.logged, 0);
    cmd(1000, SBX_WEBPTT_PTT_ON);
    CHECK_STR(out, "{\"ok\":0,\"err\":-20}");
    for (uint32_t ms = 1000; ms < 3000; ms += 10)
        web_ptt_poll(ms);
    CHECK_EQ(asks, 0);
    /* no key at all: still {"on":0} (the lock says nothing then) */
    fresh(1);
    bench_locked = 1;
    web_ptt_config(1, "");
    web_ptt_hello(1000, out, sizeof out);
    CHECK_STR(out, "{\"on\":0}");
    /* unlocked, keyed, then locked again from the console: stopped */
    fresh(1);
    web_ptt_config(1, "secret");
    press(1000);
    web_ptt_poll(1000);
    CHECK_EQ(asks, 1);
    bench_locked = 1;
    for (uint32_t ms = 1010; ms < 1500; ms += 10) {
        cmd(ms, SBX_WEBPTT_KEEPALIVE);
        web_ptt_poll(ms);
    }
    CHECK_EQ(stops, 1);
    CHECK_EQ(asks, 1);
    CHECK_EQ(web_ptt_keyed(), 0);
}

/* tx_guard's side: Transmit OFF refuses the web PTT before anything, the
 * ceiling holds, its key-down limit cuts it, and as an automatic source the
 * no-operator watchdog refuses it */
static void guard_holds_it(void)
{
    char t[64];

    fresh(0);
    web_ptt_config(1, "secret");
    press(1000);
    web_ptt_poll(1000);
    CHECK_EQ(asks, 1);
    CHECK_EQ(last_why, TXG_TX_OFF);
    CHECK(tx_guard_note(t, sizeof t));
    CHECK_STR(t, "TX refused:\ntransmit is off (SET > Function)");
    for (uint32_t hz = MHZ(1.8); hz < MHZ(450.0); hz += MHZ(7.3))
        CHECK_EQ(tx_guard_may_key(TXG_SRC_WEB, hz, RADIO_USB, 0), TXG_TX_OFF);

    fresh(1);
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_WEB));
    CHECK_EQ(tx_guard_may_key(TXG_SRC_WEB, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_WEB, MHZ(151.0), RADIO_FM, 0), TXG_OUT_OF_BAND);
    /* the power: 100 % at power-on (Bruce, 2026-12-24), RF POWER held to
       it; the operator's 1 %, RF POWER 100 held to that */
    CHECK_EQ(tx_guard_ceiling(), 100);
    CHECK(tx_guard_power(300) <= tx_guard_ceiling());
    CHECK_EQ(tx_guard_set_max_power(1), 0);
    CHECK_EQ(tx_guard_ceiling(), 1);
    CHECK(tx_guard_power(100) <= tx_guard_ceiling());
    /* the key-down limit: cut at 31 s */
    tx_guard_operator();
    tx_guard_clock(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_WEB, MHZ(146.52), RADIO_FM, 0), TXG_OK);
    tx_guard_keyed(1);
    {
        uint32_t cut = 0;

        for (uint32_t ms = 0; ms < 40000 && !cut; ms += 10)
            if (tx_guard_elapse(10) == TXG_TIME_OUT)
                cut = ms + 10;
        CHECK_EQ(cut, tx_guard_rules[TXG_SRC_WEB].key_s * 1000u);
    }
    tx_guard_keyed(0);
    /* nobody at the radio for the watchdog's time: refused */
    fresh(1);
    tx_guard_set_auto_min(10);           /* the operator chose a limit: OFF by default */
    tx_guard_clock(10 * 60000u);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_WEB, MHZ(146.52), RADIO_FM, 0), TXG_NO_OPERATOR);
    tx_guard_operator();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_WEB, MHZ(146.52), RADIO_FM, 0), TXG_OK);
}

/* the setting left ON is not enough at a start (Bruce, 2026-12-26): OFF
 * until it is turned ON on the radio, each time; and tx_guard refuses the
 * page until a hand touched the radio since the start */
static void by_hand(void)
{
    CHECK_EQ(web_ptt_on(WEB_PTT_ON), 0);        /* power-on (.bss) */
    fresh(1);
    CHECK_EQ(web_ptt_config(web_ptt_on(WEB_PTT_ON), "secret"), 0);
    web_ptt_start(1);
    CHECK_EQ(web_ptt_on(WEB_PTT_ON), 1);
    for (int b = 0; b < 256; b++)
        CHECK_EQ(web_ptt_on(b), b == WEB_PTT_ON);
    CHECK_EQ(web_ptt_config(web_ptt_on(WEB_PTT_ON), "secret"), 1);
    web_ptt_start(0);
    CHECK_EQ(web_ptt_on(WEB_PTT_ON), 0);
    CHECK_EQ(web_ptt_config(web_ptt_on(WEB_PTT_ON), "secret"), 0);
    fresh(1);
    tx_guard_init();                    /* a start, Transmit left ON, no hand yet */
    tx_guard_set_enabled(1);
    web_ptt_config(1, "secret");
    press(1000);
    web_ptt_poll(1000);
    CHECK_EQ(asks, 1);
    CHECK_EQ(last_why, TXG_NO_OPERATOR);
}

int main(void)
{
    setting();
    refused_without_everything();
    keys_and_stops();
    config_change_stops();
    drop_stops();
    watch_stops();
    bad_input();
    heartbeat_lost_within_1s();
    stuck_wifi_within_1s();
    refused_without_login();
    bench_lock();
    touch_cancels();
    guard_holds_it();
    return check_done("test_web_ptt");
}
