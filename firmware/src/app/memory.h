/* MEMORY channels (memory.c): MEM_N of them, each a frequency, a mode and
 * a name, kept in \SHACKBOX\CONFIG\MEMORY.CSV on the card (moved there
 * once from \IC-705 at start; sd_paths.h SDF_MEMORY). A text file, one
 * channel a line, so it can be written on a computer too:
 *
 *   # comments, and the header line, are skipped
 *   CH,FREQUENCY,MODE,NAME
 *   1,146.520000,FM,Calling
 *   12,7.074000,USB,FT8 40m
 *
 * CH is 1..MEM_N; the frequency in MHz (or in Hz, without a '.'); the mode
 * as the radio shows it (LSB USB CW CW-R RTTY AM FM WFM DV DMR YSF P25 M17
 * NXDN-N NXDN); the name up to MEM_NAME characters, no commas. A line that
 * is not right is skipped (and said in the log).
 *
 * Open705 0.8.0's own MEMORY.CSV (the same name, other columns:
 * Group,CH,Name,Frequency,Mode, up to 1000 channels) is read too: its
 * channels one after another from CH 1, as many as fit, and the file kept
 * as MEMORY.705 beside ours at the first change.
 *
 * The GUI task reads and changes the channels; the remote task, the card's
 * owner, loads the file at start-up and writes it a while after a change.
 *
 * A channel's extras -- the repeater shift, the CTCSS/DCS tone and the
 * FM-N width -- are kept beside it, in \SHACKBOX\CONFIG\MEMEXT.CSV
 * (sd_paths.h SDF_MEMEXT), the same side table the CHIRP import writes.
 * A line of it counts only when its CH and FREQUENCY match the channel in
 * MEMORY.CSV, so the two files stay in step (firmware/docs/CHIRP.md).
 * The fields below hold what a recall applies
 * and a store captures; MEMEXT.CSV's own SKIP, receive-only mark and
 * COMMENT columns (the CHIRP import's) are not changed on this radio: a
 * channel the operator has not re-stored keeps its MEMEXT line as it was
 * (ext_keep). */
#ifndef MEMORY_H
#define MEMORY_H

#include <stdint.h>
#include "sd_paths.h"

#define MEM_N    100
#define MEM_NAME 16

/* the repeater shift's direction, the same numbers as duplex.h's
 * DUP_SIMPLEX/DUP_MINUS/DUP_PLUS (MEMEXT.CSV writes "", "-", "+") */
enum { MEM_DUP_SIMPLEX, MEM_DUP_MINUS, MEM_DUP_PLUS,
       MEM_DUP_SPLIT };                 /* "split": SPLIT on (txfreq.h), OFFSET its TX frequency */

struct mem_ch {
    uint32_t hz;                        /* 0: the channel is empty */
    int8_t mode;                        /* RADIO_* */
    char name[MEM_NAME + 1];
    /* the extras (MEMEXT.CSV; 0 is the safe default: simplex, no tone,
     * wide, nothing to keep) */
    uint8_t dup;                        /* MEM_DUP_* */
    uint8_t tmode;                      /* TONE_OFF/TONE/TSQL/DTCS (tone_sql.h) */
    uint8_t ctcss;                      /* the CTCSS tone's index, 0..TONE_CTCSS_N-1 */
    uint8_t dcs_inv;                    /* 1: the DCS code reversed (R) */
    uint16_t dcs;                       /* the DCS code's value (023 octal = 19) */
    uint8_t narrow;                     /* 1: FM-N */
    uint8_t ext_keep;                   /* 1: a MEMEXT.CSV line was loaded for it,
                                           kept as it was until the channel is re-stored */
    uint32_t offset;                    /* the shift, Hz; 0 the band's default. Split: the TX frequency */
    /* DV: the call's route as dv_cs_take gives it (dv_cs.h); ur "" none kept */
    char ur[9], r1[9], r2[9];
};

/* channel @ch (0..MEM_N-1) into @out: 1 if it holds one, 0 if empty */
int memory_get(int ch, struct mem_ch *out);
/* @c into channel @ch; @c 0, or its hz 0, empties it (the GUI task) */
void memory_put(int ch, const struct mem_ch *c);
uint32_t memory_seq(void);              /* changes with the channels */
const char *memory_mode_name(int mode); /* "FM"; "?" for none */

/* one field of the text: a frequency (as CH,FREQUENCY above) into @hz: 1,
 * or 0 if it is not one; a mode's name (case ignored): RADIO_*, or -1 */
int memory_parse_hz(const char *s, uint32_t *hz);
int memory_parse_mode(const char *s);

/* the text: @list (MEM_N, emptied first) from @text; the channels found.
 * @bad, if not 0, counts the lines skipped. */
int memory_parse(const char *text, struct mem_ch *list, int *bad);
/* @list as the file's text into @out (@size bytes): its length, or -1 if
 * it did not fit */
int memory_format(char *out, int size, const struct mem_ch *list);

/* -------------------------------------------------------- the extras */

/* one MEMEXT.CSV line @line (its own NUL-ended copy, changed), read as
 * CH,FREQUENCY,DUPLEX,OFFSET,TXSQ,RXSQ,SKIP,NARROW,TX,COMMENT: 1 and a
 * channel's extras (its CH 1..MEM_N in *@ch, the shift/tone/narrow in
 * *@out, ext_keep set), 0 a comment/header/blank line, -1 a bad line.
 * Only DUPLEX (simplex/-/+), OFFSET, TXSQ/RXSQ and NARROW are read here;
 * an "off" duplex, a "split" without its frequency, or anything this radio
 * does not model, still parses (ext_keep set so the line is kept) but adds
 * no shift. Three more columns may follow, UR,RPT1,RPT2: a DV channel's
 * D-STAR route. */
int memory_ext_parse_line(char *line, int *ch, struct mem_ch *out);
/* a channel's extras (@ch 1..MEM_N) as one MEMEXT.CSV line (CRLF): its
 * length, or -1 if it did not fit. SKIP, the receive-only mark and
 * COMMENT are left empty (this radio does not set them). */
int memory_ext_format_line(char *out, int size, int ch, const struct mem_ch *c);
/* 1: @c holds an extra worth a MEMEXT.CSV line (a shift, split, a tone,
 * FM-N or a D-STAR route) */
int memory_ext_any(const struct mem_ch *c);

/* the remote task */
void memory_load(void);                 /* once the card is open */
void memory_poll(void);                 /* a change left alone a while: to the card */
void memory_flush(void);                /* a change to the card now (switching off) */
/* re-read MEMEXT.CSV into the channels' extras (after a CHIRP import wrote
 * it): each line matching a channel's CH and FREQUENCY takes effect and is
 * kept on the next write; the card's task only. Nothing is saved. */
void memory_reload_ext(void);

/* A list from the computer (remote/transfer.c put CONFIG\MEMORY.CSV, @ext:
 * CONFIG\MEMEXT.CSV): the remote task's, as memory_load. */
int memory_unsaved(void);               /* 1: a change made on the radio is not on the card yet */
/* why @text (NUL-ended) is not taken: a line that is wrong, Open705's
 * columns, no channels; 0 if it is */
const char *memory_file_why(int ext, char *text);
/* @text to the card (an Open705 list there kept as MEMORY.705); then, for
 * MEMORY.CSV, both files read as at start-up, so MEMEXT.CSV is sent first.
 * 0; a card error, the old file whole; E_NOMEM: written, in use from the
 * next start. */
int memory_file_put(int ext, const uint8_t *text, uint32_t n, uint16_t date, uint16_t time);

#endif
