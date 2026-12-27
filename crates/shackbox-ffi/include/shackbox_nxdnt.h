/* NXDN Type-C trunk follower for ShackBox (shackbox-modes, crates/nxdntrunk
 * and crates/shackbox-ffi/src/nxdnt_if.rs). RECEIVE ONLY: nothing here keys
 * the radio. The firmware's own NXDN receive produces an 11-byte RCCH message
 * on the control channel; pass it to sbx_nxdnt_rcch. On a traffic channel,
 * call sbx_nxdnt_voice when voice is heard, sbx_nxdnt_terminator at the end,
 * and sbx_nxdnt_encrypted when the signalling says the call is encrypted. Poll
 * with sbx_nxdnt_take_tune, sbx_nxdnt_next_event and sbx_nxdnt_status.
 *
 * Clear calls only: encrypted calls are reported and skipped, never decrypted.
 * US cellular bands are never requested, nor anything outside the receive
 * ranges set with sbx_nxdnt_rx_range_add. The channel number is turned into a
 * frequency by the band plan the operator's file sets; NXDN carries no
 * published channel/frequency relationship. NXDN is single-slot FDMA, so no
 * timeslot is carried.
 *
 * One task: do not call these from more than one task at a time. */
#ifndef SHACKBOX_NXDNT_H
#define SHACKBOX_NXDNT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t freq_hz; /* 0 = none */
    uint32_t tg;
    uint32_t src;
    uint8_t voice; /* 1 voice channel, 0 control channel */
    uint8_t pad;
    uint16_t pad2;
} SbxNxdntTune; /* 16 bytes */

enum {
    SBX_NXDNT_EV_GRANT = 1,
    SBX_NXDNT_EV_ENCRYPTED = 2,
    SBX_NXDNT_EV_NOPLAN = 3,
    SBX_NXDNT_EV_OUTOFRANGE = 4,
    SBX_NXDNT_EV_CALLSTART = 5,
    SBX_NXDNT_EV_CALLEND = 6, /* flags: 1 clean, 0 timeout */
    SBX_NXDNT_EV_CONTROLFOUND = 7,
    SBX_NXDNT_EV_CONTROLLOST = 8
};

typedef struct {
    uint8_t kind;
    uint8_t flags;
    uint16_t pad;
    uint32_t tg;
    uint32_t src;
    uint32_t freq_hz;
} SbxNxdntEvent; /* 16 bytes */

typedef struct {
    uint8_t state;
    uint8_t pad;
    uint16_t site;
    uint32_t cc_hz;
    uint32_t voice_hz;
    uint32_t tg;
    uint32_t msg_ok;
    uint32_t msg_bad;
    uint32_t grants;
    uint32_t calls;
} SbxNxdntStatus; /* 32 bytes */

void sbx_nxdnt_init(void);
int sbx_nxdnt_cc_add(uint32_t freq_hz);
void sbx_nxdnt_cc_clear(void);
int sbx_nxdnt_tg_add(uint32_t tg, int priority, int lockout);
void sbx_nxdnt_tg_clear(void);
void sbx_nxdnt_follow_unlisted(int on);
int sbx_nxdnt_plan_linear(uint32_t base_hz, uint32_t spacing_hz, uint32_t offset);
int sbx_nxdnt_plan_entry(uint32_t channel, uint32_t freq_hz);
void sbx_nxdnt_plan_clear(void);
int sbx_nxdnt_set_times(uint32_t hang_ms, uint32_t voice_ms, uint32_t cc_lost_ms,
                        uint32_t dwell_ms, uint32_t recent_ms);
void sbx_nxdnt_set_crc_init(uint32_t init);
int sbx_nxdnt_block_add(uint32_t lo_hz, uint32_t hi_hz);
int sbx_nxdnt_rx_range_add(uint32_t lo_hz, uint32_t hi_hz);
void sbx_nxdnt_rx_range_clear(void);
void sbx_nxdnt_start(uint32_t now_ms);
void sbx_nxdnt_stop(void);
void sbx_nxdnt_rcch(const uint8_t *rcch, uint32_t now_ms); /* 11 bytes */
void sbx_nxdnt_voice(uint32_t now_ms);
void sbx_nxdnt_terminator(uint32_t now_ms);
void sbx_nxdnt_encrypted(uint32_t now_ms);
void sbx_nxdnt_poll(uint32_t now_ms);
int sbx_nxdnt_take_tune(SbxNxdntTune *out);
int sbx_nxdnt_next_event(SbxNxdntEvent *out);
void sbx_nxdnt_status(SbxNxdntStatus *out);

#ifdef __cplusplus
}
#endif
#endif
