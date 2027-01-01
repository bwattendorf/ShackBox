/* The DTMF memory (dtmf.c): DTMF_N channels of up to DTMF_LEN digits
 * (0-9, A-D, *, #), for MENU > TOOLS > DTMF. Kept in \SHACKBOX\CONFIG\DTMF.CSV
 * on the card (moved there once from \IC-705 at start; sd_paths.h
 * SDF_DTMF), a text file as MPAD.CSV (mpad.h):
 *
 *   # comments, and the header line, are skipped
 *   CH,CODE
 *   1,123*#
 *   5,A0B1
 *
 * A channel 1..DTMF_N and its code; empty channels are not written. A line
 * that is not right is skipped (and said in the log); a channel given
 * twice keeps the last. Lower-case a-d are taken as A-D.
 *
 * Sending is the DTMF page's SEND (dtmf_tx.h: FM only, locked until its
 * bench check). Open705 has no DTMF decoder for receive either.
 *
 * The GUI task reads and changes the channels; the remote task, the
 * card's owner, loads the file at start-up and writes it a while after a
 * change. */
#ifndef DTMF_H
#define DTMF_H

#include <stdint.h>
#include "sd_paths.h"

#define DTMF_N    16
#define DTMF_LEN  24

#define DTMF_SPEEDS 4
extern const int dtmf_speed_ms[DTMF_SPEEDS];   /* 100, 200, 300, 500: settings.dtmf_speed's */

typedef char dtmf_code[DTMF_LEN + 1];

/* @c as a DTMF digit: it in capitals, or 0 if it is not one */
int dtmf_digit(int c);
/* @in as a code into @out (DTMF_LEN + 1 bytes), spaces dropped: its
 * length (0: empty), or -1 (and @out "") if it has another character or
 * is longer than DTMF_LEN */
int dtmf_clean(const char *in, char *out);

/* the GUI task; @ch 0 .. DTMF_N - 1 */
int dtmf_get(int ch, char *out);        /* the code into @out (DTMF_LEN + 1): 1, or 0 (and "") no such channel */
int dtmf_set(int ch, const char *code); /* 1, or 0 if not a channel or not a code (left as it was) */
uint32_t dtmf_seq(void);                /* changes with the channels */

/* the text: @list (DTMF_N) from @text; the channels found. @bad, if not 0,
 * counts the lines skipped. */
int dtmf_parse(const char *text, dtmf_code *list, int *bad);
/* @list (DTMF_N) as the file's text into @out (@size bytes): its length,
 * or -1 if it did not fit */
int dtmf_format(char *out, int size, const dtmf_code *list);

/* the remote task */
void dtmf_load(void);                   /* once the card is open */
void dtmf_poll(void);                   /* a change left alone a while: to the card */
void dtmf_flush(void);                  /* a change to the card now (switching off) */

#endif
