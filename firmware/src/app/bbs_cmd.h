/* The BBS's commands over a packet link (bbs_cmd.c), apart from the link
 * and the tasks so the host tests check it: what a caller types, line by
 * line, and what the BBS says back, on the mailbox (the store bbs.c gives,
 * bbs_store(): the messages kept on the card as before). Lines end in CR
 * both ways (LF and CR LF are taken too); printable ASCII only.
 *
 * Mail (a message to a call is private; one to a name without a digit,
 * ALL or a topic, is a bulletin everybody may read):
 *   L [n]    the list: the caller's mail, mail the caller sent and the
 *            bulletins (the owner, My Call: everything), the newest n (12)
 *            last; N marks mail for the caller not yet read
 *   LM LN LB only mail to the caller, only the new, only bulletins
 *   R n      message n read (marked read when it is for the caller); RM the
 *            caller's next new one
 *   S call   a message to @call (a call sign, its SSID dropped, or ALL; SP
 *            too): the subject on the next line, then the body, ended by a
 *            line "/EX"; kept on the card. SB topic a bulletin; SR n a
 *            reply to message n (without n the last one read)
 *   K n      message n deleted (the caller's own, sent or received; the
 *            owner any), its file too; KM all the caller's read mail
 * The rest (needs bbs_cmd_io):
 *   G        the games (bbs_game.h); "G n" or "G name" plays; "/Q" leaves
 *   W, D n   the text files on the card for callers (*.TXT in the BBS's
 *            folder); file n read
 *   J, U     stations heard; the BBS's last callers
 *   T        the operator called to talk, "/Q" ends it
 *   I        about this station (INFO.TXT)
 *   V        the version
 *   B        goodbye: "73 de <BBS call>", then the link closes (the
 *            caller of bbs_cmd_bye)
 *   H, ?     the commands; HL each in a line
 * Whole words are taken too (LIST, READ 3, GAMES, BYE), and "R3".
 * The caller sees nothing it may not: another station's private mail is
 * "No message n". */
#ifndef BBS_CMD_H
#define BBS_CMD_H

#include <stdint.h>
#include "bbs_game.h"
#include "shackbox_bbs.h"

#define BBS_CMD_LINE 80                 /* a line's characters kept; the rest dropped */
#define BBS_CMD_LIST 12                 /* L: the newest this many */

#define BBS_CMD_ROOM 2048               /* bbs_cmd_input's and bbs_cmd_poll's @out: at least this */

enum { BBS_CMD_READY, BBS_CMD_SUBJECT, BBS_CMD_BODY, BBS_CMD_BYE,
       BBS_CMD_TALK,                    /* lines to the operator */
       BBS_CMD_GAME,                    /* lines to the game */
       BBS_CMD_LISTING,                 /* the card's files asked for */
       BBS_CMD_LOADING,                 /* a file being read */
       BBS_CMD_FILE };                  /* ... and sent */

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
    uint16_t last;                      /* the last message read, for SR */
    uint8_t what, ended, width;         /* LISTING's command; the caller gone */
    char arg[14];
    const struct bbs_io *io;
    struct bbs_file files[BBS_FILES];
    char *file;                         /* a file being sent */
    int file_n, file_at;
    struct bbs_game game;
};

/* A caller connected: @caller "K1ABC-7", @call the BBS's, @owner My Call.
 * The welcome into @out (at most @size bytes, not NUL-ended): its length. */
int bbs_cmd_begin(struct bbs_cmd *c, const sbx_bbs_store_ops *ops, const char *caller,
                  const char *call, const char *owner, char *out, int size);
/* @n bytes from the caller; what to send back into @out (at most @size,
 * not NUL-ended, cut if more): its length. Nothing after B. */
int bbs_cmd_input(struct bbs_cmd *c, const char *in, int n, char *out, int size);
/* the card, the games and the rest from now on; @width: a game's lines
 * broken at this many characters. After bbs_cmd_begin. */
void bbs_cmd_io(struct bbs_cmd *c, const struct bbs_io *io, int width);
/* every 100 ms or so, also after bbs_cmd_end: what is under way goes on;
 * its text into @out as bbs_cmd_input's */
int bbs_cmd_poll(struct bbs_cmd *c, char *out, int size);
/* 1: no input now (give it one line at a time and ask between) */
int bbs_cmd_busy(const struct bbs_cmd *c);
/* the caller is gone: a game is kept; no new bbs_cmd_begin until
 * bbs_cmd_over() says all is done */
void bbs_cmd_end(struct bbs_cmd *c);
int bbs_cmd_over(const struct bbs_cmd *c);
int bbs_cmd_bye(const struct bbs_cmd *c);   /* 1: the caller said B */

#endif
