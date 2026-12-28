/* Typing a value in (entry.c): a popup with keys, pushed over whatever is
 * open (popup.h), which stays in sight under it.
 *
 *   UI_ENTRY_CALL    a call sign: 1..0, Q..P, A..L and /, Z..M and -,
 *                    DEL, SPACE, ENT (SET > My Station, the mock-up F)
 *   UI_ENTRY_LINE    a line of text: the same keys, and . , ? beside SPACE;
 *                    up to UI_ENTRY_LINE_MAX; its end in sight. The web
 *                    keyboard types any character, small letters kept
 *   UI_ENTRY_DIGITS  a number: 1..9, 0, DEL, ENT
 *
 *   MY CALL SIGN                          [      VA3BPF_ ]
 *   [1][2][3][4][5][6][7][8][9][0]
 *   [Q][W][E][R][T][Y][U][I][O][P]
 *   [A][S][D][F][G][H][J][K][L][/]
 *   [Z][X][C][V][B][N][M][-][ DEL ]
 *   [       SPACE       ][ ENT ][return]
 *
 * ENT calls @done with what was typed (it may be empty) and closes it; the
 * return key, a touch outside or EXIT close it without. */
#ifndef UI_ENTRY_H
#define UI_ENTRY_H

#include "lvgl.h"

enum ui_entry_kind { UI_ENTRY_CALL, UI_ENTRY_DIGITS, UI_ENTRY_LINE };

#define UI_ENTRY_MAX 24                 /* the most characters there can be */
#define UI_ENTRY_LINE_MAX 72            /* ... in a UI_ENTRY_LINE */

/* @title over it, @initial in the field, at most @max characters */
void ui_entry_open(const char *title, enum ui_entry_kind kind, const char *initial, int max,
                   void (*done)(const char *text));

/* A RADIO-ONLY secret, for a passphrase (the LoTW certificate's, B5.7): the
 * field shows '*' for every character, and the web keyboard is shut out of
 * this popup entirely -- ui_entry_web_open/title/text are empty and every web
 * key is refused -- so the secret is never mirrored to a phone or PC, never in
 * a screen picture of the field, and (as nothing writes it) never in a log,
 * the bug bundle, `get` or a backup. The keys are the call-sign set (A..Z,
 * 0..9, / - space), 24 characters at most: for a password made elsewhere, which
 * may have any character, ui/secret_kbd.h. @done gets the typed text; the caller wipes it after sealing. */
void ui_entry_open_secret(const char *title, const char *initial, int max,
                          void (*done)(const char *text));
/* the same with the digits' keys: a PIN */
void ui_entry_open_secret_digits(const char *title, int max, void (*done)(const char *text));
/* any task: 1 while a secret one is on the screen, and until it has been
 * drawn over. Its field is '*', but the key touched lights up and the length
 * shows: no picture then (secret_kbd.h ui_private() has this too) */
int ui_entry_private(void);

/* After ui_entry_open, for the popup just opened: @watch is called with
 * the text now and after every key, until the popup closes. What it puts
 * into @note (@size bytes) is shown in the title's place, in *@colour
 * (a UI_* colour; the title's cyan if left 0); an empty @note shows the
 * title again. (MENU > DIGITAL > CONTEST: a dupe said as the call is
 * typed.) */
void ui_entry_watch(void (*watch)(const char *text, char *note, int size, uint32_t *colour));

/* what is known of the call typed so far ("Bob, CT"), small and dim at the
 * field's left end; "" none. The popup open now; it goes with the popup.
 * Never part of the text: ENT gives @done what was typed. */
void ui_entry_offer(const char *who);
/* which popup is open: another number each time one opens, 0 none */
int ui_entry_now(void);

/* The web keyboard (app/web_kbd_lv.c), in the gui task. While a popup is
 * open: its title and text; a key typed on the page as if touched here
 * ('0'..'9' always, and for UI_ENTRY_CALL 'A'..'Z' (small letters made
 * capitals), '/', '-', ' '; '\b' DEL; '\n' ENT; 0x1B the return key),
 * 1 if taken. ENT is taken only after ui_entry_web_enter_ok(): the opener
 * calls it, right after ui_entry_open, when its @done sends nothing on
 * the air (a setting, a call sign, a log entry); without it a web ENT is
 * refused and the operator presses ENT on the radio. */
int ui_entry_web_open(void);
void ui_entry_web_enter_ok(void);
int ui_entry_web_enter_is_ok(void);
const char *ui_entry_web_title(void);
const char *ui_entry_web_text(void);
int ui_entry_web_key(int k);

#endif
