/* The web page's microphone for ShackBox (shackbox-modes, crates/webmic
 * and crates/shackbox-ffi/src/webmic_if.rs; page side: web/webmic.js;
 * docs/WEB_MIC_DV.md).
 *
 * Talking digital voice with the microphone of the phone or computer that
 * has the radio's page open. The page sends 8 kHz 16-bit audio in packets
 * of up to 200 ms, each signed with the web PTT gate's logged-in session
 * (shackbox_webptt.h), so nobody else on the Wi-Fi can talk through the
 * radio. Out come steady 8 kHz samples for the DV encoder: an RF mode's
 * tx_sample (path A) or Network Terminal mode's ring (path B).
 *
 * An over ends at once, and stays ended until the page's PTT is released,
 * when the web PTT gate drops PTT, no packet has come for the gap limit,
 * a packet fails its signature, the stream skips ahead past the gap
 * limit, the over reaches its longest time (2 min at most) or the page's
 * last packet has been played. THIS NEVER KEYS ANYTHING: path A keys only
 * through the transmit code's checks (Transmit switch OFF by default,
 * power cap, SWR trip, watchdog); path B needs Terminal mode's rules.
 * Tested on the PC only. Integers and pointers only; call from the same
 * task as the web PTT gate. Static RAM: the 6400-byte jitter buffer and
 * about 120 bytes. */
#ifndef SHACKBOX_WEBMIC_H
#define SHACKBOX_WEBMIC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_WEBMIC_RATE        8000
#define SBX_WEBMIC_MAX_SAMPLES 1600     /* a packet: 200 ms at most */
#define SBX_WEBMIC_MAX_PACKET  (14 + 2 * SBX_WEBMIC_MAX_SAMPLES + 16)
#define SBX_WEBMIC_FLAG_END    1        /* the page's last packet of the over */

/* sbx_webmic_state() */
#define SBX_WEBMIC_IDLE        0
#define SBX_WEBMIC_FILLING     1
#define SBX_WEBMIC_TALKING     2
#define SBX_WEBMIC_ENDED       10       /* + why: 0 PTT dropped, 1 gap, 2 bad
                                           signature, 3 lost, 4 longest
                                           over, 5 the page ended it */

/* Push errors: -1 length, -2 format, -3 sample count, -4 no session, -5
 * wrong signature (ends the over), -6 old sequence (replay), -7 late, -8
 * bad argument, -9 buffer full, -10 PTT not on, -11 the over has ended */

/* Settings, each clamped: gain Q8 (256 = 1, <= 1024), prefill 20..1000
 * ms, gap 60..2000 ms, longest over 1000..120000 ms. Defaults before the
 * first call: 256, 100, 300, 120000. Ends an over in progress. */
void sbx_webmic_init(uint32_t gain_q8, uint32_t prefill_ms, uint32_t gap_ms, uint32_t max_over_ms);

/* A packet from the page: the samples taken in, or an error above. */
int sbx_webmic_push(uint32_t now_ms, const uint8_t *pkt, uint32_t len);

/* Up to n samples into out: how many. Then sbx_webmic_state(): 1 or 2,
 * feed silence for what is missing; 0 or >= 10, the over is not going. */
int sbx_webmic_pull(uint32_t now_ms, int16_t *out, uint32_t n);
int sbx_webmic_state(void);

/* The level bar: the highest absolute sample since the last call, and the
 * samples the limiter has cut (either may be NULL). 0. */
int sbx_webmic_level(uint32_t *peak, uint32_t *clipped);
void sbx_webmic_counters(uint32_t *underruns, uint32_t *refused);

/* The page side, for tests and tools: a packet signed with key (32
 * bytes) and challenge (16). Its length, or -8. */
struct sbx_webmic_hdr {
    uint32_t flags, seq, index;
};
int sbx_webmic_build(const uint8_t *key, const uint8_t *challenge, const struct sbx_webmic_hdr *hdr,
                     const int16_t *samples, uint32_t n, uint8_t *out, uint32_t size);

#ifdef __cplusplus
}
#endif

#endif
