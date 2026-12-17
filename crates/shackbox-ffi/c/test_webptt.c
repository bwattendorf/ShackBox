/* Host check of the web PTT gate C interface the way the ShackBox web
 * server would call it: a key from a password, a challenge, the login,
 * PTT on with keep-alives, the heartbeat lost, a replayed command, and no
 * password at all.
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <string.h>
#include "shackbox_webptt.h"

int main(void)
{
    const uint8_t salt[16] = "0123456789abcde";
    uint8_t key[32], ch[16], resp[32], mac[16];
    const uint8_t rnd[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

    sbx_webptt_init(0, 1000, 60000, 30000);
    if (sbx_webptt_challenge(0, rnd, ch) != -1 || sbx_webptt_ptt(1)) return 1;

    if (sbx_webptt_key_from_password(salt, "correct horse", key)) return 2;
    sbx_webptt_init(key, 1000, 60000, 30000);
    if (sbx_webptt_challenge(100, rnd, ch)) return 3;
    memset(resp, 0, sizeof resp);
    if (sbx_webptt_login(110, resp) != -4) return 4;
    if (sbx_webptt_challenge(120, rnd, ch)) return 5;
    sbx_webptt_login_response(key, ch, resp);
    if (sbx_webptt_login(130, resp) || !sbx_webptt_logged_in()) return 6;

    sbx_webptt_command_mac(key, ch, 1, SBX_WEBPTT_PTT_ON, mac);
    if (sbx_webptt_command(200, 1, SBX_WEBPTT_PTT_ON, mac) || !sbx_webptt_ptt(210)) return 7;
    if (sbx_webptt_command(220, 1, SBX_WEBPTT_PTT_ON, mac) != -6) return 8;   /* replay */
    uint32_t t = 200;
    for (uint32_t k = 2; k < 8; k++) {
        t += 600;
        sbx_webptt_command_mac(key, ch, k, SBX_WEBPTT_KEEPALIVE, mac);
        if (sbx_webptt_command(t, k, SBX_WEBPTT_KEEPALIVE, mac) || !sbx_webptt_ptt(t + 500)) return 9;
    }
    if (sbx_webptt_ptt(t + 1000)) { printf("FAIL webptt: heartbeat lost but still keyed\n"); return 10; }
    mac[0] ^= 1;
    if (sbx_webptt_command(t + 1100, 50, SBX_WEBPTT_PTT_ON, mac) != -4) return 11;
    printf("PASS webptt: login, PTT held by keep-alives, dropped on a lost heartbeat; replay and forgery refused\n");
    return 0;
}
