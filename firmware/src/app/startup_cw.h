/* SET > Display > Start-up Morse (startup_cw.c, docs/MENUS.md): a greeting
 * played in Morse at power-up, "HAPPY HOLIDAYS DE <my call>" unless another text is
 * set, on the SPEAKER ONLY. NEVER TRANSMITS: receive-side audio only,
 * through MENU > DIGITAL > MORSE's side tone line (morse_play.h: the DSP
 * plays the ARM's sound in place of the receive audio, at the AF gain, and
 * refuses it while transmitting). Nothing here names a transmit entry
 * point (tools/test_tx_paths.py checks).
 *
 * When it plays (Bruce, 2026-12-18 and 2026-12-20), all of:
 *   - the setting is ON (struct settings startup_cw: 0, the default, and
 *     2; 1 is OFF);
 *   - the radio's LOCAL date is December 24 to January 1 (startup_cw_date_ok):
 *     the GPS's UTC time with the offset SET > Time Set applies
 *     (tz_clock_offset_q: Manual, or Auto from the GPS position), or,
 *     so that it need not wait for the GPS, the clock chip's date when it
 *     is inside whatever zone the chip and the radio are in
 *     (startup_cw_chip_ok, utc_clock.h). With neither within
 *     STARTUP_CW_CLOCK_WAIT_MS of the radio being up, it does NOT play;
 *   - a power-up, not the return from an app (apps_back);
 *   - the speaker can sound: AF gain above 0, and the audio not on a
 *     Bluetooth headset alone (radio_af_is_bt: the headset alone has the
 *     receive audio; with "both" the speaker has it, and it plays);
 *   - nothing touched first: a key, a dial or a touch before it starts
 *     means the operator is busy, and it is left out.
 *
 * It never delays the start: the gui task looks every tenth of a second
 * (startup_cw_poll), and only once the radio is up (tuned) and
 * STARTUP_CW_SETTLE_MS later (the start screen gone). While it plays, any
 * key, dial or touch (startup_cw_input), the PTT or the KEY jack's paddle
 * (morse_play_cut, from the radio task), and any transmission (radio_tx.on:
 * morse_play refuses and goes quiet) end it at once; it is not played
 * again until the next power-up. */
#ifndef STARTUP_CW_H
#define STARTUP_CW_H

#include <stdint.h>
#include "input.h"
#include "settings.h"

/* the default text: SET > My Station's call for the token (Bruce 2026-12-20:
 * "HAPPY HOLIDAYS DE W1BAW" on his radio); with no call set, the fallback */
#define STARTUP_CW_TOKEN   "{MYCALL}"
#define STARTUP_CW_DEFAULT "HAPPY HOLIDAYS DE " STARTUP_CW_TOKEN
#define STARTUP_CW_FALLBACK "HAPPY HOLIDAYS"
#define STARTUP_CW_PLAY_MAX 48          /* the text played, the call put in, at most */
#define STARTUP_CW_MAX      30          /* characters kept (struct settings startup_cw_text, NUL-ended) */
#define STARTUP_CW_WPM      20
#define STARTUP_CW_VOLUME   5           /* morse_tone volume 0..10: peak 7500 of 32767, before the AF gain */
#define STARTUP_CW_SETTLE_MS 2500       /* after the radio is up: the start screen (SPLASH_MS) gone */
#define STARTUP_CW_CLOCK_WAIT_MS 60000  /* the GPS's time waited for this long, then left out: after a
                                         * power-on it came at 36 and 39 s (HW 2026-12-25) */
/* the setting (struct settings startup_cw) */
#define STARTUP_CW_DEFAULT_ON 0         /* 0: ON, the default (older files, a reset) */
#define STARTUP_CW_OFF 1
#define STARTUP_CW_ON  2

