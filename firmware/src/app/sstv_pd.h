/* SSTV receive, our own modes (sstv_pd.c): the PD family, Scottie S1, S2,
 * DX and Robot 36, 72, from 12 kHz audio, scaled to SSTV's 320-wide
 * picture (sstv_pic.h). One engine: each mode a line (or pair of lines)
 * laid out as its sync and its scans, the sync tracked, the scans read
 * against it. Integers only, no allocation, no FreeRTOS: the host tests
 * run it (tests/test_sstv_pd.c, tests/test_sstv_modes.c). Martin M1/M2
 * stay with shackbox-modes' decoder (shackbox_sstv.h); sstv_rx.c feeds both
 * and lets one picture in at a time. (The file keeps its first mode
 * family's name.)
 *
 * The format, every number below, is from JL Barber (N7CXI), "Proposal for
 * SSTV Mode Specifications", Dayton SSTV forum, 20 May 2000 (offered "for
 * use or publication by anyone"; its sources: the Robot 1200C's firmware
 * for Scottie and Robot, Don Rotier and Paul Turner for PD;
 * docs/PROVENANCE.md):
 *
 *   the header: 1900 Hz 300 ms, 1200 Hz 10 ms, 1900 Hz 300 ms, the VIS:
 *   a 1200 Hz start bit, seven bits LSB first and an even parity bit
 *   (1100 Hz a one, 1300 Hz a zero), a 1200 Hz stop bit, each 30 ms; the
 *   picture begins right after the stop bit. 1500..2300 Hz is 0..255
 *   (3.1372549 Hz a step); Y, R-Y, B-Y to RGB by the paper's Appendix B
 *   (ITU-R BT.601 scaling).
 *
 *   PD, a pair of lines: sync 20.000 ms at 1200 Hz, porch 2.080 ms at
 *   1500 Hz, then four scans of the same length: Y of the first line, R-Y
 *   and B-Y (each the two lines' average), Y of the second line.
 *
 *   mode   VIS  size     a scan (ms)  the paper's time (s)
 *   PD50   93   320x256   91.520       49.7
 *   PD90   99   320x256  170.240       90.0
 *   PD120  95   640x496  121.600      126.1
 *   PD160  98   512x400  195.584      160.9
 *   PD180  96   640x496  183.040      187.1
 *   PD240  97   640x496  244.480      248.0
 *   PD290  94   800x616  228.800      288.7
 *
 *   Scottie, RGB, 256 lines of 320: the first line (only) starts with a
 *   9.0 ms 1200 Hz "starting" sync; then each line: separator 1.5 ms
 *   1500 Hz, green scan, separator 1.5 ms 1500 Hz, blue scan, SYNC 9.0 ms
 *   1200 Hz, porch 1.5 ms 1500 Hz, red scan. The sync is in the middle of
 *   the line, between blue and red: here a line is placed by its sync,
 *   green and blue read before it (where the syncs so far say it will be;
 *   on the first line, from its starting sync, found as the others), red
 *   after.
 *
 *   mode        VIS  a colour scan (ms)  the paper's time (s)
 *   Scottie S1  60   138.240              109.6
 *   Scottie S2  56    88.064               71.1
 *   Scottie DX  76   345.600              268.9
 *
 *   Robot 72, VIS 12, 240 lines, 72 s: sync 9.0 ms 1200 Hz, porch 3.0 ms
 *   1500 Hz, Y 138 ms, separator 4.5 ms 1500 Hz, porch 1.5 ms 1900 Hz,
 *   R-Y 69 ms, separator 4.5 ms 2300 Hz, porch 1.5 ms 1500 Hz, B-Y 69 ms.
 *
 *   Robot 36, VIS 8, 240 lines, 36 s, YUV 4:2:0: each line sync 9.0 ms
 *   1200 Hz, porch 3.0 ms 1500 Hz, Y 88 ms, separator 4.5 ms, porch 1.5 ms
 *   1900 Hz, then a colour difference of 44 ms: R-Y on even lines (the
 *   separator 1500 Hz), B-Y on odd lines (2300 Hz), each the two lines'
 *   average; so a pair of lines makes its two rows once the odd one is in.
 *   Lines are counted from the first (0, even, R-Y) after the VIS.
 *
 * The paper gives no width for the Robot modes: their scans are read as
 * 320 pixels, as Scottie's. The picture comes out 320 pixels wide (each a
 * mean over its part of the scan) and lines * 320 / width rows tall
 * (PD120: 320 x 248; Robot: 320 x 240), each row the mean of the source
 * rows it covers; the rest of SSTV's 256 rows stay as they were. Modes are
 * named by their VIS code, apart from shackbox-modes' 1 and 2 (Martin).
 *
 * Checked against our own encoders written from the same paper
 * (tests/test_sstv_pd.c, tests/test_sstv_modes.c, tests/test_sstv_fade.c),
 * never against another SSTV program. On the air: part of one Robot 36
 * picture from the ISS was received; the other modes not yet.
 *
 * FADES (issue #298). Once two of a picture's syncs have been found one
 * after the other, the picture runs to its known length whatever becomes of
 * the signal. Its clock is the straight line through the syncs that two
 * frames running agree on (least squares: the sender's clock against ours,
 * the slant), so that noise neither moves it nor stops it: a frame without
 * a sync is drawn where the clock puts it, from what was heard (noise looks
 * like noise, and the rows are those of the time they came), and when the
 * signal returns its rows are in their place. SSTV_PD_MISS frames without:
 * the signal is gone (SSTV_PD_GONE); SSTV_PD_BACK syncs running where the
 * clock expects them: it is back (SSTV_PD_RESUMED). A new VIS, or syncs of
 * a picture other than this one while the signal is gone, ends it and
 * starts the new one. A picture of which nothing but the VIS was heard is
 * given up after SSTV_PD_MISS frames, as before.
 *
 * NO START HEARD (SSTV_PD_JOINED): each mode's syncs have a length and a
 * spacing of their own (150.0 ms Robot 36, 277.7 Scottie S2, 300.0 Robot
 * 72, 388.2 PD50, 428.2 Scottie S1, 508.5 PD120, 703.0 PD90, 754.2 PD180,
 * 804.4 PD160, 937.3 PD290, 1000.0 PD240, 1050.3 Scottie DX). A run of
 * SSTV_PD_RUN of them (Robot 36: SSTV_PD_RUN36) with nothing else like a
 * sync between, each its length, each within half a millisecond of its
 * place, at one tone, the rest of the time in the picture's 1500..2300 Hz,
 * starts a picture of that mode at the line that comes next: row 0 here,
 * as which row it really is cannot be known. Robot 36's line, even or odd,
 * from the separator before its colour difference. */
