/* MENU > DIGITAL > MORSE's sound and keys (morse_play.c, docs/MORSE.md):
 * the Morse trainer's side tone on the SPEAKER, and the paddle and touch
 * keys read for it. NEVER TRANSMITS.
 *
 * The sound goes the way instant replay's does (replay.h): the DSP plays
 * the ARM's 48 kHz sound (drivers/play_tx.h) in place of the receive
 * audio (radio_replay_audio), at the AF gain, on the speaker or the
 * headset. That line is receive audio only; the DSP refuses it while
 * transmitting, and so does this file (it stops). Text is made into
 * sound by shackbox-modes' side tone (sbx_cw_sidetone_*, shackbox_cw.h),
 * which has no key line, PTT or tx_guard in it; the keyed tone (the
 * operator's paddle or touch keys, timed by the trainer's keyer in the
 * GUI task, morse_run.c) by a sine here.
 *
 * Practice (morse_play_open(1), while the page is open): the KEY jack's
 * paddle is read in every mode (radio.c radio_key_poll) and handed to
 * morse_play_paddle(), which keeps it for the trainer and gives the DSP's
 * keyer NOTHING (0): no side tone of upstream's keyer, no key envelope,
 * and no BK-IN request (radio.c asks for a transmission only for a paddle
 * it passed on). Closing the page gives the paddle back to the keyer.
 *
 * Tasks: the GUI task calls the "GUI" functions, the radio task (main.c
 * dsp_task) the others. The side tone's state (sbx_cw_sidetone_*) is the
 * radio task's alone; the trainer's (sbx_morse_*) the GUI task's alone
 * (each library part is single-task). Between them: a text mailbox, the
 * contacts (2 ms samples) and the keyed tone (1 ms steps), each a
 * one-writer one-reader ring. */
#ifndef MORSE_PLAY_H
#define MORSE_PLAY_H

#include <stdint.h>

#define MORSE_PLAY_RATE   48000         /* the sound line's rate */
#define MORSE_PLAY_TEXT   200           /* the longest text played at once */
#define MORSE_PLAY_RING   512           /* contacts / tone steps kept between the tasks */
#define MORSE_PLAY_LEVEL  1500          /* the peak per step of the volume setting (0..10) */

/* the side tone's settings, the trainer's (sbx_morse_get) */
struct morse_tone {
    int wpm, char_wpm;                  /* 5..60; char_wpm 0: wpm (no Farnsworth) */
    int weight;                         /* 25..75 */
    int extra_char, extra_word;         /* extra dits between characters, words */
    int pitch, volume, rise_ms;         /* Hz, 0..10, ms */
};

/* ---- the GUI task */
void morse_play_open(int on);           /* practice on (the page open) or off */
int morse_play_practice(void);
/* the settings for text queued from now on (and the keyed tone's pitch,
 * level and edges) */
void morse_play_set(const struct morse_tone *t);
/* @text queued to play (at most MORSE_PLAY_TEXT bytes): 0, or -1 while
 * the last text is not yet taken, or not practising */
int morse_play_text(const char *text);
void morse_play_stop(void);             /* the text dropped, the tone faded */
int morse_play_busy(void);              /* 1 while text is queued or sounding */
void morse_play_touch(int contacts);    /* the touch keys: bit 0 dit (or the key), bit 1 dah */
/* the contacts since the last call, a byte each 2 ms (bit 0 dit, bit 1
 * dah: the paddle's or the touch keys'), into @out: how many */
int morse_play_contacts(uint8_t *out, int max);
/* the keyed tone, a byte (0 off, 1 on) each 1 ms, after what was given before */
void morse_play_tone(const uint8_t *on, int n);
/* why there is no sound now, 0 if there may be (a tr() string id) */
int morse_play_refused(void);
/* The start-up greeting (app/startup_cw.h): @text played once with @t's
 * settings, on the same line, with the page closed (not practising): the
 * paddle is NOT taken from the DSP's keyer (morse_play_paddle passes it on
 * as ever). 0, or -1 while practising or a text is waiting. It ends when
 * played (the receive audio back), on morse_play_stop (any key, dial or
 * touch), on morse_play_cut (the PTT, the paddle) and once transmitting
 * (refused, not put off: it does not come back after). */
int morse_play_greet(const char *text, const struct morse_tone *t);
int morse_play_greeting(void);          /* 1 while the greeting is on */

/* ---- the radio task */
/* radio.c radio_key_poll: the paddle as wired, @raw (bit 0 dot, bit 1
 * dash), and as the DSP's keyer would get it, @p: @raw kept while
 * practising and 0 returned (the DSP's keyer sees nothing, so no BK-IN);
 * otherwise @p returned, as it was */
int morse_play_paddle(int raw, int p);
/* the operator's hand on the radio (main.c's radio loop: the PTT held,
 * radio_ptt_held; the paddle, morse_play_paddle): the start-up greeting
 * ends at once. Nothing else */
void morse_play_cut(void);
void morse_play_tick(void);             /* every 2 ms: the contacts sampled */
void morse_play_poll(void);             /* every 10 ms: the sound fed */

/* counters for the tests and the console */
struct morse_play_stats {
    uint32_t texts, texts_lost, samples, starts, ends, refusals, contacts_lost, tone_lost;
};
extern struct morse_play_stats morse_play_stats;

#endif
