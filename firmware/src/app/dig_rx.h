/* CW receive on the radio (dig_rx.c); RTTY, PSK and NAVTEX are card apps,
 * which answer the same calls with a decoder each on rxkit/dig_app.c. The
 * receive audio (the DSP's 16 kHz remote-audio feed, radio_audio_use) is
 * taken to 8 kHz (dig_half.c) and decoded by shackbox-modes' CW decoder
 * (include/shackbox_cw.h, linked from libshackbox_modes.a), in a task of
 * its own, "dig", one over the idle task, as "ft8", made by a start and
 * ended by DIG_OFF (its stack back to the heap). The page asks from the gui
 * task and the task does it.
 *
 * The audio is what the speaker gets before its volume: the squelch must
 * be open. Receive only: nothing here keys or transmits. */
#ifndef DIG_RX_H
#define DIG_RX_H

#include <stdint.h>
#include "shackbox_navtex.h"

enum { DIG_OFF, DIG_CW, DIG_RTTY, DIG_PSK, DIG_NAVTEX };

struct dig_rtty_cfg {
    int baud;                           /* sbx_rtty's code: 0 45.45, 1 50, 2 75 */
    int mark_hz, shift_hz;              /* audio Hz; space at mark + shift (- if reverse) */
    int reverse, usos;                  /* space below mark; unshift on space */
};

struct dig_psk_cfg {
    int mode;                           /* PSK_DEC_31, PSK_DEC_63 */
    int hz;                             /* the carrier, audio Hz: taken when @tune changes */
    unsigned tune;                      /* the page's count of its tunings */
    int afc;                            /* AFC on */
    int squelch;                        /* phase quality %, 0 open */
};

void dig_rx_sample(int16_t s);          /* the radio task: a sample of the feed */
/* the gui task: start (or retune) a decoder; DIG_OFF stops. The text is
 * kept across a retune, cleared when the mode changes. */
void dig_rx_cw(int pitch_hz);
void dig_rx_rtty(const struct dig_rtty_cfg *c);         /* only in its app, apps/rtty/rtty_dec.c */
/* PSK (only in its app, apps/psk/psk_run.c): a new mode or tuning (@tune moved on) starts afresh at @hz; else
 * only the AFC and squelch are set, and the AFC keeps the signal it has */
void dig_rx_psk(const struct dig_psk_cfg *c);
/* NAVTEX (only in its app, apps/navtex/navtex_dec.c): the audio Hz half-way between the two tones; a change of it
 * keeps the decoder's list of messages already heard (repeats). Each
 * message heard goes to navtex_rx_heard (navtex_rx.h), from the task. */
void dig_rx_navtex(int center_hz);
void dig_rx_off(void);
void dig_rx_clear(void);                /* the text */

struct dig_rx_status {
    int mode;                           /* DIG_*, as the task has it */
    int wpm;                            /* CW: the sender's speed as judged; 0 none */
    int signal;                         /* RTTY: a tone pair over the squelch; PSK: over the squelch;
                                         * NAVTEX: in step (phased) */
    int bad;                            /* RTTY, NAVTEX: the decoder refused the settings */
    int navtex;                         /* NAVTEX: sbx_navtex_rx_state()'s bits */
    int afc;                            /* NAVTEX: the AFC's correction, Hz */
    struct sbx_navtex_counts counts;   /* NAVTEX: the decoder's counts */
    int no_mem;                         /* the task not made: not the room in the heap */
    int psk_quality;                    /* PSK: the phase quality, % */
    int psk_centihz;                    /* PSK: the carrier as the AFC follows it, 0.01 Hz */
    int psk_imd, psk_imd10;             /* PSK: PSK_IMD_*, the reading in 0.1 dB */
    uint32_t lost;                      /* audio dropped: the task fell behind, samples */
    uint32_t stack_free;                /* the task's stack never used, bytes */
};
void dig_rx_status(struct dig_rx_status *out);
/* the text: its change count; copied (NUL-terminated) only when it differs
 * from @seen, returns the count */
uint32_t dig_rx_text(char *out, int cap, uint32_t seen);
/* the newest @n samples of the 8 kHz audio (n <= 1024), oldest first;
 * returns how many there have been so far (it wraps): what it was at the
 * call before, and none came in meanwhile (dig_tune.h dig_quiet_row) */
uint32_t dig_rx_audio(int16_t *out, int n);

#endif
