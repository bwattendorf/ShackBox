/* DMR through a repeater: the wake-up burst, the repeater's slot clock and
 * whether we may send (dmr_rpt.c). Written from ETSI TS 102 361-1 V2.5.1 and
 * 361-2 V2.4.1. Decides only: it keys nothing, and nothing calls it yet (the
 * carrier must first go off between our bursts: firmware/docs/DMR_REPEATER.md).
 * No OS, no hardware. Times are samples at 24 kHz and may wrap. */
#ifndef DMR_RPT_H
#define DMR_RPT_H
#include <stdint.h>

/* The wake-up's base station address: the standard names no value and lets
 * a repeater check it; all ones, "every station". To be tried. */
#define DMR_RPT_BS_ADDRESS 0xFFFFFFu
#define DMR_RPT_MS(x)   ((uint32_t)(x) * 24u)
#define DMR_RPT_SLOT    DMR_RPT_MS(30)          /* a timeslot */
#define DMR_RPT_WAKES   2                       /* N_Wakeup (F.2: suggested 2) */
#define DMR_RPT_T_SYNC  DMR_RPT_MS(360)         /* T_SyncWu, its maximum (F.1) */
#define DMR_RPT_T_CC    DMR_RPT_MS(720)         /* T_TxCCSlot, its maximum */
#define DMR_RPT_T_IDLE  DMR_RPT_MS(540)         /* T_IdleSrch, its maximum */
#define DMR_RPT_FRESH   DMR_RPT_MS(180)         /* older than this, a burst no longer counts */

enum dmr_rpt_state {
    DMR_RPT_OFF,
    DMR_RPT_LISTEN,             /* is the repeater on the air already? */
    DMR_RPT_WAKE,               /* a wake-up burst is to be sent, or is being sent */
    DMR_RPT_WAIT,               /* sent: waiting for the repeater */
    DMR_RPT_QUALIFY,            /* heard: colour code, slots, our slot free? */
    DMR_RPT_GO,                 /* granted: send in our slot (dmr_rpt_slot()) */
    /* refused; nothing is sent */
    DMR_RPT_NO_ANSWER,          /* the wake-ups brought no repeater */
    DMR_RPT_OTHER_CC,           /* a repeater with another colour code */
    DMR_RPT_BUSY,               /* our timeslot is in use */
    DMR_RPT_NOT_DMR,            /* a signal, but no repeater's DMR */
    DMR_RPT_UNCLEAR             /* heard, but its slots not read in time */
};

struct dmr_rpt {
    int state;
    uint8_t cc, ts;             /* wanted: colour code; timeslot 0 or 1 */
    uint8_t wakes;              /* wake-up bursts sent */
    uint32_t since;             /* the state's start */
    /* the outbound signal */
    int heard;                  /* a burst was received */
    uint32_t last;              /* the last burst's start */
    int agree;                  /* bursts in a row that fit one slot clock */
    uint32_t t0;                /* the start of an outbound burst of timeslot 1 */
    int rx_cc;                  /* its colour code, -1 not yet */
    int at;                     /* our inbound slot: 0 idle, 1 busy, -1 not known */
    uint32_t at_t;
};

/* The 12 information bytes of a BS_Dwn_Act CSBK (361-2 table 7.5a), for
 * dmr_burst_data() with DMR_DT_CSBK and DMR_SYNC_MS_DATA */
void dmr_rpt_wake_make(uint8_t out[12], uint32_t bs, uint32_t src);

/* A key-up on a repeater channel at @now: @ts 0 or 1. What was heard before
 * stays (dmr_rpt_forget() on a new frequency). */
void dmr_rpt_begin(struct dmr_rpt *r, uint8_t cc, uint8_t ts, uint32_t now);
void dmr_rpt_forget(struct dmr_rpt *r);
/* A burst of a repeater (its own sync's time line), keyed up or not:
 * @t the start of its 132 symbols, @tact 1 its CACH's TACT was read (dmr_tact():
 * @at, @tc), @cc its colour code or -1 */
void dmr_rpt_burst(struct dmr_rpt *r, uint32_t t, int tact, uint8_t at, uint8_t tc, int cc);
/* Often, and before each burst; @carrier: a signal is on the channel. The state */
int dmr_rpt_step(struct dmr_rpt *r, uint32_t now, int carrier);
/* The wake-up burst's last symbol went out at @now (state DMR_RPT_WAKE) */
void dmr_rpt_wake_sent(struct dmr_rpt *r, uint32_t now);
/* PTT up, or Transmit off: at once */
void dmr_rpt_end(struct dmr_rpt *r);
/* The start of the 132 symbols of our next burst, at @from or later, as heard
 * at the antenna; only in DMR_RPT_GO (else 0 is returned and *@t is not set) */
int dmr_rpt_slot(const struct dmr_rpt *r, uint32_t from, uint32_t *t);

#endif
