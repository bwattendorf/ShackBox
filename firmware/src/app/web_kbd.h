/* The web keyboard (web_kbd.c): a phone's or a
 * laptop's keyboard typing into the radio's text fields over Wi-Fi.
 *
 * The page (wifi/kbd_page.html, GET /kbd) sends the keys as bytes
 * (POST /kbd/keys, behind the console password as the rest of the web
 * page); the Wi-Fi task puts them here (web_kbd_put); the gui task takes
 * them (web_kbd_run) and gives each to the text field that has the focus,
 * through that field's own key function: the on-screen keyboard's text
 * area or the entry popup (web_kbd_lv.c finds it). The page asks what is
 * focused and its text (GET /kbd/state, web_kbd_json).
 *
 * The keys, a byte each:
 *   0x20 .. 0x7E   the character
 *   WK_BACK        Backspace          WK_DEL    Delete
 *   WK_LEFT        cursor left        WK_RIGHT  cursor right
 *   WK_HOME        to the start       WK_END    to the end
 *   WK_ENTER       the field's own Enter (OK)
 *   WK_ESC         the field's own close (cancel): it never sends
 * Anything else is dropped.
 *
 * Safety (Bruce: typing never keys the radio by itself): Enter reaches a
 * field only when the field says its Enter does not transmit
 * (WK_ENTER_OK: a setting, a call sign, a log entry). Every other field's
 * Enter (the PSK, RTTY, Olivia and Hell transmit lines, the BBS's send,
 * the APRS beacon timer, and any field not marked) is held back with a
 * note on the radio and the page: "press OK on the radio" -- the operator's
 * own touch, which then goes through tx_guard, SET > Function > Transmit,
 * the power cap and the watchdog as always. Keys typed while no field is
 * focused are dropped, never kept for the next field. Nothing here logs
 * what is typed, and a password field's text goes to the page as stars. */
#ifndef WEB_KBD_H
#define WEB_KBD_H

#include <stdint.h>

enum {
    WK_HOME = 0x01,
    WK_LEFT = 0x02,
    WK_END = 0x05,
    WK_RIGHT = 0x06,
    WK_BACK = 0x08,
    WK_ENTER = 0x0D,
    WK_ESC = 0x1B,
    WK_DEL = 0x7F,
};

#define WEB_KBD_RING 256                /* keys waiting for the gui task; a power of 2 */
#define WEB_KBD_PUT_MAX 128             /* the most one POST may carry */
#define WEB_KBD_NAME_MAX 40             /* the field's name, as the page shows it */
#define WEB_KBD_TEXT_MAX 128            /* its text, as the page shows it */
#define WEB_KBD_SEEN_MS 4000
/* the JSON at its longest: every byte of the name and text escaped (two) */
#define WEB_KBD_JSON_MAX (2 * (WEB_KBD_NAME_MAX + WEB_KBD_TEXT_MAX) + 100)            /* a page heard from this recently: connected */

/* what the focused field is */
#define WK_PASSWORD 1u                  /* its text is a secret: stars to the page */
#define WK_ENTER_OK 2u                  /* its Enter does not transmit: given to it */

struct web_kbd_field {
    const char *name;                   /* its title (no secret), "" if none */
    unsigned flags;                     /* WK_* */
    void *ctx;
    /* one key: a character 0x20..0x7E or WK_BACK, WK_DEL, WK_LEFT,
     * WK_RIGHT, WK_HOME, WK_END, WK_ESC, and WK_ENTER only with
     * WK_ENTER_OK. After WK_ENTER or WK_ESC the field may be gone: no
     * more keys go to it in this run. */
    void (*key)(void *ctx, int key);
    const char *(*text)(void *ctx);     /* its text now */
};

/* the notes, for the radio's screen and the page */
enum web_kbd_note {
    WK_NOTE_NONE,
    WK_NOTE_NO_FIELD,                   /* keys came with no text field open: dropped */
    WK_NOTE_PRESS_OK,                   /* Enter held back: this field's OK is the operator's */
};

/* -- the Wi-Fi task */
/* @n keys (at most WEB_KBD_PUT_MAX) for the gui task: 0, or -1 if they do
 * not all fit (none taken: the page sends them again) */
int web_kbd_put(const uint8_t *keys, int n, uint32_t now_ms);
/* the state as JSON into @out (@size bytes, WEB_KBD_JSON_MAX is enough): {"field":"NAME","focus":1,"pw":0,"enter":1,"text":"...",
 * "note":N,"seq":S}; its length, or -1 if it does not fit */
int web_kbd_json(char *out, int size, uint32_t now_ms);

/* -- the gui task */
/* the keys waiting, to @f (0: no field focused: they are dropped), then
 * the state the page reads from @f */
void web_kbd_run(const struct web_kbd_field *f, uint32_t now_ms);
/* keys waiting (the gui task looks for the field only then) */
int web_kbd_waiting(void);
/* a page heard from within WEB_KBD_SEEN_MS */
int web_kbd_connected(uint32_t now_ms);
/* "WEB KBD" on the screen: connected, and a text field open for it (a page
 * left open somewhere is not shown over everything) */
int web_kbd_shown(uint32_t now_ms);
/* the latest note and when it came (0: none yet) */
int web_kbd_note(uint32_t *at_ms);

/* the host tests: everything as at power-on */
void web_kbd_reset(void);

#endif
