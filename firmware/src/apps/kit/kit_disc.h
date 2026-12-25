/* The FM discriminator for a receive-only app (kit_disc.c): what ShackBox's
 * vocoder task does for its receive-only pages, behind the same call
 * (app/voc_cmd.h voc_link_listen), so that a page moves without a change.
 *
 * While a listener is set every keying is refused (drivers/tx_guard.h
 * TXG_RX_PAGE), in every mode, whoever keys; refused first, then the
 * listener, and let go the other way round. Receive only: the transmit
 * audio is not looked at, nothing is sent and nothing holds the
 * transmitter. The app tunes to KIT_DISC_12K5 or KIT_DISC_6K25
 * (kit_radio.h) after it has set its listener. */
#ifndef KIT_DISC_H
#define KIT_DISC_H

#include <stdint.h>

#define KIT_DISC_STACK 8192             /* words, as ShackBox's vocoder task: the listener's rx_samples(),
                                         * a decoder and the voice's among them, runs on it */

int kit_disc_start(void);               /* app_def.start: the task; 0, or -1 no room */
uint32_t kit_disc_lost(void);           /* samples dropped: the ring full */
uint32_t kit_disc_stack_free(void);     /* bytes of the task's stack never used */

#endif
