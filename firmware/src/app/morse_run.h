/* MENU > DIGITAL > MORSE's workings, with no LVGL in them (morse_run.c,
 * docs/MORSE.md), so the host test (tests/test_morse.c) can drive them:
 * a thin layer over shackbox-modes' Morse trainer (shackbox_morse.h,
 * sbx_morse_*), which has the practice text, Koch lessons, echo scoring,
 * the falling-letters game, the keyer and the settings. The GUI task's
 * alone, as the trainer is (one task).
 *
 * Views:
 *   GEN   the generator: groups (the character set setting: letters,
 *         digits, signs), Koch (the lesson's characters), call signs
 *         (made up), common words, abbreviations, or a training file
 *         from \SHACKBOX\MORSE. Each item is shown once it has played.
 *   ECHO  it sends, you key it back (paddle or touch keys); right ones
 *         speed it up (the echo settings), wrong ones are sent again.
 *   KOCH  the lesson, its new character and what has been learned.
 *   GAME  falling letters: key each one before it lands; faster as you
 *         go.
 *   BOOK  a book (a .TXT in \SHACKBOX\MORSE, any size, read a sector at
 *         a time) played sentence by sentence: PLAY / PAUSE (pause stops
 *         at once and goes on from that sentence's start), BACK (the
 *         sentence before), BOOK (the next file). Where it stopped is
 *         kept in BOOK.MRK and taken up again when that book is picked.
 *   SET   the trainer's settings, saved in its own file on the card.
 * Sound: the speaker's side tone only (morse_play.h). NEVER TRANSMITS. */
#ifndef MORSE_RUN_H
#define MORSE_RUN_H

#include <stdint.h>

enum { MR_GEN, MR_ECHO, MR_KOCH, MR_GAME, MR_BOOK, MR_SET, MR_VIEWS };
/* the generator's kinds offered */
enum { MR_K_GROUPS, MR_K_KOCH, MR_K_CALLS, MR_K_WORDS, MR_K_ABBREVS, MR_K_FILE, MR_KINDS };
/* the echo trainer's steps */
enum { MR_E_IDLE, MR_E_SEND, MR_E_LISTEN, MR_E_PAUSE };

#define MR_SHOWN   160                  /* the generator's text shown (the newest) */
#define MR_KEYED   64                   /* the operator's keyed text shown */
#define MR_ITEM    48                   /* one item */
#define MR_NOTE    96
#define MR_ECHO_SILENT_MS 8000          /* no keying this long after a prompt: an empty answer */
#define MR_ECHO_PAUSE_MS  600           /* after an answer, before the next prompt */
#define MR_END_GAP_MS     1500          /* keying stopped this long: the answer is in */
#define MR_BOOK_TEXT      208           /* a book's sentence (the trainer's at most 200) */
#define MR_BOOK_HIST      16            /* sentence starts kept for BACK */
#define MR_BOOK_MARK_EVERY 10           /* sentences played between BOOK.MRK saves */

/* the settings the SET view lists, in its order */
#define MR_SET_ROWS 15
extern const int morse_run_set_ids[MR_SET_ROWS];

struct morse_run {
    int view, running, kind, loaded;
    char shown[MR_SHOWN + 1];           /* GEN: the items played, the newest last */
    char item[MR_ITEM];                 /* GEN / ECHO: being played */
    int playing;                        /* the item is being played */
    char keyed[MR_KEYED + 1];           /* what the operator keyed, the newest last */
    /* ECHO */
    int e_step, e_last, e_right, e_asked, e_wpm;
    uint32_t e_at;                      /* the step's start, ms */
    uint32_t key_at;                    /* the last keyed character, ms */
    /* GAME */
    int g_score, g_lives, g_level, g_over, g_new_best;
    uint32_t g_at;
    /* the training file */
    int file_i, file_items;             /* the name picked (-1 none), its items (0 none lent) */
    char file_name[9];
    /* BOOK */
    char b_name[9];                     /* the book, NAME of NAME.TXT ("" none) */
    int b_i;                            /* its place in the card's list (-1 not listed yet) */
    uint32_t b_start;                   /* the sentence playing's (or to go on from) offset */
    int b_chapter;                      /* ... and chapter */
    uint32_t b_next;                    /* the next byte to read from the card */
    uint32_t b_asked;                   /* the piece asked for (while b_wait) */
    int b_wait, b_eof, b_finished;      /* a piece asked; the last read; the trainer told */
    int b_used, b_have;                 /* the piece's bytes pushed, held */
    int b_sounding, b_pending;          /* the sentence is playing; is to be queued */
    int b_heading, b_played, b_end;     /* a heading; sentences since the mark; the book's end */
    int b_mark_due;                     /* BOOK.MRK to be written once the card is free */
    char b_text[MR_BOOK_TEXT];          /* the sentence */
    uint32_t b_hist[MR_BOOK_HIST];      /* the starts of the sentences taken, the newest last */
    int b_hist_ch[MR_BOOK_HIST], b_hist_n;
    int b_list_for_book;                /* the card's list asked by BOOK */
    /* a note for the screen: a tr() id, or text when note_id is 0 */
    int note_id;
    char note[MR_NOTE];
    int dirty;                          /* settings or progress changed: save on close */
    uint32_t opened_at, practice_ms;
};
extern struct morse_run morse_run;

void morse_run_open(uint32_t now);      /* the page opened: settings read, practice on */
void morse_run_poll(uint32_t now);      /* often (every GUI update) */
void morse_run_close(uint32_t now);     /* the page closed: saved, practice off */
/* 1 while the trainer's memory is lent (the heap's, from open to close);
 * 0 when the heap had not the room as the page opened: nothing works then
 * and the page says so (STR_MORSE_NO_ROOM) */
int morse_run_ready(void);

void morse_run_view(int v);             /* a view picked: what ran stops */
void morse_run_start(uint32_t now);     /* START in GEN, ECHO or GAME */
void morse_run_stop(void);
void morse_run_kind_next(void);         /* GEN's KIND key */
void morse_run_file_next(void);         /* the next training file on the card */
/* SET: row @row's setting stepped by @dir (+1 / -1): 0, or the
 * trainer's refusal (sbx_morse_set) */
int morse_run_adjust(int row, int dir);
/* the setting's value as shown ("IAMBIC B", "25 WPM", "OFF") into @out */
void morse_run_value_text(int row, char *out, int cap);
int morse_run_row_name(int row);        /* its tr() id */
void morse_run_koch(int dir);           /* KOCH: the lesson -1 / +1 */
/* the trainer's settings to the side tone (after a change) */
void morse_run_tone(int wpm);
void morse_run_book_next(void);         /* BOOK's BOOK key: the next file on the card */
void morse_run_book_back(void);         /* BOOK's BACK key: the sentence before */
int morse_run_kind_name(int kind);      /* a tr() id */

#endif
