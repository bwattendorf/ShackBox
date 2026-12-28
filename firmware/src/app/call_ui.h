/* Who is calling, on the main screen, and the RX HISTORY pages
 * (call_ui.c), in the digital voice modes.
 *
 * The CALL setting (the FUNC popup, kept in SETTINGS.BIN) says how a call
 * being received shows:
 *
 *   OFF   not at all (the default): the screen as it was
 *   LINE  two lines right of the S-meter (or, the scope enlarged, one
 *         in the scope's header in place of its title):
 *           BD4ABC                  0:12
 *           Wang Wei  TG 46001
 *   CARD  a card over the top of the scope: the callsign large, the
 *         name and place from the ID database (ids.c), where the call
 *         goes, how long it has lasted, the slot, colour code or NAC
 *
 * either while the call lasts and a few seconds after. A touch on either
 * opens the RX HISTORY: the last calls (call_log.c), recorded whatever the
 * setting, a page of seven; a call's details on a page of its own. */
#ifndef CALL_UI_H
#define CALL_UI_H

#include <stdint.h>
#include "input.h"
#include "lvgl.h"

enum { CALL_SHOW_OFF, CALL_SHOW_LINE, CALL_SHOW_CARD, CALL_SHOW_N };

/* after the layout built @screen: the line in "call_side" and in the
 * header of "scope", the card over its top */
void call_ui_attach(lv_obj_t *screen);

/* often (radio_ui_update): the radio on @hz, in a digital voice mode
 * (@dv), the S-meter at @sig_db dB over S9 (-128: none) */
void call_ui_update(uint32_t hz, int dv, int sig_db);

int call_ui_show(void);                 /* CALL_SHOW_* */
void call_ui_set_show(int show);
const char *call_ui_show_name(int show);        /* "OFF", "LINE", "CARD" */

/* after call_ui_update(): in FreeDV (@on) the line shows the modem's
 * state whatever CALL says (but a card on show), in place of the caller:
 *   VA3BPF                       (the call sign its text channel brought)
 *   SYNC  SNR 6 dB
 * while in sync and a few seconds after; SYNC green in sync, dim after;
 * the call sign: the last, for a minute. Only in a build with FreeDV's
 * modem (FREEDV=1, SBX_FREEDV) */
void call_ui_fdv(int on);

void call_ui_history_open(void);
/* the DV DASHBOARD: a page of who is talking, its callsign as large as fits,
 * and under it the last ones heard. Between calls it keeps the last one, dim.
 * The MAIN dial goes on tuning the radio. Off the air and over the hotspot's
 * network alike. From QUICK in the digital voice modes and the RX HISTORY. */
void call_ui_dash_open(void);
/* the station page (station_feed.c), the GUI task: the call now (@i -1) or
 * the RX HISTORY's @i (0 the newest) as the pages show it: 1, 0 none */
struct call_web {
    char from[32], name[48], to[32], place[112], extra[32], need[8];
    const char *mode;
    uint32_t hz;
    int age_s;                          /* -1: of an earlier start */
    int len_s, on, net;
};
int call_ui_web(int i, struct call_web *o);
const char *call_ui_mode_name(int mode);        /* CALL_*: "DMR" */
/* the keys and dials while a history page is open: 1 if taken */
int call_ui_input(const struct input_event *e);

#endif
