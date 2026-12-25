/* CWSKIM.BIN's work (skim_run.c; docs/APPS.md, MANUAL "CW skimmer"):
 * shackbox-modes' CW skimmer (shackbox_skim.h: up to 16 CW signals in the
 * passband decoded at once, calls heard calling spotted) and its alerts
 * (shackbox_skimalert.h): a call on the operator's watch list
 * (\SHACKBOX\CONFIG\SKIMCALL.TXT) is an alert; every spot goes on the
 * ranked list of the strongest and freshest signals, which NEXT walks.
 *
 * Receive only: nothing here keys, tunes or asks for a transmission; the
 * offsets are shown, the operator tunes. New-country alerts need the
 * country table (shackbox_awards.h) and the log's worked list, which the
 * app does not have yet: every spot is fed with DXCC 0 (unknown), so only
 * watch-list alerts come.
 *
 * Pure: the app's task calls it (cwskim_app.c), the host test too
 * (tests/test_cwskim.c, on the library's PC build). */
#ifndef SKIM_RUN_H
#define SKIM_RUN_H

#include "sd_paths.h"

#include <stdint.h>

#define SKIM_WATCH_FILE SKIMCALL_FILE  /* in \SHACKBOX\CONFIG: the calls wanted (sd_paths.h) */
#define SKIM_WATCH_MAX  4096            /* its bytes read at most */
#define SKIM_SPOTS      10              /* the spots shown, newest first */
#define SKIM_CHANNELS   16              /* the skimmer's (sbx_skim_max_channels) */
#define SKIM_TEXT       49              /* a channel's text and its NUL */

struct skim_spot_line {
    char call[12];
    int32_t offset_dhz;                 /* audio offset, tenths of Hz */
    int32_t snr_ddb;                    /* tenths of dB in 500 Hz */
    uint32_t t_ms;                      /* ms of audio since the start */
    uint16_t wpm_x10;
    uint8_t alert;                      /* 0, or SBX_SKIMALERT_WATCH */
};

struct skim_chan_line {
    int32_t offset_dhz;
    int16_t snr_ddb;
    uint16_t wpm_x10;
    uint8_t keying;
    char text[SKIM_TEXT];
};

/* what the screen shows: a copy, the app's task makes it (skim_run_view) */
struct skim_view {
    int n_spots;
    struct skim_spot_line spot[SKIM_SPOTS];     /* newest first */
    int n_chan;
    struct skim_chan_line chan[SKIM_CHANNELS];  /* the signals followed, lowest offset first */
    uint32_t spots, alerts, lost;       /* spotted, alerted, spots the library dropped */
    uint32_t audio_ms;                  /* audio decoded */
    int watch;                          /* calls on the watch list */
    struct skim_spot_line last_alert;   /* the last alert (call "" none) */
};

/* start (again): everything heard forgotten; the watch list kept. 0, or
 * -1 if the skimmer refused (its rate). */
int skim_run_start(void);
void skim_run_stop(void);
/* the watch list from the text of SKIMCALL.TXT (@len bytes): calls
 * separated by spaces, commas or new lines, a '#' to the line's end a
 * comment; the list emptied first. The calls taken. */
int skim_run_watch(const char *text, int len);
/* @n samples of 12 kHz audio: the skimmer fed, its spots taken and fed to
 * the alerts */
void skim_run_audio(const int16_t *x, int n);
/* what the screen shows, now */
void skim_run_view(struct skim_view *v);
/* NEXT: the best signal not visited yet (marked visited) into *@out; 1,
 * or 0 if none was spotted. Once every one was visited it starts over
 * from the best. Only shown: never tunes. */
int skim_run_next(struct skim_spot_line *out);
/* the RF frequency of an audio offset (@offset_dhz) with the dial at @hz in
 * @mode (kit_radio.h KIT_*): USB and CW above the dial (CW's pitch, @pitch_hz,
 * at the dial), LSB and CW-R below; 0 in any other mode */
uint32_t skim_run_rf(uint32_t hz, int mode, int pitch_hz, int32_t offset_dhz);

#endif
