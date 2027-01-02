/* MENU > FIELD > SAT's work (sat_trk.c): a task of its own
 * (VFP, the doubles of sat_sgp4.c), made when the page opens and ended
 * when it closes, that
 *  - has the remote task read \IC-705\SAT\TLE.TXT and SATS.TXT
 *    (sat_file_poll, from its card poll; sat_list.h for the formats),
 *  - finds each satellite's next pass in the coming 24 hours for our place
 *    (the GPS's fix, else SET > My Station's grid) above the horizon,
 *  - looks at the chosen satellite four times a second, and
 *  - with TRACK on, during its pass, sets the receive frequency to its
 *    downlink corrected for Doppler (sat_tune.h): from 10 minutes before
 *    the pass it holds the frequency it will be heard on at AOS. Only the
 *    frequency is set (the mode once, at TRACK). TRACK goes off with the page;
 *  - with UPLINK on too, says where the operator's PTT sends (sat_up.h,
 *    kit_uplink.h): locked until bench-checked, nothing below the horizon,
 *    and nothing keyed here. Without it every key-up is refused while the
 *    page is open.
 *
 * Our place is used for the computation only, never logged or kept. The
 * page reads the results (integers) with sat_trk_get. */
#ifndef SAT_TRK_H
#define SAT_TRK_H

#include <stdint.h>
#include "sd_paths.h"

#define SAT_ROWS   7                    /* passes listed */
#define SAT_PATH   40                   /* points of the chosen pass for the sky plot */
#define SAT_TLE_MAX  SDP_SAT_TLE_MAX    /* the files' limits: sd_paths.h (remote/transfer.c's put checks them too) */
#define SAT_SATS_MAX SDP_SAT_SATS_MAX

enum {
    SAT_ST_OFF,                         /* the page is closed */
    SAT_ST_READING,                     /* the card's files */
    SAT_ST_NOCARD,
    SAT_ST_NOFILE,                      /* no \IC-705\SAT\TLE.TXT */
    SAT_ST_TOOBIG,                      /* a file past SAT_TLE_MAX / SAT_SATS_MAX, or not read */
    SAT_ST_NOSATS,                      /* no usable element set in it */
    SAT_ST_NOMEM,
    SAT_ST_NOTIME,                      /* no UTC: none from the GPS, and no fresh one from the PC (rtos/ontime.h) */
    SAT_ST_NOPLACE,                     /* no fix and no grid */
    SAT_ST_OK,
};

/* the notes the task gives the page: it shows them in the operator's words */
enum {
    SAT_NOTE_NONE,
    SAT_NOTE_AGE_OLD,                   /* the chosen one's elements over a week old */
    SAT_NOTE_AGE_STALE,                 /* ... over 30 days */
    SAT_NOTE_AGE_FUTURE,                /* ... dated ahead of the clock */
    SAT_NOTE_NO_POSITION,               /* its elements give no position (decayed?) */
    SAT_NOTE_NO_DOWNLINK,               /* TRACK: none for it in SATS.TXT */
    SAT_NOTE_WAITING,                   /* TRACK: before the pass's 10 minutes */
    SAT_NOTE_OUT_OF_BAND,               /* TRACK: the downlink outside the receiver's bands */
};

enum {
    SAT_UP_OFF,
    SAT_UP_ON,                          /* the PTT sends there */
    SAT_UP_LOCKED,                      /* not bench-checked: shown, nothing goes out */
    SAT_UP_NONE,                        /* no uplink for it in SATS.TXT */
    SAT_UP_WAITING,                     /* it is below the horizon */
    SAT_UP_OUTSIDE,                     /* the dial is outside its passband */
    SAT_UP_REFUSED,                     /* not a satellite uplink the radio may use */
    SAT_UP_PAIR,                        /* two bands the radio cannot split */
};

struct sat_row {
    char name[16];
    uint8_t sat;                        /* its place in the loaded list */
    uint8_t up;                         /* the pass is on now */
    uint8_t mode;                       /* SAT_MODE_* */
    uint8_t age;                        /* SAT_AGE_* of its elements */
    int16_t max_el;                     /* degrees */
    int16_t aos_az, los_az;             /* degrees */
    int64_t aos_ms, los_ms;             /* UTC, ms since 1970 */
    uint32_t down_hz;                   /* 0: none known */
};

struct sat_status {
    int state;                          /* SAT_ST_* */
    int from_grid;                      /* our place from the grid, not a fix */
    int64_t now_ms;                     /* UTC */
    int n_rows, searched, loaded;       /* rows; satellites searched of those loaded */
    struct sat_row rows[SAT_ROWS];
    int sel;                            /* the chosen satellite (its place in the list), -1 none */
    int sel_row;                        /* its row, -1 not listed */
    /* the chosen satellite now */
    int have_now;
    int32_t az_cdeg, el_cdeg;           /* hundredths of a degree */
    int32_t range_km, rate_m_s;         /* range rate positive going away */
    uint32_t heard_hz;                  /* its downlink heard here (Doppler), 0 none */
    /* its pass, for the sky plot (degrees) */
    int path_n;
    int16_t path_az[SAT_PATH], path_el[SAT_PATH];
    /* TRACK */
    int track;                          /* asked for */
    int tuning;                         /* setting the frequency now */
    uint32_t tuned_hz;                  /* the last frequency asked for */
    int32_t dial_hz;                    /* the operator's dial: this far off the downlink */
    int note;                           /* why not, or a warning: SAT_NOTE_* (the page has the words) */
    int tle_bad, sats_bad, missing;     /* from the files */
    /* UPLINK */
    int up_want;                        /* asked for */
    int up_state;                       /* SAT_UP_* */
    uint32_t up_hz;                     /* where the PTT sends (or would); 0 none */
    uint16_t up_tone;                   /* CTCSS now, tenths of a hertz; 0 none */
    uint8_t up_arm;                     /* 1: it has a second tone to switch it on with */
    uint8_t up_linear;                  /* 1: a transponder: the trim keys */
    uint8_t up_mode;                    /* SAT_MODE_* sent in */
    int16_t up_trim;                    /* Hz */
};

/* where the receiver listens: with TRACK on the operator's dial counts too */
static inline uint32_t sat_trk_rx_hz(const struct sat_status *s)
{
    return s->heard_hz && s->track ? s->heard_hz + (uint32_t)s->dial_hz : s->heard_hz;
}

void sat_trk_open(void);                /* the page opened: the files read, the task made */
void sat_trk_close(void);               /* closed: TRACK off, the task ends, its memory back */
void sat_trk_select(int sat);           /* the satellite chosen (sat_row.sat) */
void sat_trk_track(int on);             /* off: UPLINK off too */
void sat_trk_dial(int32_t hz);          /* the dial turned with TRACK on: kept, on top of Doppler */
void sat_trk_centre(void);              /* back on the downlink listed */
void sat_trk_uplink(int on);            /* on: TRACK on too */
void sat_trk_trim(int hz);              /* added to the uplink, a transponder's */
void sat_trk_arm(int on);               /* the tone that switches it on, or its own */
void sat_trk_get(struct sat_status *out);
void sat_file_poll(void);               /* the remote task's card poll */

#endif
