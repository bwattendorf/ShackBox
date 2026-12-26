/* The web page's PTT (web_ptt.c, docs/WEB_PTT.md): the glue between the
 * radio's web page (wifi/web.c), shackbox-modes' web PTT gate
 * (include/shackbox_webptt.h: challenge login, signed commands with a
 * rising counter, a heartbeat) and the transmit code. No LVGL, no
 * SimpleLink: host tested (tests/test_web_ptt.c).
 *
 * It keys ONLY by radio_tx_ask(WEB_PTT_ASK_S, TXG_SRC_WEB), so radio.c's
 * tx_poll asks tx_guard_may_key like every other source: refused while
 * SET > Function > Transmit is OFF (the default), held to the power
 * ceiling, the band plan, the SWR trip, the time-out timer, its own
 * key-down limit (tx_guard_rules[TXG_SRC_WEB]) and, being remote, the
 * automatic-transmit watchdog (no touch on the radio for a while: refused).
 * On top of those, here:
 *   - the bench lock (gen_tx.h GEN_TX_BENCH_WEBPTT, 0 until Bruce's bench
 *     check; the USB console's "gen_tx unlock webptt" for the bench):
 *     locked, hello answers {"on":0,"lk":1} (no login) and nothing is
 *     asked; locked while keyed, the transmission is stopped;
 *   - SET > Function > Web PTT (settings.web_ptt) must be ON, turned on
 *     by hand since the start (web_ptt_on): OFF by default, at every start, and OFF for every saved byte but WEB_PTT_ON (a file from
 *     before it, a reset). OFF, the gate has no key: every login refused,
 *     and a transmission it asked for is stopped;
 *   - the console password (CONSOLE_PASSWORD in WIFI.TXT) must be set: the
 *     gate's key is made from it with a random salt; without one, no key;
 *   - the gate's own answer (sbx_webptt_ptt): a logged-in page holding
 *     PTT on with keep-alives at least every heartbeat. When they stop (the
 *     page closed, the network gone), or after the gate's longest key-down,
 *     the transmission asked for is stopped (radio_tx_ask(0, TXG_SRC_WEB));
 *   - the radio's own PTT or any key, the screen or a dial touched while
 *     keyed stops it (web_ptt_watch, from tx_guard's touch count);
 *   - the Wi-Fi task must keep polling: another task (web_ptt_watch, the
 *     app's main loop) stops a transmission asked for here when the Wi-Fi
 *     task has not polled for WEB_PTT_STALE_MS.
 * The audio sent is the radio's own microphone's: nothing comes from the
 * browser. Nothing here is encrypted (plain HTTP).
 *
 * Tasks: everything but web_ptt_watch and web_ptt_keyed from the Wi-Fi
 * task only (the gate is one task's). */
#ifndef WEB_PTT_H
#define WEB_PTT_H

#include <stdint.h>

#define WEB_PTT_ON           1          /* settings.web_ptt: ON; anything else OFF */
/* Bruce (2026-12-20): unkeyed within 1 s of a lost heartbeat. The page
 * sends a keep-alive every 250 ms (wifi/web_page.html); the gate drops
 * PTT 800 ms after the last, and the Wi-Fi task (a turn about every
 * 10 ms) stops the transmission at its next turn */
#define WEB_PTT_HEARTBEAT_MS 800        /* the gate: no command that long, PTT drops */
#define WEB_PTT_MAX_KEY_MS   30000      /* the gate: the longest key-down */
#define WEB_PTT_LOCKOUT_MS   60000      /* the gate: after five wrong logins */
#define WEB_PTT_ASK_S        30         /* radio_tx_ask's seconds (radio.c: 30 at most) */
#define WEB_PTT_STALE_MS     800        /* the Wi-Fi task silent that long: stop (watched every
                                           100 ms: within 1 s) */

/* the saved byte as the setting: 1 only for WEB_PTT_ON */
int web_ptt_on_of(int saved);
/* Web PTT in force: the saved byte ON and turned ON on the radio since this
 * start. OFF at every start, whatever is saved (Bruce, 2026-12-26: Transmit
 * is remembered now, and what keys for someone who is not at the radio is
 * started by hand after each power-on, as the hotspot's LINK).
 * web_ptt_start: the menu row alone (menu_ui.c F_WEB_PTT), never the page. */
int web_ptt_on(int saved);
void web_ptt_start(int on);

/* 16 random bytes into @out: 0, or -1 when there are none to give. The
 * Wi-Fi task's (web.c: the NWP's true random number generator). */
typedef int (*web_ptt_random_fn)(uint8_t *out, int n);
void web_ptt_set_random(web_ptt_random_fn fn);

/* The Wi-Fi task, every turn: Web PTT ON or not, and the console password
 * ("" or 0: none). A change (or the first call) starts the gate again: a
 * new salt and key, every page logged out, a transmission asked for here
 * stopped. 1 while the gate has a key (ON, a password, a salt). */
int web_ptt_config(int on, const char *password);

/* The page's requests (web.c /ptt/...), each answer a short JSON text
 * into @out (@size bytes); its length, or -1 if @size is too small.
 *   hello   {"on":0} when the gate has no key; {"on":0,"lk":1} when it
 *           has one but the bench lock is shut; else
 *           {"on":1,"salt":"<32 hex>","ch":"<32 hex>"}: a new challenge
 *           (the page logged in before is logged out)
 *   login   @resp_hex the 64-hex response: {"ok":1} or {"ok":0,"err":E}
 *   cmd     @counter, @op (SBX_WEBPTT_*), @mac_hex the 32-hex MAC:
 *           {"ok":1,"ptt":P} or {"ok":0,"err":E}; P: the gate asks
 *           for transmit now
 * E: the gate's errors (shackbox_webptt.h), -8 for text that is not hex,
 * WEB_PTT_ERR_LOCKED while the bench lock is shut. */
#define WEB_PTT_ERR_LOCKED (-20)
int web_ptt_hello(uint32_t now_ms, char *out, int size);
int web_ptt_login(uint32_t now_ms, const char *resp_hex, char *out, int size);
int web_ptt_cmd(uint32_t now_ms, uint32_t counter, int op, const char *mac_hex, char *out, int size);

/* The Wi-Fi task, every turn (after the requests): asks for transmit when
 * the gate says so with Web PTT ON, stops what it asked for when not */
void web_ptt_poll(uint32_t now_ms);
/* The Wi-Fi task: the web server stopped or the module lost: every page
 * logged out, a transmission asked for here stopped */
void web_ptt_drop(void);

/* Any other task (the app's main loop), often: a transmission asked for
 * here stopped when the Wi-Fi task has not polled for WEB_PTT_STALE_MS,
 * or when @touches (tx_guard_touches(): a key, the screen, a dial, a
 * press of the radio's own PTT) has changed since it began (Bruce,
 * 2026-12-20: the radio's own PTT or any key cancels the web PTT). Either
 * way the page must let go and press again */
void web_ptt_watch(uint32_t now_ms, uint32_t touches);
/* 1 while a transmission asked for here is held (for the page and log) */
int web_ptt_keyed(void);

#endif
