/* SCAN (scan.c): the receiver stepped along a range of frequencies, or
 * along the memory channels, stopping where the squelch opens.
 *
 * A state machine, driven by scan_poll() with the time and what the radio
 * is doing; it says where to tune next and leaves the tuning to the
 * caller (scan_ui.c), so it is the same on the radio and in the tests.
 *
 * Each channel: tuned (the radio says it is there), SCAN_SETTLE_MS for the
 * receiver and its squelch to settle, then SCAN_DWELL_MS listening; less
 * where the DSP's readings say sooner that nothing is there (scan_look.h,
 * fed by the caller). The squelch open in that time: the scan holds there while it stays open.
 * With resume on it goes on SCAN_RESUME_MS after the squelch closed; with
 * it off the scan ends on the first signal. */
#ifndef SCAN_H
#define SCAN_H

#include <stdint.h>
#include "memory.h"
#include "scan_look.h"

#define SCAN_SETTLE_MS  100
#define SCAN_DWELL_MS   150
#define SCAN_TUNE_MS    1000            /* the radio not there by then: skipped (refused) */
#define SCAN_SKIP_MAX   20000           /* refused channels passed over in one step, at most */
#define SCAN_RESUME_MS  2000

enum scan_kind { SCAN_PROG, SCAN_MEM };
/* TUNING: to be asked for; WAITING: asked, the radio not there yet */
enum scan_state { SCAN_OFF, SCAN_TUNING, SCAN_WAITING, SCAN_SETTLING, SCAN_LISTENING, SCAN_HOLDING };

struct scan_cfg {
    enum scan_kind kind;
    uint32_t lo, hi;                    /* SCAN_PROG: the edges, Hz */
    uint32_t num, den;                  /* SCAN_PROG: the step, num / den Hz (8.33 kHz: 25000 / 3) */
    int mode;                           /* SCAN_PROG: the mode to scan in */
    int resume;                         /* 1: on again after a signal; 0: end there */
    /* SCAN_MEM: channel @ch, as memory_get() */
    int (*get)(int ch, struct mem_ch *out);
    /* a channel the radio may tune in @mode (radio_mode_ok); refused ones
     * are passed over, never asked for or held on. NULL: every one. */
    int (*ok)(int mode, uint32_t hz);
};

struct scan {
    struct scan_cfg cfg;
    enum scan_state state;
    int64_t k, k_lo, k_hi;              /* SCAN_PROG: the channel on the step's grid */
    int ch;                             /* SCAN_MEM: the channel */
    uint32_t hz;                        /* where it is (or is going) */
    int mode;
    uint32_t t;                         /* when the state began, ms (LISTENING: or would have, by the times alone) */
    struct scan_look look;              /* what the readings say of the channel */
};

/* Start from @hz (the next channel up from it is the first); 0, or -1 if
 * there is nothing to scan (no memory channels, edges the wrong way) */
int scan_start(struct scan *s, const struct scan_cfg *cfg, uint32_t hz, uint32_t now_ms);
void scan_stop(struct scan *s);
/* Every few ms while it runs: the radio on @hz_now (0: not known), its
 * squelch @open. A radio still elsewhere SCAN_TUNE_MS after it was asked
 * refused the channel: it is skipped, never listened to or held (the
 * squelch is the old frequency's). With @hz_now 0 it goes on anyway. Returns 1 with *@hz and *@mode set when the radio is to
 * be tuned there, else 0. */
int scan_poll(struct scan *s, uint32_t now_ms, uint32_t hz_now, int open, uint32_t *hz, int *mode);
int scan_running(const struct scan *s);

/* does this input (input.h) stop a running scan, where it is: any key going
 * down, or the MAIN dial; not the AF knob, pushed or turned: that is the
 * volume and SQL, as on every page, and SQL is set while scanning (#287) */
int scan_stopped_by(int type, int id, int value);

#endif
