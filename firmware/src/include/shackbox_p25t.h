/* P25 Phase 1 trunk follower for ShackBox (shackbox-modes, crates/p25trunk
 * and crates/shackbox-ffi/src/p25t_if.rs). RECEIVE ONLY: nothing here keys
 * the radio. Feed the FM discriminator of whatever frequency the radio is
 * on (24 kHz, 5 units a Hz); sbx_p25t_poll says when to tune to a control
 * channel or a voice channel. It decodes the control channel's frame sync,
 * NID and TSBKs (grants, grant updates, identifier updates, network, RFSS
 * and adjacent site status; others reported raw), follows chosen talkgroups
 * to their voice channel and back, and hunts the control channel list when
 * the control channel is lost. Encrypted calls (the grant's protected bit,
 * or an algorithm ID other than 0x80 from the voice decoder) are reported
 * and skipped, never decrypted. Frequencies in the US cellular bands
 * (824-849 and 869-894 MHz, 47 CFR 15.121) are never requested; nor is
 * anything outside the radio's receive ranges once the firmware sets them
 * with sbx_p25t_rx_range_add (e.g. the IC-705's 0.03-200 and 400-470 MHz,
 * which cannot reach 700/800 MHz P25). Phase 2
 * (TDMA) calls are reported, not followed. PC-tested only, on synthetic
 * signals: not tried on a radio or a real system. Integers and pointers
 * only; one task. */
#ifndef SHACKBOX_P25T_H
#define SHACKBOX_P25T_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_P25T_TUNE_CONTROL 1
#define SBX_P25T_TUNE_VOICE   2

struct sbx_p25t_tune {
    uint32_t freq_hz;
    uint16_t tg;        /* voice only */
    uint8_t  kind;      /* SBX_P25T_TUNE_* */
    uint8_t  pad;
    uint32_t src;       /* voice only, 0 if unknown */
};

#define SBX_P25T_EV_GRANT      1   /* tg, src, channel, freq_hz (0 unknown), flags = service options */
#define SBX_P25T_EV_ENCRYPTED  2   /* tg, flags = ALGID (0 from the grant), kid; skipped */
#define SBX_P25T_EV_NO_FREQ    3   /* tg, channel: no identifier update heard yet */
#define SBX_P25T_EV_PHASE2     4   /* tg: TDMA channel, not supported */
#define SBX_P25T_EV_BLOCKED    5   /* tg, freq_hz: in a blocked range, not tuned */
#define SBX_P25T_EV_CALL_START 6   /* tg, freq_hz */
#define SBX_P25T_EV_CALL_END   7   /* tg, flags 1 terminator, 0 timeout */
#define SBX_P25T_EV_CC_FOUND   8   /* freq_hz, nac */
#define SBX_P25T_EV_CC_LOST    9
#define SBX_P25T_EV_SITE      10   /* wacn, sysid, rfss, site */
#define SBX_P25T_EV_UNKNOWN   11   /* raw: a TSBK not decoded (once per kind every 10 s) */
#define SBX_P25T_EV_OUT_OF_RANGE 12 /* tg, freq_hz: outside the radio's receive ranges, not tuned */

struct sbx_p25t_event {
    uint8_t  kind;      /* SBX_P25T_EV_* */
    uint8_t  flags;
    uint16_t tg;
    uint32_t src;
    uint32_t freq_hz;
    uint16_t channel;   /* identifier (4 bits) and channel number (12) */
    uint16_t kid;
    uint32_t wacn;
    uint16_t sysid;
    uint8_t  rfss;
    uint8_t  site;
    uint16_t nac;
    uint16_t pad;
    uint8_t  raw[12];
};

struct sbx_p25t_status {
    uint8_t  state;     /* 0 idle, 1 hunting, 2 control channel, 3 call, 4 hang */
    uint8_t  pad;
    uint16_t nac;
    uint32_t cc_hz;
    uint32_t voice_hz;  /* 0 when not on a call */
    uint16_t tg;
    uint16_t sysid;
    uint32_t src;
    uint32_t wacn;
    uint8_t  rfss;
    uint8_t  site;
    uint16_t pad2;
    uint32_t tsbk_ok, tsbk_bad, nid_bad, nac_wrong, calls, encrypted;
};

/* Settings */
void sbx_p25t_init(void);                          /* empty and stopped */
int  sbx_p25t_cc_add(uint32_t freq_hz);            /* 1 added; 0 full (8), 0 Hz or blocked */
void sbx_p25t_cc_clear(void);                      /* also stops */
int  sbx_p25t_tg_add(uint32_t tg, int priority, int lockout); /* up to 64; 1 done */
void sbx_p25t_tg_clear(void);
void sbx_p25t_follow_unlisted(int on);             /* locked-out groups never */
void sbx_p25t_set_nac(uint32_t nac);               /* 0 = any */
void sbx_p25t_set_times(uint32_t hang_ms, uint32_t voice_timeout_ms,
                        uint32_t cc_lost_ms, uint32_t hunt_dwell_ms); /* 0 = default */
void sbx_p25t_set_polarity(int p);                 /* 0 auto, 1 normal, 2 inverted */
int  sbx_p25t_block_add(uint32_t lo_hz, uint32_t hi_hz); /* more blocked ranges (2 free) */
int  sbx_p25t_rx_range_add(uint32_t lo_hz, uint32_t hi_hz); /* the radio's receive ranges (up to 6); empty = unrestricted */
void sbx_p25t_rx_range_clear(void);                /* back to unrestricted (blocks still apply) */

/* Running */
void sbx_p25t_start(uint32_t now_ms);
void sbx_p25t_stop(void);
int  sbx_p25t_rx(const int16_t *disc, int n, uint32_t now_ms); /* frames decoded */
void sbx_p25t_voice_algid(int algid, int kid, uint32_t now_ms);
int  sbx_p25t_poll(uint32_t now_ms, struct sbx_p25t_tune *out); /* 1: tune now */
int  sbx_p25t_event(struct sbx_p25t_event *out);   /* 1: one event */
void sbx_p25t_status(struct sbx_p25t_status *out);
int  sbx_p25t_iden(int i, uint32_t *base_hz, uint32_t *spacing_hz); /* 1 if heard */

#ifdef __cplusplus
}
#endif

#endif
