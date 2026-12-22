/* FREEDV.BIN's modem task (fdv_run.c): VA3BPF's FreeDV mode (modes/fdv.c,
 * dv_fdv) on the SHARC's samples, as APP.BIN's voc task runs the modes on
 * the ARM (app/voc_cmd.c link_run), for this one mode.
 *
 * It receives while the radio is in RADIO_FDV, and plays the speech. It
 * never keys the radio: a transmission is the operator's PTT, which
 * radio.c asks tx_guard for (TXG_SRC_MIC, BT, KEY) as in ShackBox, and
 * which tx_guard refuses while Transmit is OFF and while FreeDV is
 * bench-locked (tx_guard_fdv_locked: GEN_TX_BENCH_FDV 0, "gen_tx unlock
 * freedv" from the USB console only). While the SHARC transmits it sends
 * the microphone; this task gives back the modem's audio (play_tx_put)
 * and holds the transmitter for the modem's last frame (radio_tx_hold),
 * as the voc task does. */
#ifndef FDV_RUN_H
#define FDV_RUN_H
#include <stdint.h>

/* words: 32 KB, as the voc task's. stack_depth.py (src/Makefile) bounds
 * the task without the frames codec2 sizes at run time (FDV_VLA there:
 * its variable-length arrays, sized by the mode's frame), so it wants
 * 16 KB left for those, not the usual 2 KB; the "fdv" console command
 * says the least the task ever had free (stack_free), to check on the
 * radio in each sub-mode, receiving and transmitting */
#define FDV_STACK 8192

struct fdv_run_stats {
    uint32_t rx, mic, lost;             /* samples in; lost: a ring was full */
    uint32_t tx_out;                    /* modem samples sent */
    uint32_t rx_busy, rx_max;           /* ticks: the receiver's time, total and most */
    int transmitting;
    uint32_t stack_free;                /* bytes: the least the task's stack ever had free */
};

void fdv_run_start(void);               /* before the scheduler: the task, the SHARC's hook */
void fdv_run_stop(void);                /* leaving: nothing more to the SHARC */
void fdv_run_get(struct fdv_run_stats *s);

#endif
