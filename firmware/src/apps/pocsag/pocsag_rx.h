/* POCSAG receive on the radio (pocsag_rx.c): the flat FM discriminator at
 * 24 kHz, as the SHARC sends it in a digital voice mode (modes.h; the page
 * tunes the radio to DMR's receive path for it: a 12.5 kHz channel, no
 * de-emphasis, no 3 kHz audio filter), taken by a listener in the vocoders'
 * task (app/voc_cmd.h voc_link_listen) into a ring, and decoded by
 * shackbox-modes' POCSAG decoder (include/shackbox_pocsag.h, linked from
 * libshackbox_modes.a) in a task of its own, "pocsag", one over the idle
 * task, made when MENU > DIGITAL > POCSAG opens and ended when it closes.
 * The listener being set refuses every keying (tx_guard TXG_RX_PAGE).
 *
 * The ring, the pages heard (pocsag_msg.h) and the card's queue are one
 * block from the heap (page_mem_take) while the page is open, given back
 * when the task ends (after the card has the last pages, or a second
 * without a card): nothing of it in .bss. The decoder's own state is the
 * library's (static, in it).
 *
 * The address filter (FILTER, a RIC; 0 every page): a page to another
 * address is counted, not kept or saved.
 *
 * The card (the remote task, its owner: pocsag_rx_poll from main.c's
 * card_poll): while SAVE is on (on at start), each page's record
 * (pocsag_file_text) is appended to \SHACKBOX\POCSAG\POCSAG.TXT
 * (sd_paths.h); past POCSAG_FILE_MAX it becomes POCSAG1.TXT (the older one
 * deleted). With no card, or the card too slow, records are counted lost.
 *
 * Listening to paging is not allowed everywhere (commercial paging above
 * all): the page and docs/POCSAG.md say so. Receive only: nothing here
 * keys or transmits. */
#ifndef POCSAG_RX_H
#define POCSAG_RX_H

#include <stdint.h>
#include "pocsag_msg.h"
#include "shackbox_pocsag.h"

#define POCSAG_RATE  24000              /* the discriminator's (modes.h LINK_RATE) */
#define POCSAG_RING  8192u              /* 0.34 s of it */
#define POCSAG_BLK   480                /* 20 ms to the decoder at a time */
#define POCSAG_QUEUE 2048               /* records waiting for the card */

struct pocsag_rx_status {
    int run;                            /* the task is decoding */
    int no_mem;                         /* the block or the task not made: no room in the heap */
    int bad;                            /* the decoder refused the rate or the bit rate */
    int baud;                           /* the bit rate listened for, 0 all three */
    uint32_t ric;                       /* the address filter, 0 every page */
    struct sbx_pocsag_counts counts;    /* the decoder's counts */
    int n;                              /* pages kept */
    uint32_t filtered;                  /* pages to other addresses, not kept */
    uint32_t seq;                       /* changes when the list or the card's state does */
    uint32_t samples;                   /* discriminator samples taken */
    uint32_t lost;                      /* samples dropped: the task fell behind */
    uint32_t us_per_s;                  /* the decoder's time for the last second of samples, us */
    uint32_t stack_free;                /* the task's stack never used, bytes */
    int save;                           /* SAVE on */
    uint32_t written, card_lost;        /* records appended, and dropped */
    int error;                          /* the last card job's E_ code, 0 fine */
};

/* the gui task: 1 starts (the block taken, the task made, the listener
 * set), 0 stops (the listener let go; the task ends, the block given
 * back). 0, or -1: no room (status no_mem). */
int pocsag_rx_want(int on);
void pocsag_rx_status(struct pocsag_rx_status *s);
/* page @i (0 the newest .. n - 1): its entry, and its text into @text
 * (@cap bytes, NUL-ended, cut to fit); 0, or -1 if there is no such */
int pocsag_rx_get(int i, struct pocsag_entry *e, char *text, int cap);
void pocsag_rx_save(int on);            /* SAVE: on (at start) or off */
void pocsag_rx_baud(int baud);          /* 0 (all three), 512, 1200, 2400: the decoder started again */
void pocsag_rx_filter(uint32_t ric);    /* 0 every page; else only pages to @ric are kept */

/* the listener's samples (the vocoders' task; in pocsag_rx.h for the host
 * test) */
void pocsag_rx_samples(const int16_t *x, int n);
/* the task: a page taken from the decoder, heard on @hz: kept (if the
 * filter lets it), and queued for the card (SAVE). In pocsag_rx.h for the
 * host test. */
void pocsag_rx_heard(const struct sbx_pocsag_msg *m, uint32_t hz);

/* the remote task, between transfers: the queue to the card */
void pocsag_rx_poll(void);
int pocsag_rx_busy(void);                   /* any task: the card still has some to write */

#endif
