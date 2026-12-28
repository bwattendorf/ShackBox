/* IAX2 (RFC 5456) AllStar node library for ShackBox (shackbox-modes,
 * crates/iax2 and crates/shackbox-ffi/src/iax2_if.rs). One call and one
 * registration at a time (an AllStar network node is half duplex). There
 * are no sockets and no clock here: the firmware owns the one UDP socket on
 * the Wi-Fi chip and a millisecond clock, hands each datagram that arrives
 * to the recv calls, and transmits whatever the drain calls return. Nothing
 * here keys a radio.
 *
 * Usage, one call:
 *   sbx_iax2_call_new(role, local_call, now, cap, fmt, rtx_ms, retries);
 *   place/accept/answer/..., then every time the clock moves or after a
 *   recv, loop:  while ((n = sbx_iax2_drain(now, buf, sizeof buf)) > 0)
 *                    send buf[0..n] over UDP;
 *   on a datagram:  code = sbx_iax2_recv(dg, len, now, media, ...);
 *
 * Sources: RFC 5456 (IAX2), RFC 1321 (MD5), ITU-T G.711 mu-law; read and
 * cited in docs/PROVENANCE.md, no program's source copied. Integers only. */
#ifndef SHACKBOX_IAX2_H
#define SHACKBOX_IAX2_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Roles for sbx_iax2_call_new. */
#define SBX_IAX2_ROLE_CALLER   0
#define SBX_IAX2_ROLE_ANSWERER 1

/* Media format bits (RFC 5456 section 8.7); AllStar uses ULAW. */
#define SBX_IAX2_FMT_GSM  0x00000002u
#define SBX_IAX2_FMT_ULAW 0x00000004u
#define SBX_IAX2_FMT_ALAW 0x00000008u

/* recv codes returned by sbx_iax2_recv / the registration recv calls. */
#define SBX_IAX2_IGNORED            0
#define SBX_IAX2_NEWCALL            1
#define SBX_IAX2_AUTH_CHALLENGED    2
#define SBX_IAX2_AUTHENTICATED      3  /* answerer: MD5 response matched */
#define SBX_IAX2_AUTH_FAILED        4
#define SBX_IAX2_ACCEPTED           5
#define SBX_IAX2_REJECTED           6
#define SBX_IAX2_ANSWERED           7
#define SBX_IAX2_RINGING            8
#define SBX_IAX2_HUNGUP             9
#define SBX_IAX2_PING               10
#define SBX_IAX2_PONG               11
#define SBX_IAX2_LAG                12 /* *out_rtt holds the round trip, ms */
#define SBX_IAX2_VOICE              13 /* media in media_out, len in *out */
#define SBX_IAX2_ACKED              14
#define SBX_IAX2_REG_CHALLENGED     15
#define SBX_IAX2_REG_AUTHENTICATING 16
#define SBX_IAX2_REG_REGISTERED     17 /* *out_refresh holds the interval */
#define SBX_IAX2_TEXT               18 /* a text frame: as VOICE, its bytes in media_out */

/* State codes from the *_state calls (-1 means "not created"). */
#define SBX_IAX2_STATE_IDLE           0
#define SBX_IAX2_STATE_CALLING        1
#define SBX_IAX2_STATE_AUTHENTICATING 2
#define SBX_IAX2_STATE_RINGING        3
#define SBX_IAX2_STATE_ACCEPTED       4
#define SBX_IAX2_STATE_UP             5
#define SBX_IAX2_STATE_HUNGUP         6
#define SBX_IAX2_STATE_REJECTED       7
#define SBX_IAX2_STATE_FAILED         8
#define SBX_IAX2_STATE_REQUESTING     9
#define SBX_IAX2_STATE_REGISTERED     10

/* ---- Call ---- */

/* Create the single call. role is SBX_IAX2_ROLE_*; local_call is this
 * end's call number (1..32767). Any earlier call is replaced. */
void sbx_iax2_call_new(int role, uint16_t local_call, uint32_t now_ms,
                       uint32_t capability, uint32_t format,
                       uint32_t retransmit_ms, uint32_t max_retries);

/* Set the MD5 password used to answer or verify a challenge. */
void sbx_iax2_call_set_password(const uint8_t *pw, uint32_t len);

/* Place a call (caller). 0 or -1. */
int sbx_iax2_new_call(uint32_t now_ms, const uint8_t *user, uint32_t user_len,
                      const uint8_t *called, uint32_t called_len);

/* The same with the calling number (this node's own). Call tokens are
 * answered inside. 0 or -1. */
int sbx_iax2_new_call_from(uint32_t now_ms, const uint8_t *user, uint32_t user_len,
                           const uint8_t *called, uint32_t called_len,
                           const uint8_t *calling, uint32_t calling_len);
