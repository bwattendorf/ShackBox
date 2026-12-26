/* The radio's start on the FPGA design chosen (SET > Function > FPGA), for
 * ShackBox (app/main.c) and the card apps (apps/kit/app_kit.c) alike. */
#ifndef FPGA_START_H
#define FPGA_START_H

#include "dsp.h"

/* After dsp_files_wait, which gave @stock and @prog. Open705's FPGA
 * (FPGATEST.BIN) when @choice says so and it is on the card, else stock's;
 * and stock's if ours does not start: the radio always comes up (with
 * FPGATEST.BIN read, @stock is 0: stock's from the image flash).
 * Transmit is refused on ours until the operator allows it (tx_guard.h
 * TXG_TEST_FPGA), set before the radio starts; but for the release's own
 * design, known by the hash of the image loaded (fpga_choice.h).
 * All of it (radio_fpga_ours, tx_guard, @note) follows the design the FPGA
 * really took (dsp_start's @given): ours not taken and the flash's running
 * is stock's, no more and no less. @carried: the hand-over's transmit state
 * for a card app, 0 for ShackBox. *@note: for the operator, 0 none.
 * dsp_start's answer. */
int fpga_start(int choice, const struct dsp_image *stock, const struct dsp_image *prog, int carried,
               const char **note);

#endif
