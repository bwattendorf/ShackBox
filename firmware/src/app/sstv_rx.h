/* SSTV receive (sstv_rx.c): Martin M1 and M2 pictures from the receive
 * audio, decoded by shackbox-modes' SSTV decoder (include/shackbox_sstv.h,
 * linked from libshackbox_modes.a), and the PD modes (PD50, PD90, PD120,
 * PD160, PD180, PD240, PD290), Scottie S1, S2, DX and Robot 36, 72 by our
 * own (sstv_pd.h), and kept on the card. Both hear the audio until one
 * reads its VIS; then only that one, until its picture ends or its signal
 * fades: in a fade the other listens too, for a new picture's start.
 *
 * A picture goes on through a fade and may be joined late (sstv_pd.h says
 * how; the Martin decoder does the same): SSTV_PD_GONE, _RESUMED, _JOINED in
 * sstv_status.signal. It is one picture, and one file, to its end. A new
 * picture that begins before the old one was saved waits for the card
 * (old_wait): its first lines until then are not kept, and counted.
 *
 * The Martin format was written from memory of the published Martin
 * descriptions; ours from Barber's Dayton 2000 paper (sstv_pd.h). None
 * was checked against another program. On the air: part of one Robot 36
 * picture from the ISS received (437.550 MHz FM); no other mode yet.
 *
 * Audio: the DSP's 16 kHz remote-audio feed (radio_audio_use,
 * RADIO_AUDIO_SSTV) into a ring of its own (sstv_rx_sample, from
 * main.c's audio_sample), taken to 12 kHz (sstv_pic.c's resampler) in a
 * task of its own, "sstv", one over the idle task, made when the page
 * opens; nothing runs before. It decodes only while the page is open
 * (sstv_rx_on), and ends when the page has closed and the picture is
 * given back (its stack back to the heap; the mutex, made once, stays). The audio is what the speaker gets before its
 * volume: the squelch must be open.
 *
 * The picture: 320 x 256 RGB565, laid out as its BMP file (sstv_pic.h);
 * a PD picture is scaled into it (PD120's 640 x 496 to 320 x 248, the
 * rows under it black; a Robot picture's 240 rows likewise).
 * SSTV_BMP_BYTES, and our receiver's state (all of our modes;
 * sizeof(struct sstv_pd), about 15 kB), from the FreeRTOS heap while the
 * page is open, given back when it closes (once any save asked is done):
 * leave the page and the picture is gone unless saved. A mutex keeps the decoder's lines and
 * the card's reads and writes apart; a line that comes while the card has
 * the picture (a save, a second or so) is not kept, and counted.
 *
 * The card (the remote task, its owner: sstv_rx_poll from main.c's
 * card_poll): SAVE writes the picture to \IC-705\SSTV\SSTVnnnn.BMP; AUTO
 * SAVE (on at start) does so at each picture's end with SSTV_SAVE_MIN
 * lines or more, and when the page closes on one; LOOK lists the folder;
 * VIEW reads a file back into the picture (not while one is being
 * received; a picture starting replaces it).
 *
 * SSTV send (sstv_tx.c) borrows the picture (sstv_rx_lend): while it has
 * it, and 100 ms after, no line is kept (counted missed), CLEAR waits,
 * VIEW is refused, and closing the page does not give it back to the heap.
 * Nothing here keys or transmits. */
#ifndef SSTV_RX_H
#define SSTV_RX_H

#include <stdint.h>
#include "sstv_pic.h"

enum { SSTV_J_LOOK = 1, SSTV_J_SAVE = 2, SSTV_J_VIEW = 4 };     /* the card's jobs, any together */
enum { SSTV_S_WAIT, SSTV_S_RX, SSTV_S_DONE, SSTV_S_LOST, SSTV_S_FILE };

#define SSTV_LIST     64                /* the files listed: the newest */
#define SSTV_SAVE_MIN 32                /* AUTO SAVE: a picture with this many lines heard or more */

struct sstv_file {
    char name[13];
    uint32_t bytes;
};

struct sstv_status {
    int on;                             /* the task decoding */
    int no_mem;                         /* not the room in the heap for the task or the picture */
    int state;                          /* SSTV_S_* */
    int mode;                           /* 1 Martin M1, 2 M2, our modes' VIS code (sstv_pd.h); 0 none yet */
    int rows;                           /* the picture's rows of the 256: 256, or the mode's (PD, Robot) */
    int seconds;                        /* a whole picture of the mode takes; 0 unknown */
    int line;                           /* the last line in, 1..rows; 0 none */
    int lines;                          /* lines in this picture */
    int missed;                         /* ... of them not kept (the card had the picture) */
    int heard;                          /* ... and of them while its signal was there */
    int signal;                         /* SSTV_PD_GONE, _RESUMED, _JOINED */
    int has;                            /* the picture holds something to save */
    int saved;                          /* ... and it is on the card, as name[] */
    char name[13];                      /* saved as, or the file shown */
    int level10;                        /* the audio, tenths of a dB under full scale */
    uint32_t pictures;                  /* begun since start */
    uint32_t seq;                       /* moves on when the pixels change */
    uint32_t lost;                      /* audio dropped: the task fell behind, samples */
    uint32_t stack_free;                /* the task's stack never used, bytes */
    /* the card's side */
    int open;                           /* \IC-705 open (card_open) */
    int looked;                         /* the folder read */
    int busy;                           /* SSTV_J_* waiting */
    int n;                              /* files listed */
    unsigned list_seq;                  /* moves on when the list changes */
    int error;                          /* the last job's E_ code, 0 none */
    char note[64];                      /* what the last job came to */
};

void sstv_rx_sample(int16_t s);         /* the radio task: a sample of the feed */
/* the gui task */
void sstv_rx_on(int on);                /* the page open (the task made the first time) or closed */
void sstv_rx_clear(void);               /* the picture blanked, the decoder looking anew */
void sstv_rx_auto(int on);              /* AUTO SAVE */
int sstv_rx_auto_on(void);
/* any task: a card job; @name for SSTV_J_VIEW */
void sstv_rx_ask(int job, const char *name);
void sstv_rx_status(struct sstv_status *out);
int sstv_rx_list(int i, struct sstv_file *out);    /* the @i-th, newest first: 0, or -1 */
/* the picture's buffer (SSTV_BMP_BYTES, the pixels at SSTV_BMP_OFF), or 0:
 * the gui task's, valid while the page it opened is open */
const uint8_t *sstv_rx_pixels(void);
/* the gui task: the picture (as sstv_rx_pixels) lent to SSTV send, or 0:
 * the page closed, nothing in it, one coming in, the card about to read
 * one into it, or lent already. Until sstv_rx_unlend (any task) it is not
 * written or freed. */
const uint8_t *sstv_rx_lend(void);
void sstv_rx_unlend(void);
void sstv_rx_poll(void);                /* the remote task */
const char *sstv_rx_mode_name(int mode);    /* "Martin M1", "Scottie S1", "PD120"; "" none */

#endif
