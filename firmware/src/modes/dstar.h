/* D-STAR on the ARM (dstar.c): receiver and transmitter, the mode
 * dv_dstar (modes.h). */
#ifndef DSTAR_H
#define DSTAR_H
#include <stdint.h>

struct dstar_stats {
    uint32_t syncs, lost, headers, headers_bad, syncs_missed, voice, calls;
    uint32_t tx_starts, tx_frames, underruns;
    int tx_peak;
};
extern struct dstar_stats dstar_stats;

/* What is received of each call, as it comes (app/pic.c keeps calls with
 * data): DSTAR_TAP_BEGIN the call began; DSTAR_TAP_HEADER its radio header
 * (@p: 1 if its P_FCS was right, then its 41 bytes; also when resent);
 * DSTAR_TAP_FRAME a frame (@p: its number 0..20, 0 the one with the data
 * sync, then its 96 bits as on the air, 12 bytes); DSTAR_TAP_END the call
 * ended. Called from the task that runs the mode; NULL: none. */
#define DSTAR_TAP_BEGIN  'B'
#define DSTAR_TAP_HEADER 'H'
#define DSTAR_TAP_FRAME  'F'
#define DSTAR_TAP_END    'E'
extern void (*dstar_tap)(int what, const uint8_t *p, int n);
/* app/dv_send.c (voc_start sets it): at a transmission's start, 1 and
 * its UR (8 + NUL) in place of the route's when it is an automatic reply */
extern int (*dstar_tx_ur)(char ur[9]);
/* app/dprs_tx.c (voc_start sets it): at a transmission's start, our own
 * D-PRS line (dprs.h dprs_make) for its slow data; its length, 0 none.
 * Never asked in a hotspot key-up. NULL: none. */
struct settings;
extern int (*dstar_tx_pos)(const struct settings *s, char *out);
/* ... and a transmission of data, not voice (a picture, app/dv_send.c):
 * the next frame's 96 bits as on the air (12 bytes: voice, slow data or
 * the sync) into @f, @silence AMBE's own; 0: not one of these. Asked
 * at a transmission's start with @f 0, only whether it is one; then for
 * each frame, @f holding the encoder's next voice frame (of the sample
 * voc_cmd.c gave it: dv_send_mic) and our header's slow data, for it to
 * keep (voice with a picture) or to write over */
extern int (*dstar_tx_data)(const uint8_t silence[9], uint8_t *f);

/* [ShackBox] SET > DV My Station > TX Message (settings bytes 952..971,
 * issue #123) as the slow data sends it: up to 20 characters, ended by a
 * NUL or the 20th; a byte that is not printable ASCII becomes a space;
 * spaces at the end dropped; @out NUL-ended, "" when nothing is left
 * (then none is sent, as before). Each transmission takes it at its
 * start; not in a hotspot key-up (the network caller's, not ours). */
#define DSTAR_TX_MSG_MAX 20
void dstar_tx_msg_of(const char saved[DSTAR_TX_MSG_MAX], char out[DSTAR_TX_MSG_MAX + 1]);

/* [ShackBox] The positions heard in the slow data (GPS-A / D-PRS and GPS
 * mode NMEA, dprs.h), for the world map: a ring of the last DSTAR_POS_N,
 * written by the task that runs the mode, read by any (a copy that was
 * overwritten while it was read is refused). Shown on screen only: kept
 * nowhere else. dstar_pos_seq() counts the positions put in (one the same
 * as the newest, call and place, is not put in again);
 * dstar_pos_get(i, out) entry i (seq - DSTAR_POS_N <= i < seq), 0, or -1
 * when it is gone or not there yet. */
#include "dprs.h"
#define DSTAR_POS_N 8
uint32_t dstar_pos_seq(void);
int dstar_pos_get(uint32_t i, struct dprs_pos *out);
/* The lines of @text (each ended by '\n' or the end) as if received as
 * GPS slow data from @my_call (its header's MY call, "" none): through
 * the same blocks, checks and ring (the screen simulator's "dprs"). The
 * number of positions taken. */
int dstar_pos_text(const char *my_call, const char *text);
/* the ring emptied (the tests) */
void dstar_pos_clear(void);
/* the receiver's counters (lines, CRC and checksum failures, gaps) */
const dprs_rx *dstar_dprs(void);

#endif
