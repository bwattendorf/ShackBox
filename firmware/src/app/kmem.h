/* CW keyer memories (kmem.c), MENU > DIGITAL > KEYER (kmem_ui.c), and a
 * small C API for other pages (the contest page later): the eight
 * templates of the library (shackbox_kmem.h, sbx_kmem_*: {MYCALL} {CALL}
 * {RST} {NR} {EXCH} {NAME} {CLASS} {SECT} {GRID}, cut numbers) kept in
 * \SHACKBOX\CONFIG\KEYER.TXT, and the one way to send one.
 *
 * Sending: kmem_send() is the only call that asks for a memory to go out.
 * Transmit OFF refuses first (TXG_TX_OFF); then the message goes to CW's
 * one way out, cw_key_send() (drivers/cw_key.h: CW keyed per element),
 * which asks for the transmission by radio_tx_ask(CW_KEY_ASK_S,
 * TXG_SRC_CW) only, so the switch, the power ceiling, the SWR trip, the
 * time-out timer, CW's key-down limit and the automatic-transmit
 * watchdog all hold (tools/test_tx_paths.py checks it keys nothing else).
 *
 * The file's text: one memory a line, "1=CQ TEST {MYCALL} TEST" (1..8),
 * '#' comments and blank lines skipped; a memory not in the file keeps
 * the library's default. kmem.c has no card, screen or OS
 * (tests/test_kmem.c). */
#ifndef KMEM_H
#define KMEM_H

#include "cw_key.h"
#include "shackbox_kmem.h"
#include "shackbox_macro.h"

/* every CW text macro and every memory filled in fits CW's one way out */
_Static_assert(SBX_MACRO_TEXT_MAX < CW_KEY_TEXT, "a CW macro must fit cw_key's text");

#define KMEM_N    8                     /* M1..M8 */
#define KMEM_LEN  64                    /* a template's bytes, its NUL counted */
#define KMEM_TEXT_MAX (KMEM_N * (KMEM_LEN + 4) + 128)   /* the file at most */

/* the file's text (@n bytes) into the memories: how many lines were
 * taken; *@bad the lines refused (not "N=", N out of range, or a
 * template the library refuses) */
int kmem_parse(const char *text, int n, int *bad);
/* the memories as the file's text into @out (@cap): its length, -1 if it
 * does not fit */
int kmem_format(char *out, int cap);

/* memory @i (0..7) filled in from @c, cut numbers @cut (SBX_KMEM_CUT_*)
 * into @out: its length, or the library's error (< 0) */
int kmem_text(int i, const struct sbx_kmem_ctx *c, int cut, char *out, int cap);
/* Send memory @i: filled in (as kmem_text) into @out, then sent at @wpm
 * in @mode (the radio's now) by cw_key_send(). A negative answer is
 * kmem_text's error (nothing asked); else the tx_guard_why: TXG_TX_OFF
 * with Transmit OFF (checked first), TXG_NO_MODE outside CW and CW-R,
 * TXG_LOCKED for a speed outside 6..48 WPM or a message still waiting or
 * going out, TXG_OK when the transmission was asked for (tx_guard may
 * still refuse it, and its note says why). */
int kmem_send(int i, const struct sbx_kmem_ctx *c, int cut, int wpm, int mode, char *out, int cap);
/* @i for kmem_send: not a memory but the text already in @out (a text
 * macro, macro_set.h), sent as it is the same way with the same answers;
 * -3 for an empty one, -5 for one not ended within @cap (nothing asked) */
#define KMEM_SEND_TEXT 0x4B54
/* kmem_send's answer for a message longer than CW's one way out takes
 * (cw_key.h CW_KEY_TEXT - 1 characters, KMEM_SEND_MAX): nothing asked */
#define KMEM_TOO_LONG  (-6)
#define KMEM_SEND_MAX  (CW_KEY_TEXT - 1)
/* why kmem_send said TXG_LOCKED, for the screen (#109 A3): KMEM_LOCKED_SPEED
 * when @wpm is outside cw_key's 6..48 WPM, else KMEM_LOCKED_BUSY (a
 * message still waiting or going out) */
enum { KMEM_LOCKED_BUSY, KMEM_LOCKED_SPEED };
int kmem_locked_why(int wpm);
/* the speed SEND keys at: the keyer's own, radio_key.wpm (drivers/radio.h),
 * what the paddle keys at and the console's "keyer" shows: set at start
 * from SETTINGS.BIN's KEY SPEED, 20 when none is saved (main.c), then by
 * KEY SPEED (radio_ui.c) and "keyer wpm N". Never the settings' key_wpm,
 * which holds no speed until KEY SPEED is first turned (multi_saved 0:
 * a new card) */
int kmem_wpm(void);

/* A kmem_send result turned into a plain note code, for a page that may
 * not name the transmit codes itself (the contest page, which the
 * transmit-path audit keeps clear of transmit identifiers,
 * tools/test_tx_paths.py). @r is kmem_send's return, @wpm the speed it was
 * asked at (to tell a speed refusal from a busy one). The detail of a
 * refusal is still on the KEYER page (kmem_tx_why); this is one of: */
enum {
    KMEM_NOTE_SENT,     /* the message went out or waits for the radio task */
    KMEM_NOTE_OFF,      /* SET > Function > Transmit is OFF */
    KMEM_NOTE_NOMODE,   /* not a CW mode now (or a receive-only mode/page) */
    KMEM_NOTE_SPEED,    /* KEY SPEED outside the keyer's range */
    KMEM_NOTE_BUSY,     /* a message is still going out */
    KMEM_NOTE_TOOLONG,  /* longer than the keyer sends at once */
    KMEM_NOTE_BAD,      /* the memory could not be filled in (an empty or unknown field) */
    KMEM_NOTE_REFUSED,  /* transmit refused for another reason (see the KEYER page) */
    KMEM_NOTE_N,
};
int kmem_send_note(int r, int wpm);

/* The KEYER page's TX line (kmem_ui.c): what the last kmem_send came to.
 *   TXG_TX_OFF      Transmit is OFF now (first, SEND or not)
 *   KMEM_TX_NONE    nothing to say: no SEND since kmem_tx_clear, or the
 *                   message is over (sent, or dropped with no reason of
 *                   tx_guard's: the screen's note says why)
 *   TXG_OK          the message waits for the radio task or goes out
 *   another TXG_*   why it was refused: kmem_send's own answer, or
 *                   tx_guard's when the radio task refused it
 *                   (tx_guard_refusals of TXG_SRC_CW since the SEND)
 *   < 0             kmem_text's error (the memory not filled in)
 * Any task; only the last SEND counts. */
#define KMEM_TX_NONE (-100)
int kmem_tx_why(void);
/* forget the last SEND (the page, when it opens) */
void kmem_tx_clear(void);

#endif
