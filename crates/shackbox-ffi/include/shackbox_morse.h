/* Morse trainer for ShackBox (shackbox-modes, crates/morse_trainer, the
 * paddle keyer and keyed-input decoder in crates/cw, and
 * crates/shackbox-ffi/src/morse_if.rs).
 *
 * Settings and snapshots, practice text (random groups, Koch lessons,
 * words, abbreviations, call signs, prefixes, made-up QSOs, the operator's
 * own files), the echo trainer, copy scoring, a QSO practice bot, three
 * games, progress and a Morse audiobook reader.
 *
 * NEVER TRANSMITS. Everything here is text, a tone on/off for the SPEAKER
 * sidetone (sbx_cw_sidetone_* in shackbox_cw.h plays text), and scores. It
 * has no key line, PTT or transmit request and never touches sbx_cw_send.
 * Tested on the PC only. Integers and pointers only; one task, never an
 * interrupt. Text out: NUL-terminated, the length returned, -1 when it
 * does not fit in `cap` bytes.
 *
 * Memory: the trainer's whole state (about 9 KB) lives in a work area the
 * caller lends while the trainer is in use (the page open), none of it in
 * a static: sbx_morse_work_init(mem, sbx_morse_work_size()) first,
 * sbx_morse_work_done() before freeing it. With no area lent every call
 * that needs the state does nothing and gives its "none" value (-1, or 0
 * where 0 means none: no tone from _key_tick, no event from _game_event,
 * no new best from _record_scores, no line from _file_error_line; 0 from
 * _get_practice) and writes nothing; the limits, names, characters, Koch
 * lessons, sizes and saved-place bytes need no area. */
#ifndef SHACKBOX_MORSE_H
#define SHACKBOX_MORSE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- the work area ---- */
uint32_t sbx_morse_work_size(void);      /* bytes; any alignment */
/* 0; -1 mem NULL, -2 len too small, -3 an area is lent already */
int  sbx_morse_work_init(void *mem, uint32_t len);
void sbx_morse_work_done(void);          /* every call refuses until the next init */

/* ---- settings (ids for sbx_morse_set / sbx_morse_get) ---- */
#define SBX_MORSE_KEYER_MODE       0  /* 0 iambic A, 1 B, 2 ultimatic, 3 non-squeeze, 4 straight */
#define SBX_MORSE_WPM              1  /* 5..60 */
#define SBX_MORSE_CHAR_WPM         2  /* 0 off, else wpm..60 (Farnsworth) */
#define SBX_MORSE_WEIGHT           3  /* 25..75, 50 standard */
#define SBX_MORSE_PITCH_HZ         4  /* 300..1200 in 10s */
#define SBX_MORSE_VOLUME           5  /* 0..10 */
#define SBX_MORSE_TONE_RISE_MS     6  /* 1..9 */
#define SBX_MORSE_LATCH_DIT_PCT    7  /* iambic B latch point 0..100 in 5s */
#define SBX_MORSE_LATCH_DAH_PCT    8
#define SBX_MORSE_LATENCY          9  /* 0..7 eighths of a dit */
#define SBX_MORSE_AUTOCHAR        10  /* 0 off, 2..4 dits */
#define SBX_MORSE_PADDLE_REVERSE  11
#define SBX_MORSE_EXTRA_CHAR_GAP  12  /* 0..42 dits */
#define SBX_MORSE_EXTRA_WORD_GAP  13  /* 0..98 dits */
#define SBX_MORSE_KOCH_LESSON     14  /* 1..52 */
#define SBX_MORSE_KOCH_ORDER      15  /* 0 ShackBox order, 1 custom (practice set) */
#define SBX_MORSE_CHARSET         16  /* 1 letters 2 digits 4 punctuation 8 prosigns */
#define SBX_MORSE_GROUP_MIN       17  /* 1..6 */
#define SBX_MORSE_GROUP_MAX       18  /* 1..6, >= min */
#define SBX_MORSE_WORD_MAX        19  /* 0 any, 2..8 */
#define SBX_MORSE_CALL_MAX        20  /* 0 any, 3..6 */
#define SBX_MORSE_ABBREV_MAX      21  /* 0 any, 2..6 */
#define SBX_MORSE_CALL_REGION     22  /* 0 all, 1 EU 2 NA 3 SA 4 AF 5 AS 6 OC */
#define SBX_MORSE_MAX_WORDS       23  /* 0 no limit, 5..250 in 5s */
#define SBX_MORSE_EACH_TWICE      24
#define SBX_MORSE_STOP_NEXT_REP   25  /* wait for the operator after each word */
#define SBX_MORSE_DISPLAY         26  /* 0 off, 1 by character, 2 by word */
#define SBX_MORSE_UPPER_CASE      27
#define SBX_MORSE_ECHO_REPEATS    28  /* 0..6, 7 until right */
#define SBX_MORSE_ECHO_ADAPTIVE   29
#define SBX_MORSE_ECHO_STEP       30  /* 1..5 WPM */
#define SBX_MORSE_ECHO_AFTER      31  /* 1..10 right in a row per step up */
#define SBX_MORSE_ECHO_MAX_WPM    32  /* 0 = 60, else 5..60 */
#define SBX_MORSE_ECHO_THINK_S    33  /* 0..20 */
#define SBX_MORSE_ECHO_PROMPT     34  /* 0 sound, 1 screen, 2 both */
#define SBX_MORSE_CONFIRM_TONE    35
#define SBX_MORSE_BOOST_PRACTICE  36  /* 0 off, 1 moderate, 2 strong */
#define SBX_MORSE_RANDOMIZE_FILE  37  /* 0 in order, else skip 0..n lines */
#define SBX_MORSE_GAME_SPEED      38  /* 1..10 */
#define SBX_MORSE_QSO_KIND        39  /* 0 POTA/SOTA, 1 ragchew, 2 contest */
#define SBX_MORSE_QSO_LEVEL       40  /* 0 beginner, 1 intermediate, 2 advanced */
#define SBX_MORSE_CONTEST_EXCH    41  /* 0 RST + zone, 1 RST + serial */
#define SBX_MORSE_KEEP_STATS      42

