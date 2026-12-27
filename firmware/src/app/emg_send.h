/* EMERGENCY page, the sending pieces, BUILT CLOSED (RC1 job 08).
 *
 * Bruce (CLAUDE.md, 2026-12-24): "The EMERGENCY page and the SWR sweep wait
 * for Bruce's own yes (safety)." So MENU > DIGITAL > EMERGENCY stays receive
 * and logging only for this release (app/emg*, docs/EMERGENCY_MODE.md, and
 * tools/test_tx_paths.py holds those files to no transmit word at all).
 *
 * This file is the forms-over-packet and APRS-beacon logic, prepared and
 * host-tested but NOT wired to the page and NOT in APP.BIN: the master
 * gate EMG_SEND_ENABLED is 0, and nothing here keys, asks for transmit,
 * calls a transmit path (aprs_tx.h, pkt_link.h, gen_tx.h, tx_guard.h) or
 * touches a setting. It only makes the text that WOULD be sent, once the
 * page's own moves get Bruce's yes and the separate safety review. The
 * "what the merge needs" note in docs/cloud/rc1-08-emergency-send.md says
 * exactly how to open it.
 *
 * Pure C: string work only, no FreeRTOS, LVGL or FFI, so it is tested on
 * the PC (tests/test_emg_send.c). */
#ifndef EMG_SEND_H
#define EMG_SEND_H

#include <stdint.h>

/* The master gate. 0 (CLOSED) until Bruce's yes and the safety review:
 * the EMERGENCY page never reaches a transmit path while this is 0. A
 * caller that ever wires these pieces must check emg_send_enabled() first
 * and must still go through the existing transmit paths (which keep their
 * own Transmit-ON, operator-touch, band-plan, SWR and watchdog checks). */
#define EMG_SEND_ENABLED 0
int emg_send_enabled(void);

/* ---------------------------------------------------------- APRS beacon */

/* The four NTS/APRS message precedences, 0 the safe default. A beacon's
 * comment would carry the precedence word and a short typed message; the
 * position itself is the GPS's, taken by the existing APRS beacon path at
 * send time, so nothing here reads a position. */
enum {
    EMG_PREC_ROUTINE,
    EMG_PREC_WELFARE,
    EMG_PREC_PRIORITY,
    EMG_PREC_EMERGENCY,
    EMG_PREC_N
};

/* "ROUTINE".."EMERGENCY" for @prec, or "" if it is not a precedence. */
const char *emg_prec_word(int prec);
/* ROUTINE -> WELFARE -> PRIORITY -> EMERGENCY -> ROUTINE (for a page key). */
uint8_t emg_prec_next(uint8_t prec);

/* An APRS comment is 1..36 printable ASCII, never '|' or '~' (APRS's own);
 * this must equal app/dig_cfg2.h DIG_CFG2_COMMENT_MAX (checked by a test). */
#define EMG_SEND_COMMENT_MAX 36

/* Build the beacon comment "<WORD> <message>" into @out (@cap counts the
 * NUL): the precedence word, then the typed @message (may be NULL or
 * empty) sanitised to APRS-safe printable ASCII (anything else becomes a
 * space), runs of spaces kept single, trimmed, clamped to EMG_SEND_COMMENT_MAX
 * and to @cap-1. Returns the length (>= 1), or -1 (bad @prec, or @cap < 2).
 * The result always passes app/dig_cfg2.h's dig_cfg2_comment_ok(). */
int emg_beacon_comment(int prec, const char *message, char *out, int cap);

/* ----------------------------------------------------- a form over packet */

/* A line the attended packet link sends at most (app/pkt_link.h PKT_LINE);
 * a test keeps the two equal. */
#define EMG_SEND_LINE 80
/* The most lines one form makes (a full ICS-213 wraps well under this);
 * more and emg_form_lines returns -1 rather than send without end. */
#define EMG_SEND_LINES_MAX 400

/* Split a built form (the library's sbx_ics213_build / radiogram text,
 * CR LF or LF lines) into lines for app/pkt_link.h pkt_link_send: for each
 * line @emit(@ctx, line) is called with a NUL-terminated line, the CR/LF
 * stripped, non-printable bytes dropped, and any line longer than
 * EMG_SEND_LINE wrapped on a space (hard split when a word is longer).
 * @emit may be NULL to only count. @data need not be NUL-terminated.
 * Returns the number of lines, or -1 (more than EMG_SEND_LINES_MAX). */
int emg_form_lines(const char *data, int len, void (*emit)(void *ctx, const char *line), void *ctx);

/* A packet peer call sign for a CONNECT, "BASE" or "BASE-SSID" (BASE 1..6
 * letters/digits, SSID 0..15, no leading-zero two-digit SSID). 1 a call,
 * 0 not. Letter case is not changed here (the link upper-cases its own). */
int emg_peer_ok(const char *call);

#endif
