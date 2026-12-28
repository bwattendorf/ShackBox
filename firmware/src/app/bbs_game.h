/* The BBS's games (bbs_game.c), for a caller over packet (bbs_cmd.h's G)
 * or the operator on the BBS page's LOCAL. Pure: the card and the memory
 * come through struct bbs_io, so the host tests play them.
 *
 *   - text adventures: every *.Z3 in the BBS's folder on the card (Zork I,
 *     II and III come with ShackBox: MIT, Microsoft 2025; docs/BBS.md),
 *     played by zmach.c. SAVE and RESTORE keep one game a caller and
 *     adventure on the card; leaving, or a lost connection, keeps the game
 *     too, and the next G goes on from there ("/NEW" starts over);
 *   - four short ones built in: GUESS, HANGMAN, TICTAC, LANDER.
 *
 * A line "/Q" leaves any game. */
#ifndef BBS_GAME_H
#define BBS_GAME_H

#include <stdint.h>
#include "zmach.h"

struct bbs_out { char *p; int n, size; };
void bbs_out_s(struct bbs_out *o, const char *s);
void bbs_out_f(struct bbs_out *o, const char *fmt, ...);

struct bbs_file { char name[13]; uint32_t size; };

enum { BBS_IO_LIST,                     /* the files ending in .@name into @buf (@n struct bbs_file): how many */
       BBS_IO_READ,                     /* @name into @buf (@n bytes, a multiple of 512): its size */
       BBS_IO_WRITE,                    /* @name from @buf, @n bytes: 0 */
       BBS_IO_DEL };                    /* @name gone: 0 */
#define BBS_IO_BUSY (-10000)

/* what the BBS's commands ask of the radio. One card job at a time: ask()
 * 0 (or -1: not now), then done() BBS_IO_BUSY until it gives the answer
 * once, a number as above or an E_ code (< 0). @buf stays the job's until
 * then. */
struct bbs_io {
    int (*ask)(int op, const char *name, void *buf, uint32_t n);
    int (*done)(void);
    void *(*mem)(uint32_t n);           /* 0: no room */
    void (*gone)(void *p);
    uint32_t (*seed)(void);
    int (*heard)(int i, char *out, int size);   /* J's and U's line @i: 0, or -1 no more */
    int (*users)(int i, char *out, int size);
    void (*talk)(const char *line);     /* a line for the operator */
};

struct bbs_game {
    const struct bbs_io *io;
    uint8_t kind;                       /* 0 none, else GAME_* (bbs_game.c) */
    uint8_t st, closing, fresh, width, nw;
    char caller[10], name[13];
    int col;
    char word[80];                      /* a word on its way out */
    uint32_t rnd;
    /* an adventure's */
    uint8_t *story, *orig, *keep;
    uint32_t size, keep_n;
    struct zmach *z;
    /* a short game's */
    int a, b, c;
    char t[16];
};

#define BBS_FILES 12

/* the menu for @f, the card's adventures */
void bbs_game_menu(const struct bbs_file *f, int n, struct bbs_out *o);
/* @what "2" or "ZORK2": begun: 0; -1 no such game, -2 no room for it */
int bbs_game_start(struct bbs_game *g, const struct bbs_io *io, const char *what, const struct bbs_file *f, int n,
                   const char *caller, int width);
int bbs_game_on(const struct bbs_game *g);      /* 1 until it is over, its card work too */
int bbs_game_wants(const struct bbs_game *g);   /* 1: a line may come now */
void bbs_game_line(struct bbs_game *g, const char *line, struct bbs_out *o);
void bbs_game_poll(struct bbs_game *g, struct bbs_out *o);
void bbs_game_leave(struct bbs_game *g);        /* the caller is gone, or said /Q: kept, then over */

#endif