void sbx_morse_defaults(void);
/* 0, -1 no such setting, -2 out of range (refused, never clamped),
 * -3 conflicts with another setting. */
int  sbx_morse_set(int id, int value);
int  sbx_morse_get(int id);                  /* -1 no such setting */
int  sbx_morse_settings_count(void);
int  sbx_morse_setting_range(int id, int *min, int *max, int *step, int *zero_ok);
int  sbx_morse_setting_name(int id, char *out, int cap);
int  sbx_morse_set_practice(uint64_t mask);  /* bit i = sbx_morse_char(i) */
uint64_t sbx_morse_get_practice(void);
int  sbx_morse_set_call(const char *call);   /* A-Z 0-9 /, up to 10 */
int  sbx_morse_set_name(const char *name);   /* A-Z and space, up to 10 */
int  sbx_morse_settings_bytes(void);
int  sbx_morse_settings_save(uint8_t *out, int cap);
/* 0 loaded, 1 older file (new settings at defaults), 2 damaged: defaults. */
int  sbx_morse_settings_load(const uint8_t *buf, int len);
int  sbx_morse_snap_store(int slot);         /* slots 0..7 */
int  sbx_morse_snap_recall(int slot);
int  sbx_morse_snap_delete(int slot);
int  sbx_morse_snaps_bytes(void);
int  sbx_morse_snaps_save(uint8_t *out, int cap);
int  sbx_morse_snaps_load(const uint8_t *buf, int len); /* slots in use */

/* ---- characters and Koch lessons ---- */
int  sbx_morse_chars(void);
int  sbx_morse_char(int i, char *out, int cap);          /* "A", "<SK>" */
uint64_t sbx_morse_koch_mask(int lesson);
int  sbx_morse_koch_new(int lesson, char *out, int cap); /* the character it adds */

/* ---- practice text ---- */
#define SBX_MORSE_GEN_GROUPS     0
#define SBX_MORSE_GEN_ABBREVS    1
#define SBX_MORSE_GEN_WORDS      2
#define SBX_MORSE_GEN_CALLS      3
#define SBX_MORSE_GEN_PREFIXES   4
#define SBX_MORSE_GEN_MIXED      5
#define SBX_MORSE_GEN_KOCH       6
#define SBX_MORSE_GEN_KOCH_ADAPT 7   /* missed characters more often */
#define SBX_MORSE_GEN_PRACTICE   8
#define SBX_MORSE_GEN_QSO        9   /* made-up QSOs, word by word */
#define SBX_MORSE_GEN_FILE      10   /* the lent training file */
#define SBX_MORSE_GEN_KOCH_NEW  11   /* the lesson's new character */
int  sbx_morse_gen_start(int kind, uint32_t seed, int koch_only);
int  sbx_morse_gen_next(char *out, int cap);   /* 0 = finished */
int  sbx_morse_gen_repeat(char *out, int cap); /* the last item again */
int  sbx_morse_gen_file_line(void);
int  sbx_morse_gen_seek_line(int line);

