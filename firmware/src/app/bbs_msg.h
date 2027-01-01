/* The BBS's messages (bbs_msg.c), apart from the card and the tasks so the
 * host tests check them: a message's file on the card, its name, and the
 * mailbox kept in RAM while the BBS page has been opened (bbs.h).
 *
 * One file a message, \IC-705\BBS\MSGnnnnn.TXT, nnnnn its number (00001 ..
 * 65535, five digits), plain text a PC can read and write:
 *
 *   # Open705 BBS message (MENU > PACKET > BBS)
 *   Number: 42
 *   From: W1AW
 *   To: N0CALL
 *   Subject: Meeting tonight
 *   Read: 0
 *                                    <- an empty line ends the header
 *   The body, as many lines as it has,
 *   each ended with CR LF.
 *
 * The header's lines are "Key: value", the key's case ignored, in any
 * order; '#' lines and keys not known are skipped. From and To must be
 * there and not empty; Subject may be empty; Read is 0 or 1 (0 if missing).
 * The number is the file name's (Number: is written for people and not
 * read back). The body is what follows the empty line: CR LF, LF or CR
 * each end a line (kept as a CR in RAM, as the library has it), a tab is a
 * space, other bytes outside printable ASCII are dropped, and it is cut at
 * 512 bytes. Values are cleaned the same way and cut to their field
 * (from/to 9, subject 40). A file not right is skipped (and said in the
 * log); the others are read. */
#ifndef BBS_MSG_H
#define BBS_MSG_H

#include <stdint.h>
#include "shackbox_bbs.h"
#include "sd_paths.h"

#define BBS_NAME_LEN  13                /* "MSG00042.TXT" and its NUL */
#define BBS_FILE_MAX  2048              /* the longest file read or written */
#define BBS_MSGS      24                /* messages kept in RAM (the newest) */
#define BBS_DELS      16                /* deletions waiting for the card */

/* "MSG00042.TXT" for @number (1..65535) into @out (BBS_NAME_LEN): 0, or
 * -1 for number 0 */
int bbs_msg_name(uint16_t number, char *out);
/* the number of a message file's name (case ignored), or -1 if it is not one */
int bbs_msg_number(const char *name);

/* @m as the file's text into @out (@size bytes): its length, or -1 if it
 * does not fit (nothing usable then) */
int bbs_msg_format(char *out, int size, const sbx_bbs_msg *m);
/* @n bytes of a file into @m (number 0: the caller sets it from the
 * name): 0, or -1 if it is not a message (no empty line after the header,
 * From or To missing) */
int bbs_msg_parse(const char *in, int n, sbx_bbs_msg *m);
/* @src, NUL-ended or @max bytes, cleaned into @dst (@size bytes, NUL-ended):
 * printable ASCII kept, a tab a space, the rest dropped; @keep_cr keeps
 * CR (a line's end). Its length. */
int bbs_clean(char *dst, int size, const char *src, int max, int keep_cr);

/* ------------------------------------------------------------ the mailbox */

/* oldest first, as the library's store has them (sbx_bbs_store_ops) */
struct bbs_box {
    int n;
    sbx_bbs_msg msg[BBS_MSGS];
    uint8_t dirty[BBS_MSGS];            /* to be written to the card */
    uint16_t next;                      /* the number the next one added gets */
    int n_del;
    uint16_t del[BBS_DELS];             /* numbers whose files go */
    uint8_t ready;                      /* the card read (or none): adding allowed */
    uint16_t dropped;                   /* files on the card not kept (more than BBS_MSGS) */
};

void bbs_box_init(struct bbs_box *b);
/* a message read from the card (its number set): in its place by number;
 * the box full, the oldest goes (or this one, if it is older). 0, or -1
 * (number 0, or the same number already in) */
int bbs_box_put(struct bbs_box *b, const sbx_bbs_msg *m);
/* a new message (the library's add, while ready): numbered, to be
 * written; its index, or -1 (not ready, full, numbers used up) */
int bbs_box_add(struct bbs_box *b, sbx_bbs_msg *m);
/* message @i out (its file to go): 0, or -1 (bad index, or the deletions'
 * queue full: try again once the card has caught up) */
int bbs_box_remove(struct bbs_box *b, int i);
/* message @i read (written again if it changes): 0 or -1 */
int bbs_box_set_read(struct bbs_box *b, int i);
int bbs_box_find(const struct bbs_box *b, uint16_t number);    /* its index, or -1 */
/* the card's work: a message to write (copied, its mark cleared) or a
 * number to delete; 1 if there was one */
int bbs_box_take_write(struct bbs_box *b, sbx_bbs_msg *out);
int bbs_box_take_delete(struct bbs_box *b, uint16_t *number);
/* a write that failed: the message (if still there) marked again */
void bbs_box_retry(struct bbs_box *b, uint16_t number);

#endif
