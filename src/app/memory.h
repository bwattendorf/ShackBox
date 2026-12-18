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
 * The GUI task reads and changes the channels; the remote task, the card's
 * owner, loads the file at start-up and writes it a while after a change.
 * No tone or repeater offset yet: Open705 has no CTCSS. */
#ifndef MEMORY_H
#define MEMORY_H

#include <stdint.h>
#include "sd_paths.h"

#define MEM_N    100
#define MEM_NAME 16

struct mem_ch {
    uint32_t hz;                        /* 0: the channel is empty */
    int8_t mode;                        /* RADIO_* */
    char name[MEM_NAME + 1];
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

/* the remote task */
void memory_load(void);                 /* once the card is open */
void memory_poll(void);                 /* a change left alone a while: to the card */
void memory_flush(void);                /* a change to the card now (switching off) */

#endif
