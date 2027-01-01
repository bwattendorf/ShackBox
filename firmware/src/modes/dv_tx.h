/* The DV modes' transmit settings (dv_tx.c): what a PTT sends in DMR,
 * YSF, P25, NXDN and M17 besides who we are (SET > DV My Station). No OS,
 * no hardware: host tested (tests/test_dv_tx.c). docs/TX_STATUS.md has
 * the bench checks; NOT BENCH-TESTED.
 *
 * Until each mode's bench check, a PTT sends what upstream always sent
 * (the "fixed" values below, DV_TX_*_FIXED), whatever is saved: each
 * mode has a one-line bench switch, DV_TX_BENCH_*, 0 here, and the USB
 * console's "dvtx unlock NAME" (not saved, for the bench). With the mode
 * unlocked the saved choice goes out instead. Either way the Transmit
 * switch, Max TX Power, the band plan and the rest of tx_guard hold: this
 * only chooses the fields inside the frames, never whether or how loud
 * the radio transmits.
 *
 * The fields and their ranges, from each mode's public specification
 * (docs/PROVENANCE.md):
 *   DMR  ETSI TS 102 361-1/-2: talk group (a group call's destination)
 *        and a private call's destination 1..16776415 (0xFFFCDF; the IDs
 *        above are the standard's special addresses), the colour code
 *        0..15. A contact (private call ID) set: a unit-to-unit voice
 *        call (FLCO 3) to it in place of the group call.
 *   YSF  the DG-ID 0..99 (Yaesu's radio manuals: DG-ID 00..99; 0 the
 *        radios' default, heard by every radio set to 0), in the FICH's
 *        7-bit squelch-code field where our receiver reads it; the
 *        destination, up to 10 characters (A-Z 0-9 / -), or ALL
 *        ("**********", the group / CQ call).
 *   P25  TIA-102.BAAA: the NAC, 12 bits, 0x000..0xFFF but 0xF7E and 0xF7F
 *        (receivers' and repeaters' "any NAC" settings, not sent); the
 *        talk group, 16 bits, 1..0xFFFF (0 is "no one").
 *   NXDN NXDN TS 1-A: the RAN, 6 bits, 0..63; the group, 1..65519 (the
 *        IDs from 0xFFF0 are reserved, as SET > DV My Station's unit IDs).
 *   M17  M17 specification (m17project.org): the CAN, 4 bits, 0..15; the
 *        destination, a callsign of up to 9 characters (A-Z 0-9 - / .),
 *        base-40 coded, or ALL (the broadcast address).
 * D-STAR's route (UR, RPT1, RPT2) is MENU > DV > CS's and DR's (app/dv_cs.h,
 * app/dr.h), checked before keying there; nothing of D-STAR is here. */
#ifndef DV_TX_H
#define DV_TX_H

#include <stdint.h>

struct settings;

enum { DVTX_DMR, DVTX_YSF, DVTX_P25, DVTX_NXDN, DVTX_M17, DVTX_N };

/* -- The bench switches: ONE LINE PER MODE. All 1 since the
 * release candidate (Bruce, 2026-12-25). 0: a PTT sends the fixed
 * values below whatever is saved, unless the USB console's "dvtx unlock
 * NAME" (not saved, for the bench) unlocked the mode. Set 1 only after
 * that mode's bench check in docs/TX_STATUS.md passed on the radio (low
 * power, dummy load, the SDR, a second radio decoding the call). */
#ifndef DV_TX_BENCH_DMR
#define DV_TX_BENCH_DMR  1
#endif
#ifndef DV_TX_BENCH_YSF
#define DV_TX_BENCH_YSF  1
#endif
#ifndef DV_TX_BENCH_P25
#define DV_TX_BENCH_P25  1
#endif
#ifndef DV_TX_BENCH_NXDN
#define DV_TX_BENCH_NXDN 1
#endif
#ifndef DV_TX_BENCH_M17
#define DV_TX_BENCH_M17  1
#endif

/* what upstream always sent (src/modes before these settings) */
#define DV_TX_DMR_TG_FIXED    91
#define DV_TX_DMR_CC_FIXED    1
#define DV_TX_YSF_DGID_FIXED  0
#define DV_TX_P25_NAC_FIXED   0x293
#define DV_TX_P25_TG_FIXED    1
#define DV_TX_NXDN_RAN_FIXED  1
#define DV_TX_NXDN_GRP_FIXED  1
#define DV_TX_M17_CAN_FIXED   0

