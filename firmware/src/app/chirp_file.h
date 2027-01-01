/* CHIRP.CSV on the card (chirp_file.c) for MENU > RADIO > MEMORY's IMPORT and
 * EXPORT (docs/CHIRP.md).
 *
 * As rpt_file.h: the GUI task asks, the remote task (the card's owner)
 * does the job at its next turn, and the GUI task reads the outcome once
 * chirp_file_state() is no longer CHIRP_F_BUSY.
 *
 * IMPORT reads the file a sector at a time (never whole) through
 * shackbox-modes' CHIRP reader (shackbox_chirp.h, sbx_chirp_feed_in), which
 * keeps duplex, offset, tones, DCS, skip and narrow too and marks a channel
 * RECEIVE-ONLY when its receive or transmit frequency is outside the
 * amateur bands (tx_guard's table for the radio's region), its Duplex is
 * "off" or its mode is WFM. Everything is in one block from the heap,
 * taken for the job and kept only while the panel shows what was read
 * (the reader's work area, the staged channels: about 10 KB): nothing in
 * .bss. It changes no channel: the page shows the counts, the rows refused
 * and the receive-only channels by line, and asks.
 *
 * APPLY (the user's confirm) is a job too: first MEMORY.CSV is copied to
 * MEMORY.OLD and MEMEXT.CSV to MEMEXT.OLD (each only if there; a copy that
 * fails stops it, nothing changed), then the staged channels go in
 * (memory_put, only those; the rest stay) and MEMORY.CSV is written at
 * once (memory_flush), then MEMEXT.CSV: the side table of the extras
 * (sbx_chirp_ext_line), the old file's lines kept for the channels the
 * import does not name. MEMORY.CSV keeps exactly CH,FREQUENCY,MODE,NAME,
 * so an older build still reads it.
 *
 * Nothing here transmits or touches transmit: the transmit switch, the
 * power cap and the band limits are not read or written, and a
 * receive-only mark is only a mark in MEMEXT.CSV (tx_guard decides at
 * every key-up, as always).
 *
 * EXPORT writes every channel (a text from the heap, about 16 KB, while it
 * is written; chirp_csv.h's format); a CHIRP.CSV already there is replaced
 * only when asked with @replace (the page asks first). */
#ifndef CHIRP_FILE_H
#define CHIRP_FILE_H

#include "chirp_csv.h"
#include "sd_paths.h"                  /* CHIRP_FILE, MEMEXT_FILE */
#include "shackbox_chirp.h"

#define CHIRP_FILE_MAX  (256 * 1024)    /* a bigger file is not read */
#define CHIRP_FIRST     3               /* the refused rows' lines kept, and the receive-only ones' */
#define CHIRP_EXT_MAX   (SBX_CHIRP_EXT_TEXT_MAX + 256)  /* MEMEXT.CSV read and written at most */
#define CHIRP_DROPS_N   4               /* SBX_CHIRP_DROP_* bits */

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
    CHIRP_F_APPLIED,                    /* APPLY: done (chirp_file_applied) */
    CHIRP_F_NOBACKUP,                   /* APPLY: a .OLD copy not made: nothing changed */
};

struct chirp_line {
    int line;                           /* the file's line the row starts on */
    int ch;                             /* 1..MEM_N; 0 if Location was bad */
    int why;                            /* SBX_CHIRP_WHY_* */
};

struct chirp_import {
    sbx_chirp_chan ch[MEM_N];           /* the staged channels, by Location - 1 */
    uint8_t set[MEM_N];                 /* the channels the file gives */
    int rows;                           /* rows after the header */
    int taken;                          /* channels staged (receive-only ones among them) */
    int rx_only;                        /* ... of them marked receive-only */
    int skipped;                        /* rows refused */
    int drops[CHIRP_DROPS_N];           /* the staged channels that lost each SBX_CHIRP_DROP_* */
    int n_refused, n_rxo;
    struct chirp_line refused[CHIRP_FIRST];
    struct chirp_line rxo[CHIRP_FIRST];
};

/* the one place the file's folder and its name for the screen come from
 * (sd_paths.h SDF_CHIRP: \SHACKBOX\CONFIG, or \IC-705 on an older card) */
uint32_t chirp_file_dir(void);          /* the remote task: 0 if no card */
const char *chirp_file_path(void);      /* where it is (sdp_file_path), for the screen */

/* the GUI task */
void chirp_file_import(void);
void chirp_file_export(int replace);
int chirp_file_state(void);
const struct chirp_import *chirp_file_import_list(void);   /* in CHIRP_F_READ, else 0 */
int chirp_file_exported(void);          /* CHIRP_F_WROTE: the channels written */
/* the staged channels into the memories, MEMORY.CSV and MEMEXT.CSV after
 * their .OLD copies (above): asked, the outcome CHIRP_F_APPLIED (or why
 * not) when the job is done. 1 asked, 0 nothing staged. */
int chirp_file_apply(void);
/* CHIRP_F_APPLIED: the channels written; *@ext_written (if not 0): 1
 * MEMEXT.CSV written too (or none needed), 0 not (the log says why) */
int chirp_file_applied(int *ext_written);
void chirp_file_done(void);             /* to CHIRP_F_IDLE; the heap given back */

/* @imp's channels as "1-12, 15, 20-40" (cut with "..." to fit @size) */
void chirp_file_ranges(char *out, int size, const struct chirp_import *imp);
/* a dropped thing's name ("name", "comment") for SBX_CHIRP_DROP_ bit @i */
const char *chirp_file_drop_name(int i);
/* a row the reader gave (sbx_chirp_feed_in's @rep and @chan) into @imp */
void chirp_file_stage(struct chirp_import *imp, const sbx_chirp_report *rep, const sbx_chirp_chan *chan);
/* a channel's MEMEXT.CSV line is worth writing: anything besides
 * frequency, mode and name */
int chirp_file_has_extras(const sbx_chirp_chan *c);

/* the remote task */
void chirp_file_poll(void);

#endif
