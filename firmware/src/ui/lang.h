/* The screen's words (docs/LANGUAGES.md): every text the pages show comes
 * from one table, English built in (ui/lang/en.txt, made into str_id.h and
 * str_en.c by tools/lang.py), with a translation read from the card on top
 * (lang_begin/lang_feed/lang_end; app/lang_card.c reads the file).
 *
 *   lv_label_set_text(l, tr(STR_MENU_SET));
 *   format(t, sizeof t, tr(STR_MENU_NOT_YET), name);     -- "%s: not yet"
 *   const uint16_t names[] = { STR_A, STR_B };  ...  tr_id(names[i])
 *       (0, STR_NONE, is no string: a designated table's gaps stay 0)
 *
 * tr(STR_X) hands gcc the English text too (format_arg), so a call that
 * uses it as a printf format is checked against its arguments as a literal
 * would be; a translation is taken only if its % conversions are the same
 * as the English's, in the same order (lang_fmt_same). No RAM copy of the
 * English: tr() points into the table.
 *
 * Only the gui task calls tr(). The translation is loaded once, at start,
 * by the remote task (the card's owner), before lang_end() makes it
 * visible; it is never changed after that. */
#ifndef LANG_H
#define LANG_H

#include <stdint.h>
#include "str_id.h"

/* the most text a translation may have, every string's bytes with its
 * NUL. The English is about 18 KB key by key; Japanese, 3 bytes a
 * character in UTF-8 and about half the characters, runs 1.3 to 1.8 times
 * that. 88 KB: every branch's strings together came to 53 KB of
 * Japanese on 2026-12-18 (48 KB until then), 63 KB on 2026-12-24 when the
 * online update's page came (66 KB with it), and room for strings still to
 * come (docs/LANGUAGES.md). 63 KB until then, under 64 KB for the table's
 * 16-bit offsets; 32-bit since (2 bytes more a string, in the heap only
 * while a translation is in use). 112 KB since LOG SEND's screens
 * (2026-12-26: 95 KB of Japanese), 144 KB since rc.3's pages (2026-12-28:
 * 113 KB, the last 31 lines refused). It is a cap, not a size: ShackBox keeps
 * its own words only, a card app has the whole file in its 1 MB heap. */
#define LANG_ARENA     (144 * 1024)
#define LANG_BASE_TABLE_MAX (11 * 1024) /* ShackBox's own table at the most (lang.c) */
/* the memory a translation with @text bytes of text takes: its table (an
 * offset a string) and its text; taken from the heap only when there is
 * one (app/lang_card.c), none at all with no file. The table has a slot a
 * string, but only for the strings this build can show: ShackBox's APP.BIN
 * links str_en_base.c (lang_str_n = STR_N_BASE, the base ids; the card
 * apps' words are skipped) and a card app links str_en.c (lang_str_n =
 * STR_N, the whole shared table). So ShackBox's table stays small although
 * the one translation file holds every app's words (docs/LANGUAGES.md).
 * lang_str_n is a link-time constant, so LANG_MEM is not a constant
 * expression; a buffer sized for the worst case uses LANG_MEM_MAX. */
extern const unsigned lang_str_n;
#define LANG_MEM(text)     ((uint32_t)lang_str_n * 4u + (uint32_t)(text))
#define LANG_MEM_MAX(text) ((uint32_t)STR_N * 4u + (uint32_t)(text))
#define LANG_LINE_MAX  480              /* a line of the file, its end not counted */
#define LANG_KEY_MAX   40               /* a key's characters */

/* string @id: the translation's, else the English; "" for STR_NONE (a
 * table's gap) or an @id out of range */
const char *lang_str(unsigned id);

static inline const char *lang_str_(unsigned id, const char *en) __attribute__((format_arg(2)));
static inline const char *lang_str_(unsigned id, const char *en)
{
    (void)en;
    return lang_str(id);
}
#define tr(id)    lang_str_((id), id##_EN)
#define tr_id(id) lang_str(id)

/* the built-in English, generated (str_en.c) */
extern const char lang_en_pool[];
/* where string @id (under STR_N) begins in it: the table's own file's, whose offsets are 16
 * bits in ShackBox's (RAM) and 32 in the whole one, over 64 KB of text */
uint32_t lang_en_off(unsigned id);
extern const uint32_t lang_key_hash[STR_N - 1]; /* the keys' FNV-1a hashes, id 1 first */
const char *lang_en(unsigned id);

/* 1 if @a and @b take the same printf arguments: the same conversions in
 * the same order (flags, widths and precisions may differ; a * width or
 * precision counts as an argument; a % that starts no conversion counts
 * as itself, so "50%" matches "50 %"); 0 if not */
int lang_fmt_same(const char *a, const char *b);
/* 1 if @s (@n bytes) is well-formed UTF-8 */
int lang_utf8_ok(const uint8_t *s, uint32_t n);

/* A translation file read in pieces of any size (lang.c, tested by
 * tests/test_lang.c): one KEY=text a line, # comments, \n and \\ in the
 * text. A bad line is skipped and English used for its key; a file with a
 * NUL byte, or more bad lines than good ones, or none good, is not used
 * at all. */
struct lang_load {
    char line[LANG_LINE_MAX + 1];
    uint8_t seen[(STR_N + 7) / 8];      /* the keys taken */
    uint32_t *at;                       /* where it goes; 0: only counted */
    char *text;
    uint32_t room;                      /* text's bytes */
    uint32_t len, lineno, used;
    int over;                           /* the line is too long: skipped to its end */
    int good, bad, nul, start, refused;
    int beyond;                         /* a string taken has a character the built-in fonts lack */
    char why[96];                       /* the first problem, for the log */
};
/* A file is read twice: with @mem 0, only counted (lang_end's answer and
 * l->used, the text's bytes, at most LANG_ARENA); then into @mem,
 * LANG_MEM(l->used) bytes, 4-byte aligned, which lang_end() makes the
 * translation in use: it is kept for good. 0, or -1 if a translation is
 * already in use (it is never replaced) or @mem is too small for the
 * table. */
int lang_begin(struct lang_load *l, void *mem, uint32_t size);
void lang_feed(struct lang_load *l, const uint8_t *data, uint32_t n);
/* the strings taken, or -1: none used, why in l->why. l->bad lines were
 * skipped (l->why the first). Read into memory, the translation is now in
 * use; counted, nothing changes */
int lang_end(struct lang_load *l);
int lang_active(void);
/* 1 if code point @cp is in every built-in text font (ui/fonts: printable
 * ASCII and ° ± · ← → ▲ ▼ ◀ ▶; tools/test_lang_font.py checks this list
 * against the fonts). A translation with other characters needs the
 * card's font (ui/lang_font.h, app/lang_card.c): l->beyond. */
int lang_builtin(uint32_t cp);
void lang_forget(void);                 /* tests only: back to English */

#endif
