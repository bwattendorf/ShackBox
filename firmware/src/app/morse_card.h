/* MENU > DIGITAL > MORSE's files on the card (morse_card.c,
 * docs/MORSE.md), all in \SHACKBOX\MORSE (\IC-705 on a card without it):
 *
 *   TRAINER.SET   the trainer's settings: shackbox-modes' own file
 *                 (sbx_morse_settings_save, "MT", a version, the values,
 *                 CRC-32). Not in SETTINGS.BIN: no byte of it is used. A
 *                 missing, damaged or newer file loads as the defaults;
 *                 an older one keeps its values, the new ones defaulted.
 *   PROGRESS.BIN  tries and misses per character, Koch level, minutes,
 *                 high scores (sbx_morse_progress_save, "MP", CRC-32)
 *   SCORES.TXT    the same for you to read, written whole each time (at
 *                 most MORSE_SCORES_MAX bytes), never appended
 *   NAME.TXT      your training files (words, calls, QSO texts), one item
 *                 a line, read only; at most MORSE_FILE_MAX bytes: a
 *                 bigger one is refused before it is read, a bad one by
 *                 the trainer with its line (sbx_morse_file_lend)
 *
 * As theme_card.h: the GUI task asks, the remote task (the card's owner)
 * does the job at its next turn, and the GUI task reads the outcome once
 * morse_card_state() is no longer MORSE_C_BUSY. The library is called
 * by the GUI task only: it makes the bytes to save and takes the bytes
 * read. RAM: the names and two small blocks; a training file from the
 * heap while it is in use (morse_card_release gives it back). */
#ifndef MORSE_CARD_H
#define MORSE_CARD_H

#include <stdint.h>
#include "sd_paths.h"                   /* the names: SDP_MORSE_* */

#define MORSE_FILE_MAX   32768          /* a training file's most bytes (the trainer's limit) */
#define MORSE_SCORES_MAX 2048           /* SCORES.TXT's most bytes */
#define MORSE_BLOB_MAX   1024           /* TRAINER.SET's or PROGRESS.BIN's most bytes */
#define MORSE_NAMES      16             /* training files listed; more are not */
#define MORSE_NAME_MAX   8              /* NAME of NAME.TXT */

enum {
    MORSE_C_IDLE,                       /* nothing asked */
    MORSE_C_BUSY,                       /* asked; the remote task's turn */
    MORSE_C_LOADED,                     /* TRAINER.SET and PROGRESS.BIN read (either may be missing) */
    MORSE_C_SAVED,                      /* the three written */
    MORSE_C_LISTED,                     /* the training files listed */
    MORSE_C_READ,                       /* a training file read: morse_card_file() */
    MORSE_C_NOFILE,                     /* no such file */
    MORSE_C_NOCARD,                     /* no card */
    MORSE_C_TOOBIG,                     /* bigger than MORSE_FILE_MAX: not read */
    MORSE_C_EMPTY,                      /* an empty file */
    MORSE_C_NOMEM,                      /* no heap for it */
    MORSE_C_ERROR,                      /* the card said no */
};

/* @name is a training file's NAME: 1 to 8 of A-Z 0-9 _ -, not SCORES.
 * Here, not in morse_card.c, so that transfer.c's put (the remote task)
 * checks a training file's name as the trainer does. */
static inline int morse_name_ok(const char *name)
{
    static const char own[] = "SCORES";     /* SCORES.TXT: the trainer's own file */
    int n = 0, same = 1;

    for (; name[n]; n++) {
        char c = name[n];

        if (n >= MORSE_NAME_MAX ||
            !((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return 0;
        if (n >= (int)sizeof own - 1 || c != own[n])
            same = 0;
    }
    return n > 0 && !(same && n == (int)sizeof own - 1);
}

/* ---- the GUI task */
void morse_card_load(void);             /* TRAINER.SET and PROGRESS.BIN read */
/* the settings' and progress's bytes and SCORES.TXT's text written (copied
 * here first: the caller's may go at once). -1 if too big, or busy. */
int morse_card_save(const uint8_t *set, int set_n, const uint8_t *prog, int prog_n, const char *scores);
void morse_card_list(void);
void morse_card_read(const char *name); /* NAME.TXT into the heap (the last one given back first) */
int morse_card_state(void);
/* MORSE_C_LOADED: the bytes read (0 for a missing file) */
const uint8_t *morse_card_settings(int *n);
const uint8_t *morse_card_progress(int *n);
int morse_card_count(void);             /* MORSE_C_LISTED: names */
const char *morse_card_name(int i);     /* ... the i-th, "" past them */
/* MORSE_C_READ: the file's bytes, kept until morse_card_release (or the
 * next read) */
const uint8_t *morse_card_file(int *n);
void morse_card_release(void);          /* the file's heap given back */
void morse_card_done(void);             /* an outcome taken: idle again */

/* SCORES.TXT's text into @out (at most @cap - 1 bytes, whole lines): the
 * trainer's high scores, Koch level, minutes and per-character tries and
 * misses (sbx_morse_*; the GUI task). Its length. */
int morse_scores_text(char *out, int cap);

/* ---- the remote task */
void morse_card_poll(void);

#endif
