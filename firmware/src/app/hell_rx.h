/* Hellschreiber receive on the radio (hell_rx.c): the receive audio (the
 * DSP's 16 kHz remote-audio feed, by the kit: kit_radio.h) taken to
 * 8 kHz (its own dig_half) and given to the modes library's Hell picture
 * receiver (include/shackbox_hellt.h: Feld Hell or FSK Hell, columns of 14
 * grey slots at 17.5 a second, its own clock), in a task of its own, "hell", one over the idle
 * task, made when the page asks (nothing at power-on) and ended when it
 * closes (hell_rx_off: its stack back to the heap). The columns wait in a small queue for the page to draw.
 *
 * The audio is what the speaker gets before its volume: the squelch must be
 * open, the radio in USB or LSB. Receive only: nothing here keys or
 * transmits. */
#ifndef HELL_RX_H
#define HELL_RX_H

#include <stdint.h>

/* Feld Hell (one keyed tone); FSK Hell with ink on the tone and blank
 * HELL_FSK_SHIFT above it (IZ8BLY's FSK-Hell: 980 ink, 1225 blank), or
 * below it (HELL_FSKR) */
enum { HELL_OFF, HELL_FELD, HELL_FSK, HELL_FSKR };

#define HELL_FSK_SHIFT 245              /* Hz between ink and blank */

#define HELL_RATE 8000                  /* the receiver's audio */

void hell_rx_sample(int16_t s);         /* the radio task: a sample of the feed */
/* the gui task: start (or retune) the receiver, @mode HELL_FELD, HELL_FSK
 * or HELL_FSKR, the (ink) tone at @tone_hz; the queue emptied */
void hell_rx_start(int mode, int tone_hz);
void hell_rx_off(void);
void hell_rx_slip(void);                /* where a column starts: a slot on */
/* auto: the column's start and the sender's clock followed from the text
 * (the blank band between lines kept at the column's edge). Off keeps the
 * clock auto found. Kept across starts. */
void hell_rx_auto(int on);

/* columns received, oldest first: at most @max, HELL_ROWS (14) bytes each
 * in @out, top first. Returns how many. */
int hell_rx_cols(uint8_t *out, int max);

struct hell_rx_status {
    int mode;                           /* HELL_*, as the task has it */
    int tone;                           /* Hz, as the receiver has it */
    int signal;                         /* the receiver hears a tone over the noise */
    int bad;                            /* the receiver refused the settings */
    int locked;                         /* auto is following text */
    int clock_ppm;                      /* the receiver's clock against nominal */
    int no_mem;                         /* the task not made: not the room in the heap */
    uint32_t lost;                      /* audio dropped: the task fell behind, samples */
    uint32_t cols_lost;                 /* columns dropped (the library's ring, or the page's queue) */
    uint32_t stack_free;                /* the task's stack never used, bytes */
};
void hell_rx_status(struct hell_rx_status *out);
/* the newest @n samples of the 8 kHz audio (n <= 1024), oldest first */
void hell_rx_audio(int16_t *out, int n);

#endif
