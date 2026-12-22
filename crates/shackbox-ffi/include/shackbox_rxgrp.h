/* Receive group filters for ShackBox (shackbox-modes, crates/rxgrp and
 * crates/shackbox-ffi/src/rxgrp_if.rs): P25 talk-group and NXDN RAN/group
 * filters, and D-STAR DSQL call-sign squelch.
 *
 * The firmware's digital-voice receivers already decode each call's
 * destination; these functions decide whether a call is one the operator
 * wants to hear and give a short reason when it is held. Nothing here
 * touches a radio, audio samples or the network.
 *
 * Group / unit IDs are 32-bit so one type serves P25 (16-bit talk-groups,
 * 24-bit units) and NXDN (16-bit groups and units).
 *
 * The check functions return a reason code: 0 passes, a positive code is
 * held. sbx_rxgrp_reason() turns a code into a short string for the
 * screen.
 *
 * P25 / NXDN group rules:
 *   - a group (talk-group) call passes when ANY is on or the group is in
 *     the allowed list (up to SBX_RXGRP_MAX_GROUPS);
 *   - a private (individual) call passes only when it is addressed to our
 *     own radio ID; ANY never opens another radio's private call.
 * NXDN also has a RAN gate: with a wanted RAN set, a call whose RAN
 * differs is held (RXGRP_HELD_RAN) before the group is looked at. RAN 0
 * is a real RAN, not a wildcard; use a negative value for "any RAN".
 *
 * D-STAR DSQL (digital call-sign squelch): with DSQL on, the audio opens
 * only for a header whose UR CALL is addressed to our own call sign (and,
 * if set, for a CQ call); otherwise it is held (RXGRP_HELD_DSQL). With
 * DSQL off, every signal passes. Call-sign squelch keys on the header's
 * UR CALL; RPT1/RPT2/MY are in the header but do not gate the audio.
 * Matching ignores letter case and trailing spaces.
 *
 * Tested on host only; never on a radio. Integers and C strings only;
 * one task. */
#ifndef SHACKBOX_RXGRP_H
#define SHACKBOX_RXGRP_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_RXGRP_MAX_GROUPS 8
#define SBX_RXGRP_NXDN_RAN_MAX 63

/* Reason codes. */
#define SBX_RXGRP_PASS        0
#define SBX_RXGRP_HELD_GROUP  1  /* group not in the allowed list        */
#define SBX_RXGRP_HELD_UNIT   2  /* private call, not for us             */
#define SBX_RXGRP_HELD_RAN    3  /* wrong NXDN RAN                       */
#define SBX_RXGRP_HELD_DSQL   4  /* D-STAR: not addressed to our call    */

/* ---- P25 talk-group filter ---- */
void    sbx_rxgrp_p25_reset(void);
void    sbx_rxgrp_p25_set_any(int on);
int     sbx_rxgrp_p25_add_group(uint32_t group); /* 1 added, 0 full/dup  */
int     sbx_rxgrp_p25_count(void);
int64_t sbx_rxgrp_p25_group(int i);              /* group, or -1         */
void    sbx_rxgrp_p25_set_our_id(int64_t id);    /* <0 clears            */
int     sbx_rxgrp_p25_check(int is_group, uint32_t id); /* reason code   */

/* ---- NXDN RAN / group filter ---- */
void    sbx_rxgrp_nxdn_reset(void);
void    sbx_rxgrp_nxdn_set_any(int on);
int     sbx_rxgrp_nxdn_add_group(uint32_t group);
int     sbx_rxgrp_nxdn_count(void);
int64_t sbx_rxgrp_nxdn_group(int i);
void    sbx_rxgrp_nxdn_set_our_id(int64_t id);
int     sbx_rxgrp_nxdn_set_ran(int ran);  /* <0 any, 0..63 set, >63 -> 0 */
int     sbx_rxgrp_nxdn_ran(void);         /* -1 for any                  */
int     sbx_rxgrp_nxdn_check(int ran, int is_group, uint32_t id);

/* ---- D-STAR DSQL (call-sign squelch) ---- */
void    sbx_rxgrp_dsql_reset(void);
void    sbx_rxgrp_dsql_set_on(int on);
void    sbx_rxgrp_dsql_set_open_on_cq(int on);
int     sbx_rxgrp_dsql_set_my(const char *call);   /* 1 ok, 0 bad call   */
int     sbx_rxgrp_dsql_check_ur(const char *ur);   /* reason code        */
/* Raw 41-byte D-STAR header: -1 on a bad/short header, else a reason. */
int     sbx_rxgrp_dsql_check_header(const uint8_t *h, int len);

/* A short, fixed reason for a code; "" for pass or an unknown code. */
const char *sbx_rxgrp_reason(int code);

#ifdef __cplusplus
}
#endif

#endif /* SHACKBOX_RXGRP_H */