#ifndef SSTV_PD_H
#define SSTV_PD_H

#include <stdint.h>

#define SSTV_PD_W     320               /* the picture's width out */
#define SSTV_PD_RING  4096              /* frequencies kept: more than a sync's search (scans are read a pixel at a time) */
#define SSTV_PD_BLKS  512               /* 1 ms means kept for the VIS: 0.5 s */
#define SSTV_PD_TAPS  31

enum { SSTV_F_PD, SSTV_F_SCOTTIE, SSTV_F_R36, SSTV_F_R72 };

struct sstv_pd_mode {
    uint8_t vis;
    const char *name;
    uint16_t w, lines;                  /* the picture as sent */
    uint32_t scan_us;                   /* PD: each of Y, R-Y, B-Y, Y; Scottie: each colour; Robot: Y */
    uint8_t family;                     /* SSTV_F_* */
};

/* the mode of VIS code @vis, or 0 */
const struct sstv_pd_mode *sstv_pd_mode(int vis);
/* the rows it fills in the 320-wide picture; 0 not one of ours */
int sstv_pd_rows(int vis);
/* a whole picture, VIS header not counted, in tenths of a second; 0 not one of ours */
int sstv_pd_tenths(int vis);

#define SSTV_PD_MISS  8                 /* frames without a sync: gone */
#define SSTV_PD_BACK  3                 /* syncs in their place, running: back */
#define SSTV_PD_RUN   5                 /* a picture joined late: syncs running, */
#define SSTV_PD_RUN36 7                 /* ... Robot 36's, half as far apart as any other's */
enum { SSTV_PD_GONE = 1, SSTV_PD_RESUMED = 2, SSTV_PD_JOINED = 4, SSTV_PD_MISSING = 8 };

struct sstv_pd_cb {
    void (*start)(int vis);
    void (*line)(int y, const uint8_t *rgb);    /* y 0..rows-1; 320 R, G, B; valid in the call only */
    void (*end)(int lost);                      /* 0 its length is over, 1 the signal went and never
                                                   came back (or a new picture cut it short) */
};

/* the line clock: least squares through the syncs, k the frame, y how far
 * (1/16 sample) the sync was from where our own clock alone would have it */
struct sstv_pd_clock {
    int64_t sk, skk, sy, sky;
    int64_t t0;                         /* frame 0's place, samples << 16 */
    int n;                              /* syncs in it */
    int last;                           /* the newest one's frame */
    int pk, py, pend;                   /* the sync found last: in the sums once the next agrees */
    int run;                            /* syncs running that agree, each with the one before */
    int ak, ay, arun;                   /* syncs running elsewhere than expected */
};

