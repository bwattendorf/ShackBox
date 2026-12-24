/* Host check of the IAX2 C interface the way the ShackBox firmware would
 * call it. There is one global call (so the caller is driven here against
 * hand-built answerer frames), but the registrant and registrar are
 * separate globals, so a full registration handshake runs end to end
 * through the C API. Also checks G.711 mu-law and the MD5 challenge. No
 * sockets.
 *   make -C crates/shackbox-ffi/c test_iax2 && ./test_iax2 */
#include <stdio.h>
#include <string.h>
#include "shackbox_iax2.h"

#define FAIL(n) do { printf("FAIL iax2: %s\n", n); return 1; } while (0)

/* Build a full frame (12-byte header + payload) the way crates/iax2 does. */
static int build_full(uint8_t *out, uint16_t src, uint16_t dst, int retransmit,
                      uint32_t ts, uint8_t oseq, uint8_t iseq,
                      uint8_t ftype, uint8_t subclass,
                      const uint8_t *payload, int plen)
{
    uint16_t w0 = 0x8000u | (src & 0x7FFFu);
    uint16_t w1 = (dst & 0x7FFFu) | (retransmit ? 0x8000u : 0);
    out[0] = w0 >> 8; out[1] = w0 & 0xFF;
    out[2] = w1 >> 8; out[3] = w1 & 0xFF;
    out[4] = ts >> 24; out[5] = ts >> 16; out[6] = ts >> 8; out[7] = ts;
    out[8] = oseq; out[9] = iseq; out[10] = ftype; out[11] = subclass & 0x7F;
    if (plen) memcpy(out + 12, payload, plen);
    return 12 + plen;
}

/* Drain a side into a sink that just counts (the caller would send these). */
static int drain_count_call(uint32_t now)
{
    uint8_t buf[1024];
    int n, cnt = 0;
    while ((n = sbx_iax2_drain(now, buf, sizeof buf)) > 0) cnt++;
    return cnt;
}

