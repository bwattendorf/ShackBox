/* Host check of the web microphone C interface the way the ShackBox web
 * server would call it, behind the web PTT gate: no packet flows before
 * login and PTT; packets play back in order; the gate's lost heartbeat
 * ends the over; a forged packet ends it; a replay is refused.
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <string.h>
#include "shackbox_webptt.h"
#include "shackbox_webmic.h"

static uint8_t key[32], ch[16];
static uint8_t pkt[SBX_WEBMIC_MAX_PACKET];

static int build(uint32_t seq, uint32_t index, int16_t v, uint32_t n)
{
    int16_t s[SBX_WEBMIC_MAX_SAMPLES];
    for (uint32_t i = 0; i < n; i++) s[i] = v;
    struct sbx_webmic_hdr h = { 0, seq, index };
    return sbx_webmic_build(key, ch, &h, s, n, pkt, sizeof pkt);
}

static int cmd(uint32_t t, uint32_t c, int op)
{
    uint8_t mac[16];
    sbx_webptt_command_mac(key, ch, c, op, mac);
    return sbx_webptt_command(t, c, op, mac);
}

int main(void)
{
    const uint8_t salt[16] = "0123456789abcde";
    const uint8_t rnd[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    uint8_t resp[32];
    int16_t out[2000];
    int n;

    sbx_webptt_key_from_password(salt, "correct horse", key);
    sbx_webptt_init(key, 1000, 60000, 30000);
    sbx_webmic_init(256, 100, 300, 120000);

    /* Not logged in: refused. */
    memset(ch, 0, sizeof ch);
    n = build(1, 0, 100, 400);
    if (n <= 0 || sbx_webmic_push(0, pkt, (uint32_t)n) != -4) { printf("FAIL webmic: no session\n"); return 1; }

    sbx_webptt_challenge(10, rnd, ch);
    sbx_webptt_login_response(key, ch, resp);
    if (sbx_webptt_login(20, resp)) return 2;

    /* Logged in, PTT off: refused. */
    n = build(2, 0, 100, 400);
    if (sbx_webmic_push(30, pkt, (uint32_t)n) != -10) { printf("FAIL webmic: PTT off\n"); return 3; }

    if (cmd(40, 1, SBX_WEBPTT_PTT_ON)) return 4;
    n = build(3, 0, 100, 400);
    if (sbx_webmic_push(50, pkt, (uint32_t)n) != 400) return 5;
    if (sbx_webmic_push(51, pkt, (uint32_t)n) != -6) { printf("FAIL webmic: replay\n"); return 6; }
    n = build(4, 400, 200, 400);
    if (sbx_webmic_push(100, pkt, (uint32_t)n) != 400) return 7;
    if (sbx_webmic_pull(110, out, 2000) != 800 || out[0] != 100 || out[799] != 200
        || sbx_webmic_state() != SBX_WEBMIC_TALKING) { printf("FAIL webmic: playback\n"); return 8; }

    /* A forged packet ends the over at once. */
    n = build(5, 800, 1, 160);
    pkt[20] ^= 1;
    if (sbx_webmic_push(120, pkt, (uint32_t)n) != -5 || sbx_webmic_state() != SBX_WEBMIC_ENDED + 2) {
        printf("FAIL webmic: forgery\n"); return 9;
    }
    /* Release and press again: a new over. */
    if (cmd(130, 2, SBX_WEBPTT_PTT_OFF)) return 10;
    sbx_webmic_pull(140, out, 10);
    if (sbx_webmic_state() != SBX_WEBMIC_IDLE) return 11;
    if (cmd(150, 3, SBX_WEBPTT_PTT_ON)) return 12;
    n = build(6, 0, 300, 800);
    if (sbx_webmic_push(160, pkt, (uint32_t)n) != 800) return 13;

    /* The page's keep-alives stop: the gate drops PTT, the over ends. */
    sbx_webmic_pull(1200, out, 160);
    if (sbx_webmic_state() != SBX_WEBMIC_ENDED + 0) { printf("FAIL webmic: heartbeat lost but still talking\n"); return 14; }

    printf("PASS webmic: needs login and PTT; plays in order; replay refused; forgery and a lost heartbeat end the over\n");
    return 0;
}
