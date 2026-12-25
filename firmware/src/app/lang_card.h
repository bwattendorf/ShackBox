/* The screen's words in another language (docs/LANGUAGES.md): the card's
 * translation file, read once at start into ui/lang.c's table. No file:
 * English, nothing said. A file it cannot use: English, and one W line in
 * the log saying why; bad lines in a file it uses: English for those keys,
 * the count and the first in one W line. A file used: an I line.
 *
 * Memory: none without a file. With one, it is read twice: counted, then
 * into heap memory of just the size it needs (LANG_MEM, at most 40 KB of
 * text and 2 bytes a string), kept for good; no room for that, English
 * and a W line. About 3 KB more is borrowed while it reads, and given
 * back.
 *
 * Its letters: a translation with characters the built-in fonts lack
 * (lang.h lang_builtin) is used only with its font, \IC-705\LANG.FNT
 * (LANG_FONT_NAME, ui/lang_font.h), read between the counting and the
 * reading into heap memory, a block a size, and made the built-in fonts'
 * fallback, kept for good. No font, or one that is bad, too big or finds
 * no room: English, nothing kept, one W line. A plain translation reads
 * no font.
 *
 * The file's place: \IC-705\LANG.TXT for now, its name LANG_CARD_NAME in
 * fs/sd_paths.h with the card's other names; one language on the card.
 * Read only when SET > Display > Language chooses it (lang_card_load_if).
 * To become \SHACKBOX\LANG\<code>.TXT. */
#ifndef APP_LANG_CARD_H
#define APP_LANG_CARD_H

#include "sd_paths.h"                           /* LANG_CARD_NAME, in \IC-705 */
#include "settings.h"                           /* LANG_SAVED_CARD */

#define LANG_CARD_MAX  (256 * 1024)             /* a bigger file is not one of these */

/* the remote task, once the card is open, before ui_cmd_started(): 1 if
 * a translation is now in use (the main screen, built before it, wants
 * building again), 0 if not */
int lang_card_load(void);

/* SET > Display > Language (settings byte 933, LANG_SAVED_CARD): English,
 * the default, or the card's LANG.TXT, used from the next start. */
enum { LANG_C_NONE, LANG_C_OFF, LANG_C_ON, LANG_C_BAD };
/* the card's language at this start: no LANG.TXT (NONE), there but
 * English chosen (OFF), in use (ON), chosen but not usable (BAD: the log
 * says why) */
int lang_card_state(void);
/* the remote task, in lang_card_load's place: the file read only when
 * @use (lang_card_chosen); else only looked for. As lang_card_load. */
int lang_card_load_if(int use);
/* the saved byte: 1 the card's language chosen */
int lang_card_chosen(int saved);
/* the saved byte after the row's key @card (1 the card's, 0 English) is
 * touched with the card's language in @state: the card's only when its
 * file is there; English always */
int lang_card_pick(int state, int card, int saved);

#endif
