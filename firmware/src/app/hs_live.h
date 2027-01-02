/* DV GW > LIVE (hs_live_ui.c), the part with no screen in it: what its mode
 * key RADIO / TERMINAL / HOTSPOT shows and sets, what HOTSPOT needs before
 * it may be started there, and the calls of every network in one list.
 * Pure: tests/test_hs_live.c.
 *
 * The key has no state of its own: it shows what LINK, TERM, RELAY and RF
 * TX are, and sets those, as the DV GW page and its SETUP do.
 *
 *   RADIO      LINK off, TERM off, RELAY and RF TX off
 *   TERMINAL   LINK on, TERM on, RELAY and RF TX off: nothing on the air
 *   HOTSPOT    LINK on, TERM off, RELAY and RF TX on
 *
 * Only the operator's START (hsl_need says nothing is missing) turns RELAY
 * and RF TX on, and for as long as LINK stays on: a flag in RAM
 * (hotspot_live_start), nothing saved. The other two turn them off, SETUP's
 * saved ones too. So no LINK turned on later, here, by another page or after
 * a power-on, puts calls on the air unasked. Everything that
 * decides at a key-up (hs_air.h, radio.c, tx_guard) is as it was. */
#ifndef HS_LIVE_H
#define HS_LIVE_H

#include "hotspot.h"
#include "hs_core.h"
#include "settings.h"

/* HSL_OTHER: the switches set by hand in another way (RELAY without RF TX,
 * LINK alone ...): none of the three is lit */
enum hsl_mode { HSL_RADIO, HSL_TERMINAL, HSL_HOTSPOT, HSL_OTHER };
/* @live: hotspot_live_on(), START's */
int hsl_on(const struct settings *s, int live, int which);     /* @which HS_LIVE_RELAY or _RF_TX: on, START's or saved (1 alone is ON) */
int hsl_mode_of(const struct settings *s, int live, int link_on, int term_on);
/* SETUP's RELAY and RF TX off; 1 something changed. Nothing here sets them on */
int hsl_air_off(struct settings *s);

/* what START needs, the first thing missing */
enum hsl_need {
    HSL_OK,
    HSL_N_TASK,                         /* the hotspot's task did not start (no memory) */
    HSL_N_SCOUT,                        /* Scout has the receiver (hotspot_link refuses) */
    HSL_N_PTT,                          /* AllStarLink or EchoLink is on */
    HSL_N_CALL,                         /* no call sign: no link */
    HSL_N_ROUTE,                        /* hs_route_net says no: *@sub HSW_* (the bench lock too) */
    HSL_N_TX_OFF,                       /* SET > Function > Transmit OFF */
    HSL_N_FREQ,                         /* no hotspot FREQ */
    HSL_N_BAND,                         /* the band plan or the licence class has FREQ shut: *@sub TXG_* */
    HSL_N_ID,                           /* no call or ID of ours for TX MODE: *@sub HSM_* */
    HSL_N_TUNE,                         /* the radio can not go there in that mode */
};
struct hsl_radio {
    uint8_t enabled;                    /* tx_guard_enabled() is TXG_ENABLE_ON */
    uint8_t unlocked, fm_unlocked;      /* hotspot_tx.h */
    uint8_t started, scout, ptt_taken, call_ok;
    uint8_t lacks;                      /* hs_air_lacks() */
    uint8_t n96;                        /* the radio is in NXDN96: NXDN stays so */
    int (*takes)(int radio_mode, uint32_t hz);      /* radio_mode_ok and radio_can_tune */
    int (*shut)(int radio_mode, uint32_t hz);       /* tx_guard's word on the frequency: 0, or TXG_* */
};
int hsl_need(const struct settings *s, const struct hsl_radio *r, int *sub);
/* TX MODE as radio.h's RADIO_* (FM: FM OUT) */
int hsl_radio_mode(const struct settings *s, int n96);
/* what START's question shows, a line each (hsl_line): the network with its
 * talk group or module and its server; FREQ; TX MODE; POWER; TIME OUT. START
 * is for these alone: made again when it is touched, and another text refuses
 * it. Never the password */
#define HSL_ASKED 136
enum { HSL_A_NET, HSL_A_FREQ, HSL_A_MODE, HSL_A_POWER, HSL_A_TOT };
void hsl_asked(const struct settings *s, char *out, int size);

/* ------------------------------------------------------------ the calls */
#define HSL_ROWS 7                      /* the one shown large, and the last ones */
enum { HSL_P_NONE, HSL_P_PREFIX, HSL_P_OWN };

struct hsl_row {
    char call[HS_CALL_LEN];             /* "" an ID alone */
    char name[HS_NAME_LEN];
    char to[HS_ROOM_LEN + 4];           /* "TG 91", "ALL", "CQCQCQ" */
    uint32_t id;                        /* DMR, P25, NXDN; 0 none */
    uint32_t start_s, last_s;           /* uptime, s */
    int32_t lat_e6, lon_e6;             /* with placed */
    uint8_t placed;                     /* HSL_P_*: PREFIX the country's or district's middle */
    uint8_t mode, active, side;         /* HSM_*; on now; HS_SIDE_* */
};
/* the heard list's and D-STAR's (hs_status) calls together: who is on now,
 * then the newest first; how many, @max at most */
int hsl_rows(const struct hs_heard_list *l, const struct hs_status *s, struct hsl_row *out, int max);
/* @r is the same station as @q */
int hsl_same(const struct hsl_row *r, const struct hsl_row *q);
/* "0:42" how long it talks or talked; "9 s", "5 m", "2 h" since its end */
void hsl_talk_text(const struct hsl_row *r, uint32_t now_s, char *out, int size);
void hsl_ago_text(const struct hsl_row *r, uint32_t now_s, char *out, int size);
/* line @i of a text of several (STR_HSL_TEXTS: one text, as ShackBox's own
 * table is nearly full) into @out */
const char *hsl_line(const char *t, int i, char *out, int size);

#endif
