/* DMR Tier III trunk follower for ShackBox (shackbox-modes, crates/dmrtrunk
 * and crates/shackbox-ffi/src/dmrt_if.rs). RECEIVE ONLY: nothing here keys
 * the radio. The firmware's own DMR layer-2 receive (dmr_l2.c: SYNC, Slot
 * Type, BPTC(196,96)) produces a 12-byte CSBK on the control channel; pass it
 * to sbx_dmrt_csbk. On a payload channel, call sbx_dmrt_voice when voice is
 * heard, sbx_dmrt_terminator at the end, and sbx_dmrt_encrypted when the
 * embedded Link Control's privacy bit (dmr_lc_privacy) says the call is
 * encrypted. Poll with sbx_dmrt_take_tune for where to tune, sbx_dmrt_next_event
 * for the screen, sbx_dmrt_status for the status line.
 *
 * Clear calls only: encrypted calls are reported and skipped, never decrypted.
 * Frequencies in the US cellular bands (824-849 and 869-894 MHz, 47 CFR
 * 15.121) are never requested, nor anything outside the radio's receive
 * ranges once set with sbx_dmrt_rx_range_add. The granted logical channel
 * number is turned into a frequency by the band plan the operator's file sets
 * (sbx_dmrt_plan_linear / sbx_dmrt_plan_entry); DMR does not reliably carry a
 * channel/frequency relationship over the air.
 *
 * One task: do not call these from more than one task at a time. */
#ifndef SHACKBOX_DMRT_H
#define SHACKBOX_DMRT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t freq_hz; /* 0 = none */
    uint32_t tg;      /* voice only */
    uint32_t src;     /* voice only, 0 if unknown */
    uint8_t voice;    /* 1 voice channel, 0 control channel */
    uint8_t slot;     /* timeslot 1 or 2 (0 on a control channel) */
    uint16_t pad;
} SbxDmrtTune; /* 16 bytes */

enum {
    SBX_DMRT_EV_GRANT = 1,
    SBX_DMRT_EV_ENCRYPTED = 2,
    SBX_DMRT_EV_NOPLAN = 3,     /* freq_hz carries the unresolved channel */
    SBX_DMRT_EV_OUTOFRANGE = 4,
    SBX_DMRT_EV_CALLSTART = 5,
    SBX_DMRT_EV_CALLEND = 6,    /* flags: 1 clean (terminator), 0 timeout */
    SBX_DMRT_EV_CONTROLFOUND = 7,
    SBX_DMRT_EV_CONTROLLOST = 8
};

typedef struct {
    uint8_t kind;  /* SBX_DMRT_EV_* */
    uint8_t flags; /* slot for grant/start; clean flag for call end */
    uint16_t pad;
    uint32_t tg;
    uint32_t src;
    uint32_t freq_hz;
} SbxDmrtEvent; /* 16 bytes */

typedef struct {
    uint8_t state; /* 0 idle 1 hunt 2 control 3 call 4 hang */
    uint8_t pad;
    uint16_t sysid;
    uint32_t cc_hz;
    uint32_t voice_hz;
    uint32_t tg;
    uint32_t csbk_ok;
    uint32_t csbk_bad;
    uint32_t grants;
    uint32_t calls;
} SbxDmrtStatus; /* 32 bytes */

void sbx_dmrt_init(void);
int sbx_dmrt_cc_add(uint32_t freq_hz);
void sbx_dmrt_cc_clear(void);
int sbx_dmrt_tg_add(uint32_t tg, int priority, int lockout);
void sbx_dmrt_tg_clear(void);
void sbx_dmrt_follow_unlisted(int on);
int sbx_dmrt_plan_linear(uint32_t base_hz, uint32_t spacing_hz, uint32_t offset);
int sbx_dmrt_plan_entry(uint32_t channel, uint32_t freq_hz);
void sbx_dmrt_plan_clear(void);
int sbx_dmrt_set_times(uint32_t hang_ms, uint32_t voice_ms, uint32_t cc_lost_ms,
                       uint32_t dwell_ms, uint32_t recent_ms);
void sbx_dmrt_set_crc_alt(int alt);
int sbx_dmrt_block_add(uint32_t lo_hz, uint32_t hi_hz);
int sbx_dmrt_rx_range_add(uint32_t lo_hz, uint32_t hi_hz);
void sbx_dmrt_rx_range_clear(void);
void sbx_dmrt_start(uint32_t now_ms);
void sbx_dmrt_stop(void);
void sbx_dmrt_csbk(const uint8_t *csbk, uint32_t now_ms); /* 12 bytes */
void sbx_dmrt_voice(uint32_t now_ms);
void sbx_dmrt_terminator(uint32_t now_ms);
void sbx_dmrt_encrypted(uint32_t now_ms);
void sbx_dmrt_poll(uint32_t now_ms);
int sbx_dmrt_take_tune(SbxDmrtTune *out);
int sbx_dmrt_next_event(SbxDmrtEvent *out);
void sbx_dmrt_status(SbxDmrtStatus *out);

#ifdef __cplusplus
}
#endif
#endif
