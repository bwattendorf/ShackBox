/* A received call's information to drivers/call_rx.c (dv_call.c), in the
 * messages the SHARC's machines sent before the modes moved to the ARM
 * (call_rx_post()). */
#ifndef DV_CALL_H
#define DV_CALL_H
#include <stdint.h>

/* the modes (dsp/rx.h's codes, which call_rx.c knows) */
#define DV_MODE_DSTAR  0x20
#define DV_MODE_DMR    0x21
#define DV_MODE_YSF    0x22
#define DV_MODE_P25    0x23
#define DV_MODE_M17    0x24
#define DV_MODE_NXDN48 0x25
#define DV_MODE_NXDN96 0x26
#define DV_MODE_FDV    0x27

/* CI_IDS's flags, CI_TEXT's fields (callinfo.h) */
#define DV_F_GROUP 1
#define DV_F_CRYPT 2
#define DV_F_ALL   4
#define DV_F_OTHER 8            /* NXDN: neither these nor an individual call */
/* an NXDN voice call's type: 0 broadcast, 1 group, 4 individual. The others
 * (unspecified, telephone, speed dial, reserved) are said to be neither:
 * their destination is not known to be a radio's ID */
static inline int dv_nxdn_flags(int type)
{
    return type == 1 ? DV_F_GROUP : type == 0 ? DV_F_ALL : type == 4 ? 0 : DV_F_OTHER;
}

#define DV_T_SRC   1
#define DV_T_DST   2
#define DV_T_SFX   3
#define DV_T_RPT1  4
#define DV_T_RPT2  5
#define DV_T_MSG   6
#define DV_T_ALIAS 7

void dv_call_begin(int mode);   /* a call starts (CI_ALIVE) */
void dv_call_end(void);         /* it is over (CI_END) */
int dv_call_active(void);
void dv_call_ids(int flags, uint32_t src, uint32_t dst, int x1, int x2);
void dv_call_text(int field, const char *s, int n);
/* every batch of samples: CI_ALIVE again every 0.5 s of a call (call_rx.c
 * ends one after 1.5 s without) */
void dv_call_tick(uint32_t ms_now);

/* Somebody asks for one station without a call that call_rx.c is told of:
 * DMR's presence check (UU_V_Req), and a private call on the timeslot that is
 * not played. For the call alert (app/call_alert_ui.c), which alone looks
 * whether it is for us. The receiver's task puts (dropped when full), the
 * GUI task takes: 1 and *out, or 0. Nothing is sent back. */
struct dv_page {
    uint32_t src, dst;
    uint8_t mode, flags;                /* DV_MODE_*, DV_F_* */
};
void dv_call_page(int mode, int flags, uint32_t src, uint32_t dst);
int dv_call_paged(struct dv_page *out);

/* A copy of every RF call's events for the hotspot's relay (app/hs_relay.h,
 * whose HSE_* these are): set by the hotspot task once, called by the voc
 * task (the modes' begin, IDs, text and end here; each voice frame by
 * dv_call_voice). 0: none. It only copies; it changes nothing here. */
#define DV_TAP_BEGIN 1
#define DV_TAP_IDS   2
#define DV_TAP_TEXT  3
#define DV_TAP_FRAME 4
#define DV_TAP_END   5
extern void (*volatile dv_call_tap)(int type, int a, uint32_t src, uint32_t dst, const uint8_t *d, int n);

/* The voice's two ways, for a mode whose speaker plays what the hotspot may
 * not have (DMR: a call not known to be clear yet, modes/dmr.c). Every
 * frame given to modes.h's dv_voice passes dv_call_voice (app/voc_cmd.c),
 * the one place where the tap gets a frame of voice from there: */
void dv_call_voice(int codec, const uint8_t *b, int n);     /* to the tap, unless dv_speaker_only */
extern int dv_speaker_only;     /* 1 around dv_voice: not to the tap. The voc task's alone */
void dv_call_relay(int codec, const uint8_t *b, int n);     /* to the tap alone: the mode says it may */

#endif