/* A text frame (app_rpt's node messages), once the call is up. 0 or -1. */
int sbx_iax2_send_text(uint32_t now_ms, const uint8_t *text, uint32_t len);
/* Is the datagram a NEW? 1 with its called (0) or calling (1) number or
 * login (2) in out, NUL-ended; else 0. Touches no call. */
int sbx_iax2_new_info(const uint8_t *dg, uint32_t dg_len, int which, uint8_t *out, uint32_t out_len);

int sbx_iax2_accept(uint32_t now_ms);                 /* answerer */
int sbx_iax2_auth_request(uint32_t now_ms, const uint8_t *challenge,
                          uint32_t len);               /* answerer */
int sbx_iax2_answer(uint32_t now_ms);                 /* answerer */
int sbx_iax2_reject(uint32_t now_ms, const uint8_t *cause, uint32_t len);
int sbx_iax2_hangup(uint32_t now_ms, const uint8_t *cause, uint32_t len);
int sbx_iax2_ping(uint32_t now_ms);
int sbx_iax2_lagrq(uint32_t now_ms);

/* Build a voice frame into out[0..): the first, and one each 65.5 s, a
 * full frame (172 bytes for 20 ms), else a mini frame. Its length or -1. */
int sbx_iax2_send_voice(uint32_t now_ms, const uint8_t *audio,
                        uint32_t audio_len, uint8_t *out, uint32_t out_len);

/* Next datagram to transmit: its length (>0), 0 if none due, or -1. Loop. */
int sbx_iax2_drain(uint32_t now_ms, uint8_t *out, uint32_t out_len);

/* Take a received datagram; returns an SBX_IAX2_* recv code. For VOICE the
 * media bytes land in media_out and the count in *out_media_len; for LAG
 * the round trip (ms) lands in *out_rtt. out_media_len and out_rtt may be
 * NULL. Call sbx_iax2_drain afterwards. */
int sbx_iax2_recv(const uint8_t *dg, uint32_t dg_len, uint32_t now_ms,
                  uint8_t *media_out, uint32_t media_len,
                  uint32_t *out_media_len, uint32_t *out_rtt);

int sbx_iax2_call_state(void);   /* SBX_IAX2_STATE_* or -1 */
int sbx_iax2_remote_call(void);  /* far-end call number, or 0 */
int sbx_iax2_has_unacked(void);  /* 1 if a reliable frame is unacked */

/* ---- Registration: registrant (node) ---- */

void sbx_iax2_reg_new(uint16_t local_call, uint32_t now_ms,
                      uint32_t retransmit_ms, uint32_t max_retries,
                      uint16_t refresh_s);
void sbx_iax2_reg_set_credentials(const uint8_t *user, uint32_t user_len,
                                  const uint8_t *pw, uint32_t pw_len);
int sbx_iax2_reg_start(uint32_t now_ms);
int sbx_iax2_reg_release(uint32_t now_ms);
int sbx_iax2_reg_recv(const uint8_t *dg, uint32_t dg_len, uint32_t now_ms,
                      uint16_t *out_refresh);
int sbx_iax2_reg_drain(uint32_t now_ms, uint8_t *out, uint32_t out_len);
int sbx_iax2_reg_state(void);
int sbx_iax2_reg_has_unacked(void);

/* ---- Registration: registrar (server) ---- */

void sbx_iax2_registrar_new(uint16_t local_call, uint32_t now_ms,
                            uint32_t retransmit_ms, uint32_t max_retries,
                            uint16_t refresh_s, const uint8_t *pw,
                            uint32_t pw_len);
int sbx_iax2_registrar_recv(const uint8_t *dg, uint32_t dg_len,
                            uint32_t now_ms, const uint8_t *challenge,
                            uint32_t challenge_len, uint16_t *out_refresh);
int sbx_iax2_registrar_drain(uint32_t now_ms, uint8_t *out, uint32_t out_len);
int sbx_iax2_registrar_state(void);

/* ---- Stateless helpers ---- */

/* G.711 mu-law: n 16-bit samples <-> n bytes. Returns the count or -1. */
int sbx_iax2_ulaw_encode(const int16_t *pcm, uint32_t n, uint8_t *out,
                         uint32_t out_len);
int sbx_iax2_ulaw_decode(const uint8_t *ulaw, uint32_t n, int16_t *out,
                         uint32_t out_len);

/* MD5 challenge response: 32 lower-case hex bytes into out32. 0 or -1. */
int sbx_iax2_md5_challenge(const uint8_t *challenge, uint32_t challenge_len,
                           const uint8_t *pw, uint32_t pw_len, uint8_t *out32);

#ifdef __cplusplus
}
#endif

#endif
