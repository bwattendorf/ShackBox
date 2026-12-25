/* The task that runs Olivia's receiver (app/olivia_rx.h) in OLIVIA.BIN, as
 * ShackBox's ft8 task did: the kit's 16 kHz receive audio (kit_radio.h)
 * while the page is open, taken to 12 kHz (shackbox_audio.h). Receive
 * only. */
#ifndef OLIVIA_RUN_H
#define OLIVIA_RUN_H

#include <stdint.h>

int olivia_run_start(void);             /* app_def.start: the task; 0, or -1 no room */
uint32_t olivia_run_stack_free(void);   /* bytes of its stack never used */

#endif
