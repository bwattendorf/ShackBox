/* SET > DV Set's receive side (dv_set.c): what the D-STAR receiver
 * (modes/dstar.c) and the RX HISTORY (call_log.c) do with the settings,
 * and the pages' tests of a call. No OS, no hardware: host tested
 * (tests/test_dv_set.c).
 *
 * Digital squelch, CSQL (call sign squelch): a call is heard only when
 * its header's UR is our call (SET > My Station), as the Icom manuals
 * describe it; a call with the BK (break-in) or EMR (emergency) flag is
 * heard whatever its UR. The flags are flag byte 1's bits of the radio
 * header in JARL's D-STAR standard: bit 5 interruption (BK), bit 3
 * emergency (EMR). Code squelch (a 2-digit code) is not here: where the
 * code travels in a call is not confirmed.
 *
 * Nothing here transmits. */
#ifndef DV_SET_H
#define DV_SET_H

#include <stdint.h>
#include "call_log.h"

#define DV_FLAG_BK  0x20                /* flag 1: interruption (break-in) */
#define DV_FLAG_EMR 0x08                /* flag 1: emergency */
#define DV_CALL_LEN 8                   /* a D-STAR callsign field */

enum { DV_DSQL_OFF, DV_DSQL_CSQL, DV_DSQL_N };
enum { DV_REPLY_OFF, DV_REPLY_ON, DV_REPLY_VOICE, DV_REPLY_POS, DV_REPLY_N };

/* 1 if @ur (a header's UR, trailing spaces ignored) is @my: our call as
 * SET > My Station keeps it, or either side of its '/' ("N0CALL/P" is
 * N0CALL), case ignored. 0 if either is empty or NULL, or longer than a
 * callsign field. */
int dv_to_me(const char *ur, const char *my);

/* the digital squelch: 1 if a call with @ur and flag byte 1 @flag1 is
 * heard with @dsql (DV_DSQL_*; another value: as OFF) and our call @my */
int dv_sql_open(int dsql, const char *ur, const char *my, int flag1);

/* 1 if @a and @b are calls of the same caller in the same mode: the
 * callsign sent (D-STAR, YSF, M17; trailing spaces and case ignored), or
 * the source ID (DMR, P25, NXDN). 0 when either has neither. */
int dv_same_caller(const struct call_entry *a, const struct call_entry *b);

/* MENU > DV > DV A-RPLY: 1 if @e is a D-STAR call addressed to us (its UR is
 * @my, dv_to_me): one auto reply would have answered */
int dv_reply_due(const struct call_entry *e, const char *my);

/* RX HISTORY, latest only: @e's caller's entries out of @list (@n of
 * them), the others kept in order; the new count */
int dv_keep_latest(struct call_entry *list, int n, const struct call_entry *e);

/* SET > DV Repeater Monitor Set: the repeater's input, @shift
 * (dv_rpt_shift_khz[]'s index; another: the first) from its output @hz;
 * 0 if below 0 Hz or over 4 GHz */
#define DV_RPT_SHIFTS 6
extern const int dv_rpt_shift_khz[DV_RPT_SHIFTS];      /* -600, +600, -1600, +1600, -5000, +5000 */
uint32_t dv_rpt_input(uint32_t hz, int shift);

/* What the receiver works with: set by the GUI task (dv_set_apply), read
 * by the D-STAR receiver's task (dv_set_read). seq is odd while it is
 * being changed (one core: the reader tries again). */
struct dv_rx_cfg {
    volatile uint32_t seq;
    volatile uint8_t dsql;
    volatile char my[16];               /* SET > My Station's call, as kept */
};
extern struct dv_rx_cfg dv_rx_cfg;
void dv_set_apply(int dsql, const char *my);
/* the settings now: *dsql, our call into @my (16 bytes) */
void dv_set_read(int *dsql, char my[16]);

/* What the D-STAR receiver saw, for SET > DV Set's page (its task writes,
 * the GUI reads) */
struct dv_rx_seen {
    volatile uint32_t headers;          /* headers with a good P_FCS (and resent ones) */
    volatile uint8_t flag1;             /* the last one's flag byte 1 */
    volatile uint32_t bk, emr;          /* calls with the BK, EMR flag */
    volatile uint32_t muted_calls;      /* calls the squelch kept quiet */
    volatile uint32_t muted_frames;     /* their voice frames not played */
};
extern struct dv_rx_seen dv_rx_seen;

#endif
