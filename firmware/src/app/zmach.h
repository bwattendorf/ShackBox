/* A player for text adventures in the Z-machine's version 3 form (*.Z3:
 * Zork I, II and III, and others), for the BBS's games (bbs_game.h).
 * Written from the public description, "The Z-Machine Standards Document"
 * 1.1 (Graham Nelson and others); no other player's code was used.
 *
 * Pure: no card, no task, no allocation. The caller reads the story file
 * into memory (it is written to: its first part is the game's own memory),
 * gives a copy's room for that part, and runs the machine a slice at a
 * time. What a story or a saved game holds is not trusted: every address,
 * the stack and the calls are checked, and a bad one stops the game with
 * ZM_ERROR, nothing worse. The status line is not shown (SCORE says it). */
#ifndef ZMACH_H
#define ZMACH_H

#include <stdint.h>

#define ZM_STACK   1024                 /* words */
#define ZM_CALLS   64                   /* routines in one another */
#define ZM_OUT     4096                 /* text waiting to be taken */
#define ZM_OUT_GO  2048                 /* it runs on only with this much waiting or less */
#define ZM_DYN_MAX (32u * 1024u)        /* a game's own memory at most */
#define ZM_SIZE_MAX (128u * 1024u)      /* a version 3 story at most */

enum { ZM_RUN,                          /* call zm_run again */
       ZM_READ,                         /* waits for a line: zm_line */
       ZM_SAVE, ZM_RESTORE,             /* the game asks: zm_state_* then zm_result */
       ZM_QUIT, ZM_ERROR };

struct zm_call {
    uint32_t pc;                        /* where it goes on */
    uint16_t sp;                        /* the stack as it was */
    uint8_t store, n;                   /* the result's variable; how many locals */
    uint16_t loc[15];
};

struct zmach {
    uint8_t *mem;                       /* the story */
    uint8_t *orig;                      /* its first zm_dyn_size bytes as the file has them */
    uint32_t size, dyn;
    uint32_t pc;
    uint16_t obj, glob, abbr, dict;
    uint16_t text, parse;               /* the read's, while ZM_READ */
    uint16_t sp, depth;
    uint16_t stack[ZM_STACK];
    struct zm_call call[ZM_CALLS];      /* call[0]: the game's own, no locals */
    uint32_t rnd;
    uint16_t rnd_n, rnd_max;            /* a seeded game: counts 1..max (standard, 2.4) */
    uint8_t state, sum_ok, quiet;       /* quiet: the screen's stream switched off */
    uint16_t tab, tab_n;                /* output stream 3: into memory */
    int out_n;
    char out[ZM_OUT];                   /* lines end in CR */
};

/* the story's own memory's size, from its first 64 bytes: 0 if @mem
 * (@size bytes) is not a version 3 story */
uint32_t zm_dyn_size(const uint8_t *mem, uint32_t size);
/* begin: @orig has zm_dyn_size bytes of room. 0, or -1 (not a story) */
int zm_open(struct zmach *z, uint8_t *mem, uint32_t size, uint8_t *orig, uint32_t seed);
void zm_restart(struct zmach *z);
/* at most @steps instructions: the state */
int zm_run(struct zmach *z, int steps);
/* the line typed, while ZM_READ */
void zm_line(struct zmach *z, const char *line);
/* after ZM_SAVE or ZM_RESTORE: how it went (a restore that went well is
 * zm_state_get's own, then zm_result(z, 1)) */
void zm_result(struct zmach *z, int ok);
/* the text waiting, at most @size bytes: how many (taken out) */
int zm_take(struct zmach *z, char *to, int size);

/* the game as it stands (ZM_READ or ZM_SAVE) into @to: its length, or -1
 * (no room, or not now); and back: 0, or -1 (another game's, damaged:
 * nothing changed). ZM_STATE_MAX is always room enough for a game whose
 * memory is @dyn bytes. */
#define ZM_STATE_MAX(dyn) (64u + ZM_STACK * 2u + ZM_CALLS * 38u + (dyn) + (dyn) / 2u + 8u)
int zm_state_put(const struct zmach *z, uint8_t *to, uint32_t room);
int zm_state_get(struct zmach *z, const uint8_t *from, uint32_t n);

#endif
