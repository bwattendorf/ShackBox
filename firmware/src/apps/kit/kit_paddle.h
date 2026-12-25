/* The KEY jack's paddle for an app that practises with it (kit_paddle.c;
 * the Morse trainer, app/morse_play.h). NEVER TRANSMITS: the paddle is read
 * only while the trainer has it (morse_play_practice), and then
 * drivers/radio.c gives it to the trainer and the radio's keyer gets
 * nothing, so BK-IN cannot ask for a transmission. While it does not, the
 * paddle is not read at all: an app has no CW keyer. */
#ifndef KIT_PADDLE_H
#define KIT_PADDLE_H

void kit_paddle_tick(void);             /* app_def.radio_tick: every 2 ms */
void kit_paddle_poll(void);             /* app_def.radio_poll: every 10 ms, the side tone fed */

#endif