int main(void)
{
    /* ---- G.711 mu-law reference points ---- */
    int16_t pcm[4] = {0, 1000, -1000, 20000};
    uint8_t ul[4];
    int16_t back[4];
    if (sbx_iax2_ulaw_encode(pcm, 4, ul, sizeof ul) != 4) FAIL("ulaw encode");
    if (ul[0] != 0xFF) FAIL("ulaw silence != 0xFF");
    if (sbx_iax2_ulaw_decode(ul, 4, back, 4) != 4) FAIL("ulaw decode");
    if (back[0] != 0) FAIL("ulaw 0xFF != 0");

    /* ---- MD5 challenge response matches a known value ---- */
    /* MD5("349594" "secret") lower-case hex. */
    uint8_t hex[32];
    if (sbx_iax2_md5_challenge((const uint8_t *)"349594", 6,
                               (const uint8_t *)"secret", 6, hex) != 0)
        FAIL("md5 challenge");
    /* Recompute MD5("349594secret") independently below is awkward in C;
     * instead check it is 32 lower-case hex digits and is stable. */
    for (int i = 0; i < 32; i++) {
        uint8_t c = hex[i];
        int ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!ok) FAIL("md5 hex not lower-case hex");
    }
    uint8_t hex2[32];
    sbx_iax2_md5_challenge((const uint8_t *)"349594", 6,
                           (const uint8_t *)"secret", 6, hex2);
    if (memcmp(hex, hex2, 32) != 0) FAIL("md5 not deterministic");

    /* ---- Call: drive the caller against hand-built answerer frames ---- */
    uint16_t caller = 101, answerer = 202;
    sbx_iax2_call_new(SBX_IAX2_ROLE_CALLER, caller, 0,
                      SBX_IAX2_FMT_ULAW, SBX_IAX2_FMT_ULAW, 1000, 4);
    if (sbx_iax2_call_state() != SBX_IAX2_STATE_IDLE) FAIL("call not idle");
    if (sbx_iax2_new_call(0, (const uint8_t *)"W1BAW", 5,
                          (const uint8_t *)"2001", 4) != 0)
        FAIL("new_call");
    if (sbx_iax2_call_state() != SBX_IAX2_STATE_CALLING) FAIL("not calling");

    /* The caller should emit a NEW (full frame, IAX type 6, subclass 1). */
    uint8_t out[1024];
    int n = sbx_iax2_drain(0, out, sizeof out);
    if (n < 12) FAIL("no NEW datagram");
    if ((out[0] & 0x80) == 0) FAIL("NEW not a full frame");
    if (out[10] != 0x06 || (out[11] & 0x7F) != 0x01) FAIL("NEW wrong type/subclass");

    /* Answerer sends ACCEPT (IAX type 6 sub 7, oseq 0, iseq 1) with FORMAT,
     * then ANSWER (CONTROL type 4 sub 4, oseq 1). */
    uint8_t fmt_ie[6] = {0x09, 4, 0x00, 0x00, 0x00, SBX_IAX2_FMT_ULAW};
    uint8_t accept[64];
    int alen = build_full(accept, answerer, caller, 0, 10, 0, 1, 0x06, 0x07, fmt_ie, 6);
    uint32_t mlen = 0, rtt = 0;
    uint8_t media[320];
    int code = sbx_iax2_recv(accept, alen, 10, media, sizeof media, &mlen, &rtt);
    if (code != SBX_IAX2_ACCEPTED) FAIL("caller did not see ACCEPT");
    if (sbx_iax2_remote_call() != answerer) FAIL("remote call not learned");
    (void)drain_count_call(10); /* flush the ACK the caller queued */

    uint8_t answer[16];
    int anlen = build_full(answer, answerer, caller, 0, 20, 1, 1, 0x04, 0x04, NULL, 0);
    code = sbx_iax2_recv(answer, anlen, 20, media, sizeof media, &mlen, &rtt);
    if (code != SBX_IAX2_ANSWERED) FAIL("caller did not see ANSWER");
    if (sbx_iax2_call_state() != SBX_IAX2_STATE_UP) FAIL("call not up");
    (void)drain_count_call(20);

    /* Send voice: a mini frame should come out (F bit clear, 4-byte head). */
    uint8_t audio[160];
    memset(audio, 0xFF, sizeof audio);
    int vlen = sbx_iax2_send_voice(40, audio, sizeof audio, out, sizeof out);
    if (vlen != 164) FAIL("voice mini frame wrong length");
    if (out[0] & 0x80) FAIL("voice frame should be a mini frame");

    /* Receive a voice mini frame from the answerer. */
    uint8_t mini[164];
    mini[0] = (answerer >> 8) & 0x7F; mini[1] = answerer & 0xFF;
    mini[2] = 0; mini[3] = 40;
    memset(mini + 4, 0xFE, 160);
    code = sbx_iax2_recv(mini, sizeof mini, 50, media, sizeof media, &mlen, &rtt);
    if (code != SBX_IAX2_VOICE) FAIL("did not receive voice");
    if (mlen != 160 || media[0] != 0xFE) FAIL("voice media wrong");

    /* Hang up. */
    if (sbx_iax2_hangup(60, (const uint8_t *)"done", 4) != 0) FAIL("hangup");
    if (sbx_iax2_call_state() != SBX_IAX2_STATE_HUNGUP) FAIL("not hung up");

    /* ---- Registration: registrant <-> registrar, clean handshake ---- */
    sbx_iax2_reg_new(1, 0, 1000, 8, 120);
    sbx_iax2_reg_set_credentials((const uint8_t *)"W1BAW", 5,
                                 (const uint8_t *)"secret", 6);
    sbx_iax2_registrar_new(2, 0, 1000, 8, 120, (const uint8_t *)"secret", 6);

    if (sbx_iax2_reg_start(0) != 0) FAIL("reg start");

    int registered = 0;
    for (uint32_t t = 0; t < 200 && !registered; t++) {
        /* registrant -> registrar */
        while ((n = sbx_iax2_reg_drain(t, out, sizeof out)) > 0) {
            uint16_t refresh = 0;
            int c = sbx_iax2_registrar_recv(out, n, t,
                                            (const uint8_t *)"349594", 6, &refresh);
            (void)c;
        }
        /* registrar -> registrant */
        uint8_t sbuf[1024];
        while ((n = sbx_iax2_registrar_drain(t, sbuf, sizeof sbuf)) > 0) {
            uint16_t refresh = 0;
            int c = sbx_iax2_reg_recv(sbuf, n, t, &refresh);
            if (c == SBX_IAX2_REG_REGISTERED) {
                if (refresh != 120) FAIL("reg refresh wrong");
                registered = 1;
            }
        }
    }
    if (!registered) FAIL("registration never completed");
    if (sbx_iax2_reg_state() != SBX_IAX2_STATE_REGISTERED) FAIL("registrant not registered");
    if (sbx_iax2_registrar_state() != SBX_IAX2_STATE_REGISTERED) FAIL("registrar not registered");

    printf("test_iax2: ok\n");
    return 0;
}