/* ---- training files (\SHACKBOX\MORSE) ----
 * The buffer stays the caller's and must not change until release or the
 * next lend. Items (lines), or -1 too big (32 KB), -2 none, -3 too many
 * lines (1024), -4 a line too long (120), -5 not plain text, -6 a
 * character with no Morse code, -7 unknown prosign. */
int  sbx_morse_file_lend(const uint8_t *data, int len);
int  sbx_morse_file_error_line(void);
void sbx_morse_file_release(void);

/* ---- echo trainer ---- */
void sbx_morse_echo_start(void);
int  sbx_morse_echo_prompt(const char *item);
/* 1 right, 0 wrong (send again), 2 out of tries (next item), -1 none asked */
int  sbx_morse_echo_answer(const char *text);
int  sbx_morse_echo_wpm(void);

/* ---- paddle / straight key, 1 ms tick: SIDETONE ONLY ---- */
void sbx_morse_key_start(void);                 /* from the settings */
int  sbx_morse_key_tick(int dit, int dah);      /* 1 while the tone sounds */
void sbx_morse_key_flush(void);
int  sbx_morse_key_read(char *out, int cap);    /* text keyed since last read */

/* ---- copy scoring ---- */
typedef struct {
    int sent, errors, cer_permille, right, best_run;
} sbx_morse_copy_t;
int  sbx_morse_copy_score(const char *sent, const char *got, sbx_morse_copy_t *out);

/* ---- QSO practice bot (its replies go to the sidetone) ---- */
void sbx_morse_qso_start(uint32_t seed, int bot_calls);
int  sbx_morse_qso_hear(const char *text);
int  sbx_morse_qso_reply(char *out, int cap);
int  sbx_morse_qso_wpm(void);
int  sbx_morse_qso_state(void);   /* 0 going 1 complete 2 gave up -1 none */
int  sbx_morse_qso_call(char *out, int cap);
/* Copy check of the bot's current over (before the next _hear): which
 * facts it sent, which the copy has, and the copy's error rate against
 * the whole over (statistics counted when keep-stats is on). */
#define SBX_MORSE_FACT_CALL  1
#define SBX_MORSE_FACT_RST   2
#define SBX_MORSE_FACT_NAME  4
#define SBX_MORSE_FACT_QTH   8   /* ragchew: town; POTA: state */
#define SBX_MORSE_FACT_EXCH 16   /* contest number */
typedef struct {
    int sent, right;             /* SBX_MORSE_FACT_* masks */
    sbx_morse_copy_t copy;
} sbx_morse_qso_check_t;
int  sbx_morse_qso_facts(void);                 /* mask, -1 no bot */
int  sbx_morse_qso_fact(int which, char *out, int cap); /* one fact's value */
int  sbx_morse_qso_check(const char *copied, sbx_morse_qso_check_t *out);

/* ---- falling letters (positions in thousandths) ---- */
#define SBX_MORSE_EV_SPAWN   1   /* a = slot: play its Morse */
#define SBX_MORSE_EV_CLEARED 2   /* a = slot, b = points */
#define SBX_MORSE_EV_LANDED  3   /* a = slot */
#define SBX_MORSE_EV_LEVELUP 4   /* a = level */
#define SBX_MORSE_EV_OVER    5
#define SBX_MORSE_EV_STREAK  6   /* a = letters in a row: a little faster */
void sbx_morse_game_start(uint32_t seed);
void sbx_morse_game_tick(int ms);
int  sbx_morse_game_key(const char *text);      /* points, or -1 a miss */
int  sbx_morse_game_letter(int i, char *out, int cap, int *x, int *y);
int  sbx_morse_game_event(int *a, int *b);      /* 0 = none */
int  sbx_morse_game_status(int *score, int *lives, int *level); /* 1 over */
/* Accuracy in thousandths (-1 no game); clean hits in a row in run. */
int  sbx_morse_game_accuracy(int *hits, int *wrong, int *landed, int *run);
/* Save a game in progress (letters in flight dropped) and resume it;
 * a damaged, newer or impossible record is refused (-1). */