/* why it does not play (0: it plays); the log names it */
enum startup_cw_why {
    SCW_PLAY,
    SCW_OFF,                            /* the setting OFF */
    SCW_APP,                            /* back from an app, not a power-up */
    SCW_NO_CLOCK,                       /* no current time from the GPS, no sure date from the clock chip (yet) */
    SCW_NOT_XMAS,                       /* the local date is not Dec 24 to Jan 1 */
    SCW_MUTED,                          /* AF gain 0 */
    SCW_HEADSET,                        /* the audio on a Bluetooth headset alone */
    SCW_TOUCHED,                        /* a key, dial or touch before it started */
    SCW_BUSY,                           /* the Morse line in use (the MORSE page open) */
};

/* 1 if UTC @year-@month-@day @hh:@mm, with @offset_q quarter hours (the
 * local time is UTC + offset), is December 24 to January 1 locally; 0 otherwise,
 * and 0 for a date that is not one (month 1..12, day 1..31, hh 0..23,
 * mm 0..59, year 2000..2099) */
int startup_cw_date_ok(int year, int month, int day, int hh, int mm, int offset_q);
/* 1 if the date is inside for certain by the clock chip's @t (Unix
 * seconds): UTC, or with @raw either UTC or the local time; the local time
 * being UTC + @offset_q, or with !@tz_known any zone's */
int startup_cw_chip_ok(uint32_t t, int raw, int tz_known, int offset_q);
int startup_cw_on(const struct settings *s);    /* 1: the setting ON (0 or 2) */
/* @in made fit to keep or play into @out (@size, at least 1, the NUL
 * included): capitals, the Morse set only (A-Z 0-9 . , ? / = + - ' " : @
 * ( ) ! &) and the token STARTUP_CW_TOKEN (any case in, capitals out,
 * never cut in half), spaces single, none at either end; anything else
 * left out; @size - 1 characters at most. Its length */
int startup_cw_clean(const char *in, char *out, int size);
/* the operator's call for the token: SET > My Station's (ft8_call, else
 * my_call), the same the KEYER memories' {MYCALL} use (kmem_ui.c ctx),
 * cleaned; "" if none is set */
void startup_cw_mycall(const struct settings *s, char *out, int size);
/* the text as kept (the token not expanded): the settings' own, cleaned,
 * or STARTUP_CW_DEFAULT if none; for the keyboard */
void startup_cw_stored(const struct settings *s, char *out, int size);
/* @typed (the keyboard's) cleaned into @s's startup_cw_text, the token
 * kept as a token: the call is never written in; the default text, or
 * nothing left, kept as "" (the default) */
void startup_cw_store(struct settings *s, const char *typed);
/* the text to play into @out (STARTUP_CW_PLAY_MAX + 1 is enough): the
 * stored one with the token made the operator's call; with no call set,
 * the token and a "DE" just before it left out ("HAPPY HOLIDAYS"); nothing
 * left at all, STARTUP_CW_FALLBACK */
void startup_cw_text(const struct settings *s, char *out, int size);

/* what the decision looks at */
struct startup_cw_in {
    int setting;                        /* struct settings startup_cw */
    int from_app;                       /* apps_back */
    int af;                             /* the AF gain, 0..255 */
    int headset_only;                   /* radio_af_is_bt */
    int clock_ok;                       /* the GPS's time is current (timeset_ok) */
    int year, month, day, hh, mm;       /* UTC */
    int offset_q;                       /* tz_clock_offset_q */
    int touched;                        /* a key, dial or touch since the start */
};
enum startup_cw_why startup_cw_why_not(const struct startup_cw_in *in);
const char *startup_cw_why_text(enum startup_cw_why why);

/* the gui task */
void startup_cw_poll(uint32_t now_ms);  /* every tenth of a second */
/* any key, dial or touch (show_input); the AF knob is let be: turned up to
 * hear the greeting better, it only sets the volume */
void startup_cw_input(const struct input_event *e);
int startup_cw_playing(void);           /* 1 while the greeting sounds */
enum startup_cw_state { SCW_S_WAIT, SCW_S_PLAYING, SCW_S_DONE };
enum startup_cw_state startup_cw_state(void);
enum startup_cw_why startup_cw_last_why(void);  /* why it was left out (SCW_PLAY: it played or plays) */

#endif
