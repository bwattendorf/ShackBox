/* The BBS's commands over a packet link (bbs_cmd.c), apart from the link
 * and the tasks so the host tests check it: what a caller types, line by
 * line, and what the BBS says back, on the mailbox (the store bbs.c gives,
 * bbs_store(): the messages kept on the card as before). Lines end in CR
 * both ways (LF and CR LF are taken too); printable ASCII only.
 *
 *   L        the list: the caller's mail, mail the caller sent, and mail
 *            to ALL (the owner, My Call: everything), newest last;
 *            N marks mail for the caller not yet read
 *   R n      message n read (marked read when it is for the caller)
 *   S call   a message to @call (a call sign, its SSID dropped, or ALL):
 *            the subject on the next line, then the body, ended by a line
 *            "/EX"; kept on the card
 *   K n      message n deleted (the caller's own, sent or received; the
 *            owner any), its file too
 *   B        goodbye: "73 de <BBS call>", then the link closes (the
 *            caller of bbs_cmd_bye)
 *   H, ?     the commands
 * The caller sees nothing it may not: another station's private mail is
 * "No message n". */
#ifndef BBS_CMD_H
#define BBS_CMD_H

#include <stdint.h>
#include "shackbox_bbs.h"

#define BBS_CMD_LINE 80                 /* a line's characters kept; the rest dropped */
#define BBS_CMD_LIST 12                 /* L: the newest this many */

enum { BBS_CMD_READY, BBS_CMD_SUBJECT, BBS_CMD_BODY, BBS_CMD_BYE };

struct bbs_cmd {
    const sbx_bbs_store_ops *ops;
    char caller[10];                    /* base call, upper case */
    char call[10];                      /* the BBS's, "N0CALL-1" */
    char owner[10];                     /* base call */
    uint8_t state;
    uint8_t cr;                         /* the last byte was CR (an LF after it is not a line) */
    int n;
    char line[BBS_CMD_LINE + 1];
    sbx_bbs_msg draft;
};

/* A caller connected: @caller "K1ABC-7", @call the BBS's, @owner My Call.
 * The welcome into @out (at most @size bytes, not NUL-ended): its length. */
int bbs_cmd_begin(struct bbs_cmd *c, const sbx_bbs_store_ops *ops, const char *caller,
                  const char *call, const char *owner, char *out, int size);
/* @n bytes from the caller; what to send back into @out (at most @size,
 * not NUL-ended, cut if more): its length. Nothing after B. */
int bbs_cmd_input(struct bbs_cmd *c, const char *in, int n, char *out, int size);
int bbs_cmd_bye(const struct bbs_cmd *c);   /* 1: the caller said B */

#endif