/* syncs without a VIS: the picture joined late */
struct sstv_pd_join {
    int32_t sum;                        /* of the last JOIN_AVG frequencies */
    int32_t tone, tones;                /* of the pulse now, and how many */
    int32_t sep, seps;                  /* of the place of Robot 36's separator, and how many */
    int64_t from, end;                  /* the pulse now (0 none); the last one's end */
    int odd;                            /* samples since outside the picture's tones */
    int n;                              /* pulses in e[], the newest first */
    int kind;                           /* their length: 0 9 ms, 1 20 ms */
    int64_t e[SSTV_PD_RUN36];           /* where they ended, samples */
    int16_t off4[SSTV_PD_RUN36];        /* their tone less 1200 Hz, quarter Hz */
    int16_t sep4[SSTV_PD_RUN36];        /* Robot 36's separator in the line before each */
};

/* a scan: where it starts from its line's sync (microseconds; before the
 * sync if negative), how long, and which of comp[] it fills */
struct sstv_pd_scan {
    int32_t off_us;
    uint32_t len_us;
    uint8_t slot;
};

/* a mode's line (a pair for PD), as the engine reads it; Robot 36's even
 * and odd lines differ (kinds 0 and 1) */
struct sstv_pd_lay {
    uint32_t sync_us, porch_us, frame_us;   /* the sync, the porch after it, sync to sync */
    uint32_t first_us;                  /* the VIS's end (or the starting sync) to the first frame's sync */
    uint8_t lead;                       /* 1: a starting sync at the VIS's end, looked for first (Scottie) */
    uint8_t lines_per;                  /* source lines a frame: PD 2, the others 1 */
    uint8_t kinds;                      /* 1, or 2 (Robot 36): frame k is kind k % kinds */
    uint8_t n[2];                       /* scans of each kind, in time order */
    uint8_t out[2];                     /* what each kind's frame puts out (sstv_pd.c) */
    struct sstv_pd_scan s[2][4];
};

struct sstv_pd {
    struct sstv_pd_cb cb;
    /* the frequency estimate */
    int16_t xi[2 * SSTV_PD_TAPS], xq[2 * SSTV_PD_TAPS];  /* mixed down, each twice */
    int xn;                             /* where the next goes */
    int ph;                             /* the mixer's place, 0..119 */
    int32_t li, lq;                     /* the last filtered sample */
    int64_t n;                          /* samples in */
    int16_t f[SSTV_PD_RING];            /* the frequency, quarter Hz */
    struct sstv_pd_join j;
    /* the VIS */
    int32_t blk_sum;
    int32_t blk[SSTV_PD_BLKS];          /* 1 ms sums of f */
    uint32_t nb;                        /* blocks done */
    int cand;                           /* a header seen: its best place below */
    uint32_t cand_first, cand_at;
    uint32_t vis_from;                  /* no header looked for before this block */
    int32_t cand_score, cand_off4;
    int cand_vis;
    /* the picture */
    const struct sstv_pd_mode *m;       /* receiving; 0 looking for a VIS */
    struct sstv_pd_lay lay;             /* m's */
    int sync_n, porch_n;                /* its sync and porch, samples */
    int64_t pred;                       /* the next sync's start, samples << 16 */
    int64_t period, nominal;            /* a frame, samples << 16 */
    int32_t off4;                       /* the tuning: quarter Hz off */
    int frame, frames, miss, rows;
    int flags;                          /* SSTV_PD_GONE ... */
    struct sstv_pd_clock c;
    int lead;                           /* the starting sync still to find */
    int ev, px;                         /* the frame's step (its scans and sync in time order); the scan's next pixel */
    int64_t t;                          /* this frame's sync, samples << 16 */
    int acc_n, acc_row;                 /* source rows in acc[], the row they make */
    uint8_t comp[4][SSTV_PD_W];         /* PD, Robot: Y0, R-Y, B-Y, Y1; Scottie: R, G, B */
    uint16_t acc[SSTV_PD_W * 3];
    uint8_t rgb[SSTV_PD_W * 3];
};

void sstv_pd_init(struct sstv_pd *d, const struct sstv_pd_cb *cb);
void sstv_pd_reset(struct sstv_pd *d);  /* looking for a VIS again, nothing reported */
int sstv_pd_busy(const struct sstv_pd *d);
/* of the picture coming in, or the last one: SSTV_PD_GONE, _RESUMED,
 * _JOINED, and _MISSING: the last two syncs or more not found */
int sstv_pd_flags(const struct sstv_pd *d);
void sstv_pd_push(struct sstv_pd *d, const int16_t *x, uint32_t n);

#endif
