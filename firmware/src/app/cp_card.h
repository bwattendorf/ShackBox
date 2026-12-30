/* The code plug's card file, \SHACKBOX\CONFIG\CODEPLUG.BIN (cp_card.c;
 * docs/CODEPLUG.md "The card file CODEPLUG.BIN" and "On the radio").
 *
 * Read through shackbox-modes' reader (shackbox_codeplug.h) a 512-byte
 * block at a time, never loaded whole: the reader's work area (the block
 * and the section table, about 0.7 KB), one block to read the card into
 * (sd_read wants it aligned) and a few places in the file's cluster chain
 * (so a read far into a big file does not walk the chain from its start),
 * about 1.3 KB of its own (.bss). Nothing is taken from the heap, per
 * lookup or at all.
 *
 * The card is the remote task's: cp_card_poll() looks at the file at most
 * every CP_CARD_LOOK_MS; a new or changed file (its first cluster, size or
 * last write) is opened (the header and section table checked: a file
 * refused says why at once) and then its CRC checked a few blocks a turn,
 * as that reads every block once. The result is kept for that file (its
 * first cluster, size, last write and the CRC its header names), so the
 * same file is never checked twice. Only a file that passed is used
 * (CPC_READY); until then, and without one, the radio goes on as before
 * (IDS.BIN for the callers).
 *
 * Nothing here transmits or changes a transmit setting. */
#ifndef CP_CARD_H
#define CP_CARD_H

#include <stdint.h>
#include "sd_paths.h"                   /* CODEPLUG_FILE */
#include "shackbox_codeplug.h"

#ifndef CP_CARD_MEM
#define CP_CARD_MEM 768                 /* the reader's work area at most (sbx_cp_size(): about 0.7 KB) */
#endif
#ifndef CP_CARD_MARKS
#define CP_CARD_MARKS 32                /* places in the cluster chain kept: a read walks 1/32 of it at most */
#endif
#define CP_CARD_LOOK_MS 5000            /* the file looked at again at most this often */
#define CP_CARD_CHECK_BLOCKS 32         /* the CRC check: blocks read a turn */

enum {
    CPC_NONE,                           /* no card, no \SHACKBOX\CONFIG or no CODEPLUG.BIN */
    CPC_CHECKING,                       /* opened; its CRC being checked (cp_card_percent) */
    CPC_READY,                          /* checked: cp_card_reader() */
    CPC_BAD,                            /* refused: cp_card_why() */
};

/* any task */
int cp_card_state(void);                /* CPC_* */
int cp_card_why(void);                  /* CPC_BAD: SBX_CP_BAD_*; else 0 */
/* CPC_BAD: the refusal as docs/CODEPLUG.md words it ("code plug damaged
 * (CRC)" ...); else "" */
const char *cp_card_why_text(void);
int cp_card_percent(void);              /* CPC_CHECKING: 0..99 of the check; else 100 */
/* CPC_READY: section @s's records (SBX_CP_S_CHANNELS ...); else 0 */
uint32_t cp_card_count(int s);
/* counts the files that became CPC_READY: an answer kept from the
 * reader is of the file of this number (cp_call.c) */
uint32_t cp_card_gen(void);

/* the remote task */
void cp_card_rescan(void);              /* a new file was just written: let go of the old, look at the next poll */
void cp_card_poll(void);                /* look at the file; a part of the check */
void *cp_card_reader(void);             /* CPC_READY: the open reader for sbx_cp_*(); else 0 */
void cp_card_report(void);              /* the console's "ids": the file's state */

#endif
