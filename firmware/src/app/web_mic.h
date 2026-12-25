/* The web page's microphone (web_mic.c, docs/WEB_MIC_DV.md): the glue
 * between the radio's web page (wifi/web.c POST /mic), shackbox-modes'
 * web microphone (include/shackbox_webmic.h: a jitter buffer of signed
 * 8 kHz packets) and the web PTT gate (app/web_ptt.h). No LVGL, no
 * SimpleLink: host tested (tests/test_web_mic.c).
 *
 * WHAT THIS IS. The browser on the phone or computer that has the page
 * open captures its own microphone and POSTs it to /mic in 8 kHz packets,
 * each signed with the web PTT session's key and challenge. This module
 * buffers those packets and offers steady 8 kHz samples for a DV/voice
 * encoder to send. It is the TRANSPORT only.
 *
 * WHAT THIS IS NOT. THIS NEVER KEYS ANYTHING, and it adds no transmit
 * path. It never calls radio_tx_ask or gen_tx; it only fills and drains a
 * buffer. The radio keys only through the EXISTING web PTT
 * (app/web_ptt.c: radio_tx_ask(.., TXG_SRC_WEB)), with its every check
 * (SET > Function > Transmit OFF by default, the Max TX Power cap, the
 * band plan, the SWR trip, the time-out timer, the automatic-transmit
 * watchdog and the GEN_TX_BENCH_WEBPTT bench lock). The browser audio
 * reaches the air only once a later radio session wires web_mic_pull into
 * the transmit audio path AND Bruce's bench check passes; until then the
 * buffer is drained by nothing and no browser audio is transmitted. The
 * guards are the same ones that already hold the radio-microphone web
 * PTT, so this adds no new way to transmit.
 *
 * SAFETY CONTRACT for whoever wires the audio path (a radio step):
 *   - feed samples ONLY while web_ptt_keyed() is true (a logged-in page
 *     holding PTT, which already passed every tx_guard check);
 *   - stop at once when web_mic_state() returns 0 or >= WEB_MIC_ENDED:
 *     the over has ended (PTT dropped, no packet for the gap limit, a
 *     forged packet, a lost stream, the 2-minute ceiling, or the page's
 *     last packet). "Audio stops" -> the over ends on the gap limit ->
 *     the audio path must drop the key, as web_ptt itself drops it when
 *     the page's heartbeat is lost;
 *   - never raise the over ceiling (webmic clamps it to 2 minutes) and
 *     never bypass the web PTT gate.
 *
 * Every push and every pull asks the web PTT gate (webptt_if) for its
 * session and whether PTT is on now, inside shackbox-modes, so nothing
 * flows unless a logged-in page is holding PTT; a packet signed with any
 * other session, a replay, or a packet after PTT is let go, is refused.
 * Integers and pointers only; the library uses no floats here (as the web
 * PTT gate does not), so the Wi-Fi task's lack of an FP context is no
 * concern. Call push/the status reads from the Wi-Fi task (the web PTT
 * gate's task). */
#ifndef WEB_MIC_H
#define WEB_MIC_H

#include <stdint.h>
#include "shackbox_webmic.h"

/* The longest packet the web server accepts at POST /mic. A packet is at
 * most 200 ms of 8 kHz audio plus its header and signature
 * (SBX_WEBMIC_MAX_PACKET); a larger body is refused (413) and nothing is
 * taken in. The page sends about 100 ms a packet. */
#define WEB_MIC_POST_MAX SBX_WEBMIC_MAX_PACKET

/* web_mic_state() beyond the shackbox-modes codes (shackbox_webmic.h):
 * 0 idle, 1 filling, 2 talking, >= 10 an over that ended. */
#define WEB_MIC_ENDED SBX_WEBMIC_ENDED

/* The Wi-Fi task, at the web server's start (and whenever the web PTT is
 * configured again): start the stream over with the defaults, drop any
 * over in progress, and zero the counters. Safe to call more than once. */
void web_mic_init(void);

/* The Wi-Fi task, from web.c POST /mic: a signed packet from the page
 * (@len bytes at @pkt). The samples taken in (>= 0), or a negative code
 * (shackbox_webmic.h: -4 no session, -5 forged, -6 replay, -10 PTT not
 * on, ...). Counts one accepted or one refused. NEVER keys or asks to
 * transmit; a packet with no logged-in page holding PTT is refused. */
int web_mic_push(uint32_t now_ms, const uint8_t *pkt, uint32_t len);

/* The FUTURE transmit audio path (a radio step), only while
 * web_ptt_keyed(): up to @n samples (8 kHz) into @out; how many. Call
 * web_mic_state() after and, while it is 1 or 2, feed silence for what is
 * missing; at 0 or >= WEB_MIC_ENDED the over is not going and the key
 * must drop. Nothing in the shipped firmware calls this yet. */
int web_mic_pull(uint32_t now_ms, int16_t *out, int n);

/* 0 idle, 1 filling, 2 talking; >= WEB_MIC_ENDED an ended over (the low
 * digit says why: see shackbox_webmic.h). For the status line and the
 * POST /mic answer. */
int web_mic_state(void);

/* The level bar (peak sample since the last call, and samples the limiter
 * cut; either may be 0) and the counters (packets accepted and refused
 * since web_mic_init). For the status line; never the audio itself. */
void web_mic_level(uint32_t *peak, uint32_t *clipped);
void web_mic_counters(uint32_t *accepted, uint32_t *refused);

#endif
