/* WEFAX.BIN's work (wefax_run.c; docs/APPS.md, MANUAL "WEFAX"): HF
 * weather fax charts received with shackbox-modes' WEFAX receiver
 * (shackbox_wefax.h: a start tone, the phasing lines, then lines of grey
 * until the stop tone; its 62 KB of state in memory the app lends), and
 * each chart line made small for the screen: WEFAX_VIEW_W pixels across,
 * as many rows as keep the chart's shape (IOC 576's 1810 pixels a line:
 * about four lines a row), kept for the whole chart (WEFAX_ROWS at most).
 *
 * The radio in USB, 1.9 kHz below the station's published frequency;
 * the line rate (LPM) set to the station's schedule (120 at start).
 * Receive only: nothing here keys or tunes. Charts are shown, not saved
 * to the card yet.
 *
 * Pure: the app's task calls it (wefax_app.c), the host test too
 * (tests/test_wefax_app.c, on the library's PC build). */
#ifndef WEFAX_RUN_H
#define WEFAX_RUN_H

#include <stdint.h>

#define WEFAX_VIEW_W 456                /* a row's pixels, the screen's chart width */
#define WEFAX_ROWS   1200               /* rows kept: a chart of 4800 IOC-576 lines */

enum {
    WEFAX_WAITING,                      /* for a start tone */
    WEFAX_PHASING,                      /* a start tone heard: the phasing lines */
    WEFAX_CHART,                        /* lines coming */
    WEFAX_DONE,                         /* the stop tone: the chart whole */
    WEFAX_LOST,                         /* the signal went, or no phasing found */
};

struct wefax_status {
    int state;                          /* WEFAX_* */
    int ioc, lpm;                       /* the chart's (IOC 0 none yet); the line rate set */
    uint32_t lines;                     /* chart lines in */
    uint32_t rows;                      /* rows made of them (wefax_run_rows) */
    int32_t tuning_hz;                  /* the carrier against 1900 Hz */
    int32_t slant_ppm;                  /* the clock error the lines use */
    int auto_slant;
    uint32_t started;                   /* charts begun (a start tone heard) */
    uint32_t charts;                    /* charts ended (whole or lost) */
    uint32_t audio_ms;                  /* audio taken */
};

/* the receiver in @work (@len bytes, at least sbx_wefax_work_size()),
 * waiting for a start tone. 0, or -1 (too small, or the library refused) */
int wefax_run_start(void *work, uint32_t len);
/* the receiver let go */
void wefax_run_stop(void);
/* wait for a new chart: the one being received dropped */
void wefax_run_reset(void);
/* the line rate, 60..240 (at the next start tone): 1 taken, 0 not */
int wefax_run_set_lpm(int lpm);
/* the slant measured on the phasing lines (1, the start) or not (0) */
void wefax_run_auto_slant(int on);
/* @n samples of 12 kHz audio */
void wefax_run_audio(const int16_t *x, int n);
void wefax_run_status(struct wefax_status *s);
/* the chart's rows (grey, 0 black .. 255 white), WEFAX_VIEW_W bytes each,
 * oldest first; *@n of them. Rows below *@n are not written again until
 * the next chart starts. */
const uint8_t *wefax_run_rows(uint32_t *n);
/* the next line rate in the LPM key's order (120, 90, 60, 240, 120 ...) */
int wefax_run_next_lpm(int lpm);

#endif
