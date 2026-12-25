/* ACARS receive on the radio (acars_rx.c): the receive audio (the DSP's
 * 16 kHz remote-audio feed, radio_audio_use) taken to 12 kHz (sstv_pic.h's
 * sstv_rs) and decoded by shackbox-modes' ACARS decoder
 * (include/shackbox_acars.h, linked from libshackbox_modes.a) in a task of
 * its own, "acars", one over the idle task, made when MENU > DIGITAL >
 * ACARS opens and ended when it closes.
 *
 * The audio ring, the 12 kHz pieces and the messages heard (acars_msg.h)
 * are one block from the heap (page_mem_take) while the page is open,
 * given back when the task ends: nothing of it in .bss. The decoder's own
 * state is the library's (static, in it).
 *
 * The card (the remote task, its owner: acars_rx_poll from main.c's
 * card_poll): while SAVE is on (on at start), each message's record
 * (acars_file_text) is appended to \SHACKBOX\ACARS\ACARS.TXT (sd_paths.h);
 * past ACARS_FILE_MAX it becomes ACARS1.TXT (the older one deleted), so
 * the two together stay under 2 x ACARS_FILE_MAX. Records wait in a small
 * queue (in .bss, so that the last ones are written after the page has
 * closed); with no card, or the card too slow, they are counted lost.
 *
 * Listening to or keeping airband data is restricted in some countries
 * (the UK, Germany; Japan forbids divulging it): the page and docs/ACARS.md
 * say so. Receive only: nothing here keys or transmits. */
#ifndef ACARS_RX_H
#define ACARS_RX_H

#include <stdint.h>
#include "acars_msg.h"
#include "shackbox_acars.h"

#define ACARS_RING  4096u               /* 0.25 s of the 16 kHz feed */
#define ACARS_BLK   240                 /* 20 ms at 12 kHz to the decoder at a time */
#define ACARS_QUEUE 2048                /* records waiting for the card */

struct acars_rx_status {
    int run;                            /* the task is decoding */
    int no_mem;                         /* the block or the task not made: no room in the heap */
    int bad;                            /* the decoder refused the rate */
    int state;                          /* sbx_acars_state()'s bits */
    struct sbx_acars_counts counts;     /* the decoder's counts */
    int n;                              /* messages kept */
    uint32_t seq;                       /* changes when the list or the card's state does */
    uint32_t lost;                      /* audio dropped: the task fell behind, samples */
    uint32_t us_per_s;                  /* the decoder's time for the last second of audio, us */
    uint32_t stack_free;                /* the task's stack never used, bytes */
    int save;                           /* SAVE on */
    uint32_t written, card_lost;        /* records appended, and dropped */
    int error;                          /* the last card job's E_ code, 0 fine */
};

void acars_rx_sample(int16_t s);        /* the radio task: a sample of the feed */
/* the gui task: 1 starts (the block taken, the task made), 0 stops (the
 * task ends, the block given back). 0, or -1: no room (status no_mem). */
int acars_rx_want(int on);
void acars_rx_status(struct acars_rx_status *s);
/* message @i (0 the newest .. n - 1): its entry, and its text into @text
 * (@cap bytes, NUL-ended, cut to fit); 0, or -1 if there is no such */
int acars_rx_get(int i, struct acars_entry *e, char *text, int cap);
void acars_rx_save(int on);             /* SAVE: on (at start) or off */

/* the task: a message taken from the decoder, heard on @hz: kept, and
 * queued for the card (SAVE). In acars_rx.h for the host test. */
void acars_rx_heard(const struct sbx_acars_msg *m, const char *text, uint32_t hz);

/* the remote task, between transfers: the queue to the card */
int acars_rx_busy(void);                /* records still on their way to the card */
void acars_rx_poll(void);

#endif