int  sbx_morse_game_save_bytes(void);
int  sbx_morse_game_save(uint8_t *out, int cap);
int  sbx_morse_game_load(const uint8_t *buf, int len);

/* ---- memory chain ---- */
void sbx_morse_chain_start(uint32_t seed);
int  sbx_morse_chain_prompt(char *out, int cap);
int  sbx_morse_chain_answer(const char *text);  /* 1 grew, 0 over */
int  sbx_morse_chain_score(void);

/* ---- pileup ---- */
void sbx_morse_pile_start(uint32_t seed);
int  sbx_morse_pile_count(void);
int  sbx_morse_pile_caller(int i, char *out, int cap, int *pitch_offset,
                           int *wpm, int *delay_ms, int *worked);
/* 1 worked (who = caller), 2 call again (who = mask), 0 no match */
int  sbx_morse_pile_answer(const char *text, int *who);
int  sbx_morse_pile_score(void);

/* ---- progress and high scores ---- */
#define SBX_MORSE_BEST_FALLING 0
#define SBX_MORSE_BEST_CHAIN   1
#define SBX_MORSE_BEST_PILEUP  2
#define SBX_MORSE_BEST_QSO     3
#define SBX_MORSE_BEST_ECHO    4   /* WPM */
#define SBX_MORSE_BEST_COPY    5   /* characters right in a row */
int  sbx_morse_record_scores(void);             /* mask of new bests */
int  sbx_morse_best(int slot);
void sbx_morse_reset_scores(void);
void sbx_morse_reset_stats(void);
int  sbx_morse_char_stats(int i, int *tries, int *misses);
int  sbx_morse_set_koch_level(int level);
int  sbx_morse_koch_level(void);
void sbx_morse_add_minutes(int min);
int  sbx_morse_progress_bytes(void);
int  sbx_morse_progress_save(uint8_t *out, int cap);
int  sbx_morse_progress_load(const uint8_t *buf, int len); /* -1: fresh */

/* ---- Morse audiobook (plain .TXT) ----
 * Push the file in pieces; after each push read a sentence if one is
 * ready, then push the bytes not yet used. Save `start` and `chapter` to
 * resume with sbx_morse_book_start. out needs room for 201 bytes. */
void sbx_morse_book_start(uint64_t offset, int chapter);
int  sbx_morse_book_push(const uint8_t *data, int len);    /* bytes used */
void sbx_morse_book_finish(void);
int  sbx_morse_book_sentence(char *out, int cap, uint64_t *start,
                             int *chapter, int *heading);   /* 0 none */
int  sbx_morse_book_back(int n, uint64_t *start, int *chapter);
int  sbx_morse_book_chapter(int chapter, uint64_t *start);
/* Paragraphs, pause, saved places and timing. para: the sentence at the
 * place starts a paragraph (pass it back on resume). */
void sbx_morse_book_start_para(uint64_t offset, int chapter, int para);
void sbx_morse_book_pause(int paused);           /* no sentence while paused */
int  sbx_morse_book_paused(void);
int  sbx_morse_book_paragraph(void);             /* last read starts one */
int  sbx_morse_book_back_para(uint64_t *start, int *chapter, int *para);
int  sbx_morse_book_mark_bytes(void);
int  sbx_morse_book_mark_save(uint8_t *out, int cap);  /* where playing is */
int  sbx_morse_book_mark_encode(uint64_t start, int chapter, int para,
                                uint8_t *out, int cap);
int  sbx_morse_book_mark_load(const uint8_t *buf, int len, uint64_t *start,
                              int *chapter, int *para);  /* -1 damaged */
typedef struct {
    int wpm, char_wpm, weight, extra_char_dits, extra_word_dits; /* for
                                         sbx_cw_sidetone_set_timing */
    int pitch_hz, rise_ms, volume;
} sbx_morse_timing_t;
int  sbx_morse_book_timing(sbx_morse_timing_t *out);

#ifdef __cplusplus
}
#endif

#endif
