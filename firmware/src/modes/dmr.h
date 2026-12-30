/* DMR on the ARM (dmr.c): receiver and transmitter, the mode dv_dmr
 * (modes.h). */
#ifndef DMR_H
#define DMR_H
#include <stdint.h>

enum { DMR_RPT_UNKNOWN, DMR_RPT_FREE, DMR_RPT_USED };

struct dmr_stats {
    uint32_t syncs, bursts, lost, headers, voice, bad_emb, calls;
    int32_t last_mse;                   /* the last voice burst's (Q8, level^2) */
    uint32_t tx_starts, tx_bursts, underruns;
    int tx_peak;
    /* a repeater's signal (its own syncs), for SET > DV Modes > DMR. Listening
     * only: whether one is on the air here, never whether it hears us */
    uint32_t rpt_bursts, direct_bursts; /* the syncs of repeaters, and of radios */
    uint8_t rpt_cc1;                    /* its colour code + 1; 0 not yet */
    uint8_t rpt_use[2];                 /* each timeslot: DMR_RPT_* */
};
extern struct dmr_stats dmr_stats;

/* Through a repeater (dmr_rptx.h), on the clock of the words (drivers/
 * scope_rx.h scope_clock). Before rx_samples(): when the last sample given
 * came. After each batch of tx_sample()s was put: when the next one goes.
 * dmr_tx_on: for each of tx_sample()'s last samples, whether the carrier is
 * on. */
void dmr_rx_clock(uint32_t t_last);
void dmr_tx_clock(uint32_t t);
extern uint8_t dmr_tx_on[];

#endif
