/* CHIRP.CSV on the card (chirp_file.c) for MENU > MEMORY's IMPORT and
 * EXPORT (docs/CHIRP.md). The format is chirp_csv.h's.
 *
 * As rpt_file.h: the GUI task asks, the remote task (the card's owner)
 * does the job at its next turn, and the GUI task reads the outcome once
 * chirp_file_state() is no longer CHIRP_F_BUSY.
 *
 * IMPORT reads the file a sector at a time (never whole) into a staged
 * list from the heap (struct chirp_import, about 3 KB, with the reader's
 * state and a sector: about 4 KB), and changes no channel: the page shows
 * what would change and the user confirms, then chirp_file_apply() writes
 * the staged channels (only those; the rest stay as they are) and
 * chirp_file_done() gives the heap back. Nothing here touches transmit:
 * the transmit switch, the power cap and the band limits are not read or
 * written, and a channel outside the band plan is stored like any other
 * (tx_guard decides at the key, as always).
 *
 * EXPORT writes every channel (a text from the heap, about 16 KB, while it
 * is written); a CHIRP.CSV already there is replaced only when asked with
 * @replace (the page asks first). */
#ifndef CHIRP_FILE_H
#define CHIRP_FILE_H

#include "chirp_csv.h"
#include "sd_paths.h"                  /* CHIRP_FILE */

#define CHIRP_FILE_MAX  (256 * 1024)    /* a bigger file is not read */
#define CHIRP_FIRST     3               /* the skipped rows' reasons kept */

enum {
    CHIRP_F_IDLE,                       /* nothing asked, or done */
    CHIRP_F_BUSY,                       /* asked; the remote task's turn */
    CHIRP_F_READ,                       /* IMPORT: read, staged (chirp_file_import_list) */
    CHIRP_F_WROTE,                      /* EXPORT: written */
    CHIRP_F_EXISTS,                     /* EXPORT: the file is there; not replaced */
    CHIRP_F_NOFILE,                     /* IMPORT: no such file */
    CHIRP_F_NOCARD,                     /* no card, or not its folder */
    CHIRP_F_NOMEM,                      /* no heap for the job */
    CHIRP_F_NOTCHIRP,                   /* IMPORT: no CHIRP header (Location first) */
    CHIRP_F_EMPTY,                      /* IMPORT: an empty file */
    CHIRP_F_BIG,                        /* IMPORT: past CHIRP_FILE_MAX */
    CHIRP_F_ERROR,                      /* the card said no */
};

struct chirp_skip {
    int line, why;                      /* the file's line; CHIRP_W_* */
    char what[CHIRP_WHAT + 1];
};

struct chirp_import {
    struct mem_ch ch[MEM_N];
    uint8_t set[MEM_N];                 /* the channels the file gives */
    int rows;                           /* rows after the header */
    int taken;                          /* channels staged */
    int skipped;                        /* rows skipped */
    int drops[CHIRP_DROPS];             /* the staged channels that lost each CHIRP_DROP_* */
    int n_first;
    struct chirp_skip first[CHIRP_FIRST];
};

/* the one place the file's folder and its name for the screen come from
 * (\IC-705 now; a \SHACKBOX folder would change only these) */
uint32_t chirp_file_dir(void);          /* the remote task: 0 if no card */
const char *chirp_file_path(void);      /* where it is (sdp_file_path), for the screen */

/* the GUI task */
void chirp_file_import(void);
void chirp_file_export(int replace);
int chirp_file_state(void);
const struct chirp_import *chirp_file_import_list(void);   /* in CHIRP_F_READ, else 0 */
int chirp_file_exported(void);          /* CHIRP_F_WROTE: the channels written */
/* the staged channels into the memories (memory_put): how many */
int chirp_file_apply(void);
void chirp_file_done(void);             /* to CHIRP_F_IDLE; the heap given back */

/* @imp's channels as "1-12, 15, 20-40" (cut with "..." to fit @size) */
void chirp_file_ranges(char *out, int size, const struct chirp_import *imp);

/* a row read: staged into @ctx (a struct chirp_import), for chirp_rd_init */
void chirp_file_stage(void *ctx, const struct chirp_row *r);

/* the remote task */
void chirp_file_poll(void);

#endif
