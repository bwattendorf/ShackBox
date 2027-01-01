/* MENU > FIELD > EMERGENCY's card side (emg_card.c): its block from the
 * heap while the page is open; the operator's EMNETS.CSV and EMBATT.CSV
 * read into it, and the net log's records appended to EMLOG.TXT and
 * EMLOG.ADI (all in \IC-705, sd_paths.h). Never transmits.
 *
 * As scanner_file.h: the GUI task takes the block (emg_card_open), which
 * asks for the two files; the remote task, the card's owner
 * (emg_card_poll from main.c's card_poll), reads them whole (each has a
 * size cap: a bigger file is not read) and appends what the GUI task
 * queued. When the page closes the GUI task gives the block up
 * (emg_card_close): the remote task writes what is left and frees it.
 * Nothing is in .bss but a pointer and the state. */
#ifndef EMG_CARD_H
#define EMG_CARD_H

#include <stdint.h>
#include "emg.h"

#define EMG_Q_TEXT 1024                 /* text lines on their way to EMLOG.TXT */
#define EMG_Q_ADIF 2048                 /* ADIF records on their way to EMLOG.ADI */
#define EMG_ADIF_HEAD 256
#define EMG_REC_TEXT  200               /* a record being made: its text line, its ADIF */
#define EMG_REC_ADIF  400

enum { EMG_F_IDLE, EMG_F_LOADING, EMG_F_LOADED, EMG_F_CLOSING };

struct emg_mem {
    int nets_r;                         /* 0 read, else EMG_E_NO_FILE, _NO_CARD, _TOO_BIG, _CARD */
    uint32_t nets_n;
    int batt_r;                         /* likewise for EMBATT.CSV */
    uint32_t batt_n;
    /* the GUI task's, under the critical section: the queues */
    uint32_t q_text_n, q_adif_n;
    uint32_t q_recs;                    /* records queued */
    uint32_t lost;                      /* records the queue had no room for, or the card refused */
    uint32_t written;                   /* records on the card */
    int error;                          /* the last card error, 0 none */
    char adif_head[EMG_ADIF_HEAD];      /* written first into a new EMLOG.ADI */
    uint8_t nets[EMG_NETS_MAX + 1] __attribute__((aligned(4)));
    uint8_t batt[EMG_BATT_MAX + 1] __attribute__((aligned(4)));
    char q_text[EMG_Q_TEXT], q_adif[EMG_Q_ADIF];
    char w[EMG_Q_ADIF];                 /* the remote task's copy, being written */
    char rec_text[EMG_REC_TEXT];        /* the GUI task's: a record being made */
    char rec_adif[EMG_REC_ADIF];
};

/* the GUI task: the block, and the two files asked for; 0 if the heap
 * has not the room (*@wait 0) or the last block is still being written
 * out (*@wait 1: try again soon) */
struct emg_mem *emg_card_open(int *wait);
int emg_card_state(void);               /* EMG_F_* */
/* a record: its text line and its ADIF, both or neither queued; 0, or -1
 * no room (counted lost) */
int emg_card_record(struct emg_mem *m, const char *text, int text_n, const char *adif, int adif_n);
void emg_card_counts(struct emg_mem *m, uint32_t *written, uint32_t *lost, int *error);
/* the page closed: the rest written, then the block freed */
void emg_card_close(struct emg_mem *m);

/* the remote task, between transfers */
void emg_card_poll(void);

#endif
