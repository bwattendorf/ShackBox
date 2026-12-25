/* The paddle for the trainer: see kit_paddle.h */
#include "kit_paddle.h"
#include "morse_play.h"
#include "play_tx.h"
#include "radio.h"

void kit_paddle_tick(void)
{
    if (morse_play_practice())
        radio_key_poll();
    morse_play_tick();
}

void kit_paddle_poll(void)
{
    play_poll();                        /* the sound line to the DSP, as main.c's loop */
    morse_play_poll();
}
