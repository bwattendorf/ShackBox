/* The app kit's transmit signal (kit_tx.c): the task that runs, in an app,
 * the modes on the shared transmit path's FREQ carrier (app/gen_tx.h), as
 * ShackBox's vocoder task (app/voc_cmd.c) does there. Without it such a
 * mode asks for the transmitter and sends no tones: JS8.BIN had none.
 *
 * It decides nothing about transmitting. gen_tx asks (radio_tx_ask) and
 * tx_guard says yes or no, as in ShackBox; while the radio is keyed for
 * gen_tx's mode, the DSP's transmit audio comes and this task answers it
 * with the mode's frequency. It holds the transmitter on (radio_tx_hold)
 * only for the end of the signal, lets go as soon as the mode is over or
 * gone, and never asks for a transmission, a power or Transmit ON
 * (tests/test_kit_tx.c). An app that sends calls kit_tx_start() at its
 * start; one that does not links nothing of this. */
#ifndef KIT_TX_H
#define KIT_TX_H

#include <stdint.h>

#define KIT_TX_STACK 8192               /* words, from the app's heap: a mode's start() may build its encoder on it */

int kit_tx_start(void);                 /* app_def.start: 0, or -1 no room */
/* the radio's task, every pass (app_def.radio_poll): the sound line to the DSP */
void kit_tx_poll(void);

struct kit_tx_stats {
    uint32_t mic, lost, out;            /* transmit audio in, dropped (the ring full); samples sent */
    uint32_t stack_free;                /* bytes of the task's stack never used */
    int sending;
};
void kit_tx_stats(struct kit_tx_stats *s);

#endif
