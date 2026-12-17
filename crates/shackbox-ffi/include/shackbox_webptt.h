/* Web page PTT gate for ShackBox (shackbox-modes, crates/webptt and
 * crates/shackbox-ffi/src/webptt_if.rs; page side: web/webptt.js).
 *
 * Sits between the Wi-Fi page and the transmit code. The radio keeps a
 * key made from the password (sbx_webptt_key_from_password, with a random
 * salt), never the password. A page logs in by challenge and response
 * (HMAC-SHA256), then sends commands (keep-alive, PTT on, PTT off, log
 * out) each with a rising counter and a MAC, so commands cannot be
 * replayed or forged. sbx_webptt_ptt drops when no command has come for
 * the heartbeat time and after the longest key-down, and stays down until
 * a new PTT on. Five wrong logins lock logins out for a while. Nothing is
 * encrypted. THIS ONLY SAYS WHAT THE PAGE ASKS: the transmit code must
 * still check the transmit switch (OFF by default), the power cap, the
 * SWR trip and the watchdog. Tested on the PC only (with the page script
 * under node). Integers and pointers only; one task. */
#ifndef SHACKBOX_WEBPTT_H
#define SHACKBOX_WEBPTT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_WEBPTT_KEEPALIVE 0
#define SBX_WEBPTT_PTT_ON    1
#define SBX_WEBPTT_PTT_OFF   2
#define SBX_WEBPTT_LOGOUT    3

/* Errors: -1 no password, -2 locked out, -3 no challenge, -4 wrong,
 * -5 not logged in, -6 old counter, -7 bad op, -8 bad arguments. */
void sbx_webptt_init(const uint8_t *key32_or_null, uint32_t heartbeat_ms, uint32_t max_key_ms, uint32_t lockout_ms);
int  sbx_webptt_key_from_password(const uint8_t *salt16, const char *password, uint8_t *key32_out);
int  sbx_webptt_challenge(uint32_t now_ms, const uint8_t *random16, uint8_t *challenge16_out);
int  sbx_webptt_login(uint32_t now_ms, const uint8_t *response32);
int  sbx_webptt_command(uint32_t now_ms, uint32_t counter, int op, const uint8_t *mac16);
int  sbx_webptt_ptt(uint32_t now_ms);       /* 1 while the page asks for transmit */
int  sbx_webptt_logged_in(void);
/* The page side's arithmetic (for tests and tools). */
int  sbx_webptt_login_response(const uint8_t *key32, const uint8_t *challenge16, uint8_t *out32);
int  sbx_webptt_command_mac(const uint8_t *key32, const uint8_t *challenge16, uint32_t counter, int op, uint8_t *out16);

#ifdef __cplusplus
}
#endif

#endif
