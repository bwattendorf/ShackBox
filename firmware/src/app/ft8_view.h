/* What the FT8 page (ft8_ui.c) shows, worked out without LVGL or the
 * RTOS (ft8_view.c), for the host tests. */
#ifndef FT8_VIEW_H
#define FT8_VIEW_H

#include <stdint.h>
#include "ft8_rx.h"

/* ---- the slot bar: even or odd, the 15 s and what the receiver does */
enum ft8_bar_colour {
    FT8_BAR_WAIT,                       /* waiting for a slot (or no time) */
    FT8_BAR_RX,                         /* listening */
    FT8_BAR_DECODE,                     /* the last slot being decoded */
    FT8_BAR_TX,                         /* transmitting (never while TX is locked) */
};

struct ft8_bar {
    int parity;                         /* 0 even (:00 :30), 1 odd (:15 :45); -1 no time */
    int fill;                           /* pixels of the bar's width gone, 0..width */
    int left_s;                         /* seconds to the slot's end, 1..15 (FT4 1..8); 0 no time */
    int colour;                         /* FT8_BAR_* */
};

/* the bar @width pixels wide at UTC @utc_ms of the day (-1: no time), the
 * receiver in @rx_state (enum ft8_rx_state), @on_air transmitting */
void ft8_bar(int32_t utc_ms, int rx_state, int on_air, int width, struct ft8_bar *out);
/* the same for slots of @slot_ms (FT8_SLOT_MS, FT4_SLOT_MS): left_s up to
 * the slot's length rounded up (8 for FT4) */
void ft8_bar_ms(int32_t utc_ms, int slot_ms, int rx_state, int on_air, int width, struct ft8_bar *out);

/* ---- the dial frequencies (USB) the page's TUNE picks from, one a band
 * (the band keys' ranges pick) of @mode (enum ft8_mode: FT8's, FT4's,
 * JT65's); the table's length into *@n */
const uint32_t *ft8_dials(int mode, int *n);
/* 1: @hz is one of them */
int ft8_is_dial(uint32_t hz, int mode);
/* FT8's on 60 m (rac.ca/60metres, read 2027-01-02), one of its dials too,
 * but not in the table: SCOUT's saved ticks count the table's rows, and TUNE
 * offers it only where the transmit plan has it (tx_guard_plan_60m) */
#define FT8_60M_HZ 5357000u

/* ---- the rows */
enum ft8_kind {
    FT8_PLAIN,
    FT8_CQ,                             /* a CQ: green */
    FT8_ME,                             /* our call in it (to us, or ours): red */
};

/* what @text is to us, our call @mycall ("" none: never FT8_ME); a call
 * in <> (hashed, the decoder knew it) counts */
int ft8_kind(const char *text, const char *mycall);

/* the locator @text ends with ("CQ W1AW FN31", "N0CALL W1AW FN31", "N0CALL
 * W1AW R FN31") into @grid (5 bytes): 0, or -1 none (a report, RR73, 73) */
int ft8_msg_grid(const char *text, char *grid);

/* @text without @call, its sender's (shown beside it), and with @grid 0
 * without the locator it ends with, into @out: whole words, as many as fit
 * in @size */
void ft8_rest(const char *text, const char *call, int grid, char *out, int size);

/* ---- the waterfall: 0 to FT8_WF_HZ across @width pixels */
#define FT8_WF_HZ  3000
#define FT8_SIG_HZ 50                   /* a signal's width: 8 tones 6.25 Hz apart */

/* audio @hz as a pixel of the waterfall, 0..width-1 */
int ft8_hz_x(int hz, int width);

/* a bracket round the signal whose lowest tone is @hz (its 50 Hz inside,
 * @edge pixels each side outside it), kept on the waterfall: its left
 * pixel into @x and its width into @w */
void ft8_bracket(int hz, int width, int edge, int *x, int *w);

/* labels over the waterfall (the calls of the last slot's decodes): @n of
 * them, label i @w[i] pixels wide, wanted centred on pixel @cx[i]; the
 * higher @rank first (the same: the lower i). Each in the first of @lanes
 * rows where it is @gap pixels or more from the others, moved in from the
 * edges: its left pixel into @x[i] and its row into @lane[i], -1 no room.
 * Returns how many have a place. */
int ft8_labels(int n, const int *cx, const int *w, const int *rank, int width, int lanes, int gap,
               int *x, int *lane);

/* a label's rank for ft8_labels: the decode picked (@picked) first, then
 * those with our call in them, then the CQs (@kind, enum ft8_kind), then
 * the rest; in each, the newest first (@age: 0 the newest decode, 1 the
 * one before, ...; under 1000) */
int ft8_label_rank(int picked, int kind, int age);

/* the label under the touch @px, @py (pixels on the waterfall): of @n
 * labels placed by ft8_labels (@x, @w, @lane; lane -1 not shown), rows
 * @lane_h tall, each taken @slop pixels wider either side; where two
 * reach, the one whose middle is nearer. Its index, -1 none. */
int ft8_label_at(int n, const int *x, const int *w, const int *lane, int lane_h, int slop, int px, int py);

/* ---- the decodes on the main screen's band scope */

/* a decode of the slot starting @slot_s (UTC s of the day; @mode's
 * periods, enum ft8_mode) still recent at UTC @utc_ms: heard within the last @slots
 * slots after its own (the decode comes out after the slot ends), past
 * midnight too. 0 with no time (@utc_ms < 0). */
int ft8_recent(uint32_t slot_s, int mode, int32_t utc_ms, int slots);

#define FT8_MARK_SLOTS 2                /* the slots after a decode's that it stays on the scope */
#define FT8_MARK_CALL  12               /* a call's characters and its NUL */

struct ft8_mark {
    uint32_t hz;                        /* RF: the dial + the signal's middle */
    char call[FT8_MARK_CALL];
    int kind;                           /* enum ft8_kind */
    int rank;                           /* ft8_label_rank: to us, CQ, newest first */
};

/* The calls to label on the band scope, from @n decodes @l (the newest
 * first) for the radio in USB (@usb) on @dial_hz at UTC @utc_ms, our call
 * @me: those decoded on that very dial (one of TUNE's, ft8_is_dial, for
 * their mode), recent (ft8_recent, FT8_MARK_SLOTS), with a call; each
 * call once (its newest). Into @out, at most @max; how many. */
int ft8_marks(const struct ft8_line *l, int n, int usb, uint32_t dial_hz, int32_t utc_ms, const char *me,
              struct ft8_mark *out, int max);

#endif
