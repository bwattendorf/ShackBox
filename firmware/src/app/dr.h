/* D-STAR DR mode (MENU > DV > DR, dr_ui.c): the parts with no
 * screen, card or OS, so the host tests run them (tests/test_dr.c).
 *
 * The route a D-STAR call carries (UR, RPT1, RPT2) is MENU > DV > CS's three
 * saved fields (settings dv_ur, dv_r1, dv_r2; dv_cs.h): the DR page only
 * sets them, from a FROM (DIRECT, or a repeater of the list) and a TO
 * (CQ, a far repeater, a station, a reflector command), with the
 * library's route rules (shackbox_dstar.h sbx_dstar_route). The D-STAR
 * transmitter (modes/dstar.c) builds its radio header from them
 * (dr_header, the library's sbx_dstar_header).
 *
 * Transmit: nothing here keys. The mic's PTT keys as before, through
 * radio.c tx_poll and tx_guard (Transmit OFF refuses first, the power
 * ceiling, the SWR trip, the time-out timer and the heartbeat hold). What
 * this adds is one more refusal, before tx_guard's band plan
 * (menu_ui_tx_missing, radio_tx_check): a call through a repeater is
 * refused unless the DR page (a memory, a code plug) chose that repeater,
 * the radio is on its output, and the key-up would transmit exactly on its
 * input (radio.c radio_tx_freq: DUP and the offset, which USE sets, SPLIT,
 * dTX). A repeater with an input offset is locked, DR_DUP_TX_BENCHED,
 * until its bench check (#264, docs/DR.md). */
#ifndef DR_H
#define DR_H

#include <stdint.h>

#define DR_FIELD 8                      /* UR, RPT1, RPT2: 8 characters */

/* The header's routing fields from the settings' saved fields (8 bytes
 * each, byte 0 NUL when not set): UR as saved, else "CQCQCQ"; RPT1 and
 * RPT2 "DIRECT" when R1 is not set; else R1, and R2 as saved or R1's
 * call with G in position 8. Each out is 9 bytes, space padded. */
void dr_fields(const char *ur_saved, const char *r1_saved, const char *r2_saved, char ur[9], char rpt1[9],
               char rpt2[9]);
/* the route those make as one number, never 0 or 1: what a D-STAR call
 * would send now, held against a code plug channel's (tx_guard.h
 * tx_guard_cp_sends) */
uint32_t dr_id(const char *ur_saved, const char *r1_saved, const char *r2_saved);
/* 1 if @rpt1 (8 characters) is "DIRECT" (simplex) */
int dr_direct(const char *rpt1);

/* "N0RPT  B" into its call ("N0RPT", NUL ended, @call 9 bytes) and module
 * letter; 0 if it is not a repeater field (DIRECT, no module letter, no
 * call) */
int dr_split(const char *rpt1, char call[9], int *module);
/* a reflector as typed ("REF001C", "XRF012 A", "dcs001b") into its name
 * ("REF001", 9 bytes) and module ('C'); 0 if not one: 3..6 letters and
 * digits, then a module letter A..Z (a space between allowed) */
int dr_reflector(const char *typed, char name[9], int *module);

/* The repeater the DR page (or a code plug pick, cp_tune.c) chose (RAM
 * only: none at power-on), for dr_tx_block. @offset_hz: input minus
 * output, from the list. dr_access_get: the one chosen now, for
 * dr_access_put to put back. All the GUI task's, or the remote task's
 * while a failed pick is put back. */
struct dr_access {
    int set;
    char rpt1[9];
    uint32_t out_hz;
    int32_t offset_hz;
};
void dr_access_set(const char *rpt1, uint32_t out_hz, int32_t offset_hz);
void dr_access_clear(void);
void dr_access_get(struct dr_access *a);
void dr_access_put(const struct dr_access *a);

/* Why a D-STAR call with RPT1 @rpt1 at @hz may not be sent, DR_TX_OK if
 * it may (as far as the route goes; tx_guard decides the rest). */
enum {
    DR_TX_OK,
    DR_TX_NOT_CHOSEN,                   /* a repeater not chosen on the DR page: its offset unknown */
    DR_TX_DUPLEX,                       /* the repeater listens on another frequency: locked */
    DR_TX_OFF_FREQ,                     /* the radio is not on the chosen repeater's frequency */
    DR_TX_SHIFT,                        /* it would not transmit on the repeater's input */
    DR_TX_NO_HEADER,                    /* (dr_ui.c, not dr_tx_block) the library makes no header of it */
};
/* @hz the radio's, @tx_hz where it would transmit */
int dr_tx_block(const char *rpt1, uint32_t hz, uint32_t tx_hz);

/* A repeater with an input offset, 1 only after the bench check in
 * docs/DR.md; until then the USB console's "dvtx unlock rpt" (not saved) */
#ifndef DR_DUP_TX_BENCHED
#define DR_DUP_TX_BENCHED 0
#endif
int dr_dup_locked(void);
/* @on 1 unlocks when @allowed; 0 locks. 0 done, -1 refused */
int dr_dup_unlock(int on, int allowed);

#endif
