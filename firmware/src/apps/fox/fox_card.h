/* Fox hunting's track to the card (fox_card.c): every reading and bearing
 * as a CSV line (fox_log.h) in \SHACKBOX\LOGS\FOX\FOXnnnn.CSV (or, with
 * no \SHACKBOX, \IC-705\FOX as before: sd_paths.h, SDP_FOX), a new file
 * each time the page starts a track (and after CLEAR), the next free
 * number in either folder.
 *
 * The page (the LVGL task) puts lines into one half of a double buffer;
 * the remote task, the card's owner (fox_card_poll from main.c's
 * card_poll), appends the other half to the file every FOX_FLUSH_MS or
 * when it is half full. The buffers are the page's block (fox_ui.c,
 * page_mem_take), not .bss: when the page closes, the remote task writes
 * what is left and then gives the block back. A page opened again before
 * that waits (fox_card_open). With no card, or the card too slow, lines
 * are counted as lost, not kept: the screen says so.
 *
 * Receive only: nothing here keys or transmits. */
#ifndef FOX_CARD_H
#define FOX_CARD_H

#include <stdint.h>
#include "fox_log.h"
#include "sd_paths.h"                  /* SDP_FOX: \SHACKBOX\LOGS\FOX, else \IC-705\FOX */

#define FOX_OUT      1536               /* a half: about 30 s of lines */
#define FOX_FLUSH_MS 5000

struct fox_out {
    char buf[2][FOX_OUT];
    uint16_t len[2];
    uint16_t lines[2];                  /* lines in each half */
    uint16_t split[2];                  /* CLEAR: a new file from byte split - 1; 0 none */
    uint8_t fill;                       /* the half the page writes into */
    uint8_t busy;                       /* the remote task is writing the other */
    uint8_t new_file;                   /* the next line written starts a file */
    uint8_t pad;
    char name[13];                      /* "FOX0001.CSV"; "" none yet */
    uint32_t written, lost;             /* lines */
    int error;                          /* the last card job's E_ code, 0 fine */
    uint32_t last_ms;                   /* the last write's time */
};

/* the page's: @o (in its block) becomes the one written; -1 if the last
 * page's block is still being written and given back (try again soon) */
int fox_card_open(struct fox_out *o);
/* a line from the page; dropped and counted if the half is full */
void fox_card_line(struct fox_out *o, const char *t, int n);
/* CLEAR: the lines from here on go to a new file */
void fox_card_new(struct fox_out *o);
/* the page closed: what is left is written, then @block (holding @o) is
 * given back (vPortFree), at once if nothing is left */
void fox_card_close(struct fox_out *o, void *block);
/* the file now ("" none), lines written and lost, the last error */
struct fox_card_status {
    char name[13];
    uint32_t written, lost, waiting;
    int error;
};
void fox_card_status(const struct fox_out *o, struct fox_card_status *s);

int fox_card_busy(void);                /* 1: a closed page's lines still to be written */

/* the remote task, between transfers */
void fox_card_poll(uint32_t now_ms);

/* ---- the page's block: taken when it opens, given back when it closes ---- */
struct fox_mem {
    struct fox_log log;                 /* the track for the map, the bearings */
    struct fox_out out;                 /* the lines on their way to the card */
};
enum { FOX_MEM_OK, FOX_MEM_NONE, FOX_MEM_WAIT };
/* the block from the heap (page_mem_take), the log emptied and the card's
 * side opened; 0 with *@why FOX_MEM_NONE (no room: HEAP_NO_ROOM, nothing
 * taken) or FOX_MEM_WAIT (the last page's lines still being written) */
struct fox_mem *fox_mem_take(int *why);
/* the page closed: its lines written, then the block given back */
void fox_mem_give(struct fox_mem *m);

#endif
