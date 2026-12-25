/* Marine DSC receive on the radio (dsc_rx.c): the receive audio (the DSP's
 * 16 kHz remote-audio feed, kit_radio.h's kit_rx_audio) is pushed straight
 * to shackbox-modes' DSC decoder (include/shackbox_dsc.h, linked from
 * libshackbox_modes.a) in a task of its own, "dsc", one over the idle
 * task, made when MENU > DIGITAL > DSC opens and ended when it closes.
 *
 * The audio ring, the decoder's lent work area and the calls heard
 * (dsc_msg.h) are one block from the heap (page_mem_take) while the page
 * is open, given back when the task ends: nothing of it in .bss.
 *
 * The card (the remote task, its owner: dsc_rx_poll from the app's
 * card_poll): while SAVE is on (on at start), each call's record
 * (dsc_file_text) is appended to \SHACKBOX\DSC\DSC.TXT (sd_paths.h); past
 * DSC_FILE_MAX it becomes DSC1.TXT (the older one deleted). Records wait
 * in a small queue (in .bss, so the last ones are written after the page
 * has closed); with no card, or the card too slow, they are counted lost.
 *
 * Receive only: nothing here keys or transmits. */
#ifndef DSC_RX_H
#define DSC_RX_H

#include <stdint.h>
#include "dsc_msg.h"
#include "shackbox_dsc.h"

#define DSC_RING  8192u                 /* 0.5 s of the 16 kHz feed */
#define DSC_BLK   256                   /* samples to the decoder at a time */
#define DSC_WORK  4096u                 /* the decoder's lent work area (>= sbx_dsc_work_size()) */
#define DSC_QUEUE 2048                  /* record bytes waiting for the card */

struct dsc_rx_status {
    int run;                            /* the task is decoding */
    int no_mem;                         /* the block, work area or task not made */
    int bad;                            /* sbx_dsc_rx_init refused the channel/rate */
    int channel;                        /* SBX_DSC_MF or SBX_DSC_VHF, as running */
    int phased;                         /* in step with a DSC grid (sbx_dsc_rx_state bit 0) */
    int afc;                            /* the AFC's correction, Hz */
    int syncs;                          /* phasing locks since the last (re)start */
    int calls;                          /* calls decoded (error check passed) */
    int n;                              /* calls kept in the list */
    uint32_t seq;                       /* changes when the list or the card's state does */
    uint32_t lost;                      /* audio dropped: the task fell behind, samples */
    uint32_t us_per_s;                  /* the decoder's time for the last second of audio, us */
    uint32_t stack_free;                /* the task's stack never used, bytes */
    int save;                           /* SAVE on */
    uint32_t written, card_lost;        /* records appended, and dropped */
    int error;                          /* the last card job's E_ code, 0 fine */
};

/* the gui task: 1 starts (the block taken, the task made) on channel @ch
 * (SBX_DSC_MF/SBX_DSC_VHF), 0 stops. Called again with a new @ch while
 * running retunes the decoder. 0, or -1: no room (status no_mem). */
int dsc_rx_want(int on, int ch);
void dsc_rx_status(struct dsc_rx_status *s);
/* call @i (0 the newest .. n - 1): its entry; 0, or -1 if there is no such */
int dsc_rx_get(int i, struct dsc_entry *e);
void dsc_rx_save(int on);               /* SAVE: on (at start) or off */

/* the task: a call taken from the decoder, heard on @hz: kept, and queued
 * for the card (SAVE). In dsc_rx.h for the host test. */
void dsc_rx_heard(const struct sbx_dsc_call *c, uint32_t hz);

/* the remote task, between transfers: the queue to the card */
int dsc_rx_busy(void);                  /* records still on their way to the card */
void dsc_rx_poll(void);

#endif