/* the ranges */
#define DV_TX_DMR_ID_MAX   16776415u
#define DV_TX_DMR_CC_MAX   15
#define DV_TX_YSF_DGID_MAX 99
#define DV_TX_YSF_DST_LEN  10
#define DV_TX_P25_NAC_MAX  0xFFF
#define DV_TX_P25_TG_MAX   0xFFFF
#define DV_TX_NXDN_RAN_MAX 63
#define DV_TX_NXDN_GRP_MAX 65519
#define DV_TX_M17_CAN_MAX  15
#define DV_TX_M17_DST_LEN  9

enum dv_tx_field {
    DVTX_F_DMR_TG, DVTX_F_DMR_CONTACT, DVTX_F_DMR_CC,
    DVTX_F_YSF_DGID, DVTX_F_YSF_DST,
    DVTX_F_P25_NAC, DVTX_F_P25_TG,
    DVTX_F_NXDN_RAN, DVTX_F_NXDN_GRP,
    DVTX_F_M17_CAN, DVTX_F_M17_DST,
    DVTX_F_N
};

struct dv_tx_cfg {
    uint32_t dmr_tg;                    /* group call to it */
    uint32_t dmr_contact;               /* 0 none: the group call; else a private call to it */
    uint16_t p25_nac, p25_tg, nxdn_grp;
    uint8_t dmr_cc, ysf_dgid, nxdn_ran, m17_can;
    char ysf_dst[DV_TX_YSF_DST_LEN + 1];        /* "" ALL */
    char m17_dst[DV_TX_M17_DST_LEN + 1];        /* "" ALL */
};

/* the fixed values (all "" destinations: ALL) */
void dv_tx_fixed(struct dv_tx_cfg *c);
/* the saved choice, each field checked: one not saved (a file from before
 * these settings, a reset: 0) or out of its range is the fixed value */
void dv_tx_load(struct dv_tx_cfg *c, const struct settings *s);
void dv_tx_store(const struct dv_tx_cfg *c, struct settings *s);

/* the mode a field belongs to (DVTX_*), -1 none */
int dv_tx_field_mode(int f);
/* 1 if @f is a text field (a destination callsign) */
int dv_tx_field_text(int f);
/* a number field's value, and its change: 0 done, -1 out of range (or not
 * a number field), nothing changed */
uint32_t dv_tx_get(const struct dv_tx_cfg *c, int f);
int dv_tx_set(struct dv_tx_cfg *c, int f, uint32_t v);
int dv_tx_ok(int f, uint32_t v);
/* a text field's: @text "" or "ALL" (any case) for ALL; else checked and
 * kept in capitals. 0 done, -1 refused, nothing changed */
int dv_tx_set_text(struct dv_tx_cfg *c, int f, const char *text);
/* what the operator typed for @f into *@v: digits, or for the NAC hex
 * digits (0-9 A-F, any case); 0, or -1 not a number or out of range */
int dv_tx_parse(int f, const char *text, uint32_t *v);
/* the value as shown: "91", "293" (the NAC in hex), "ALL", "-" (no
 * contact) */
void dv_tx_text(const struct dv_tx_cfg *c, int f, char *out, int size);

/* -- the locks (any task reads; the console unlocks) */
const char *dv_tx_mode_name(int mode);  /* "dmr" .. "m17"; "" none */
int dv_tx_mode_of(const char *name);    /* -1 none */
/* 1: @mode sends the fixed values (its bench switch 0 and not unlocked);
 * an unknown mode: 1 */
int dv_tx_locked(int mode);
/* @on 1 unlocks, only when @allowed (the caller's tx_guard_console_ok:
 * the USB console); 0 locks, from anywhere. 0 done, -1 refused. Not
 * saved: locked again at every start. */
int dv_tx_unlock(int mode, int on, int allowed);
void dv_tx_lock_all(void);              /* the power-on state; the tests' fresh start */

/* What a PTT sends now in @mode (the modes' tx_start, the voc task): the
 * saved choice of @s if the mode is unlocked, else the fixed values */
void dv_tx_effective(int mode, const struct settings *s, struct dv_tx_cfg *out);

/* What a call in radio mode @rmode (radio.h RADIO_*) with @c says who it is
 * for, as one number: the colour code and the talk group or contact, the
 * DG-ID, the NAC and talk group, the RAN and group, the CAN and
 * destination. Equal: the same call. 0 for a mode without them;
 * DV_TX_ID_NONE never comes back (a channel the radio cannot send as). */
#define DV_TX_ID_NONE 1u
uint32_t dv_tx_id(int rmode, const struct dv_tx_cfg *c);
/* a radio mode's DVTX_*; -1 none */
int dv_tx_of_radio(int rmode);
/* the id of what a PTT in @rmode sends now (dv_tx_effective) */
uint32_t dv_tx_sends(int rmode, const struct settings *s);

#endif
