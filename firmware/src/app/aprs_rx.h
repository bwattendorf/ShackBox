/* APRS receive on the radio (aprs_rx.c), receive only: the receive audio
 * (the DSP's 16 kHz remote-audio feed, as FT8's: what the speaker gets
 * before its volume, squelched) taken to 24 kHz (aprs_view.h) and decoded
 * by shackbox-modes' AFSK 1200 modem, HDLC, AX.25 and APRS parser
 * (include/shackbox_aprs.h, linked from libshackbox_modes.a) in a task of
 * its own, "aprs", one over the idle task. In FM the speaker's audio is
 * the discriminator de-emphasized: the modem's per-tone AGC takes the
 * twist, so the SHARC needs no APRS mode of its own.
 *
 * Every call into the library is this task's (the library keeps one state
 * and is built hard-float): the page reads a copy, struct aprs_snap, made
 * once a second and on each frame. Nothing here sends: no call, beacon,
 * digipeater or message is ever set up, and the library's transmitter
 * (dv_aprs) is not given to the modes' task. The packet link
 * (pkt_link.c, the BBS's hook here) is the one exception: it runs the
 * library's AX.25 link in this task and hands its frames to the modulator
 * by sbx_aprs_tx_pending() (pkt_link_fast), under gen_tx and tx_guard. */
#ifndef APRS_RX_H
#define APRS_RX_H

#include <stdint.h>
#include "aprs_view.h"

#define APRS_ROWS  48                   /* the list: the stations heard last */
#define APRS_DOTS  48                   /* the radar's stations */
#define APRS_RINGS 6

struct aprs_row {
    char call[APRS_CALL];
    char sym[3];                        /* the symbol's table and code, "/>" */
    char dist[12];                      /* "2.5 km"; "" without a GPS fix */
    int16_t brg;                        /* degrees true; -1 without a fix */
    uint32_t age_s;
    int32_t dist_m;                     /* metres; -1 without a fix or a place */
    int has_pos;                        /* it sent its place: */
    int32_t lat_e6, lon_e6;             /* degrees x 10^6, north and east positive */
    int16_t course, kmh;                /* degrees, km/h; -1 not sent */
    int32_t alt_m;                      /* INT32_MIN not sent */
    char comment[41];
    char path[APRS_PATH];               /* the digipeaters of its last frame; "" direct */
};

struct aprs_dot {
    int16_t x, y;                       /* in the radar's window */
    uint8_t fade;                       /* 255 new .. 64 old */
    uint8_t draw;                       /* 0: a nearer station is in the way */
    char sym;                           /* the symbol's code */
    char call[APRS_CALL];
};

struct aprs_ring {
    uint16_t r;                         /* pixels */
    char label[12];
};

struct aprs_snap {
    uint32_t seq;                       /* counts the copies */
    uint32_t frames;                    /* good frames heard */
    uint32_t lost;                      /* times the audio overran */
    int stations;                       /* in the library's table (at most 256) */
    int fix;                            /* the GPS has a position: distances and the radar */
    int n_rows, n_dots, n_rings;
    uint32_t m_per_px;                  /* the radar's scale */
    struct aprs_row row[APRS_ROWS];     /* newest first */
    struct aprs_dot dot[APRS_DOTS];
    struct aprs_ring ring[APRS_RINGS];
};

void aprs_rx_sample(int16_t s);         /* the radio task: a sample of the feed */
void aprs_rx_on(int on);                /* the APRS page: aprs_rx_use(APRS_RX_PAGE, on) */
/* The receive path is shared: it runs (the feed on, the modem decoding)
 * while any user wants it, so the APRS page closing does not stop the
 * BBS's monitor, nor the other way round. A use makes the task if none
 * runs; with no user left it ends (its stack back to the heap), unless the
 * BBS has started (aprs_rx_hook: its poll runs in the task from then on). */
#define APRS_RX_PAGE 1u                 /* the APRS page (its copy is made only for it) */
#define APRS_RX_BBS  2u                 /* the BBS's monitor (bbs.h) */
void aprs_rx_use(unsigned who, int on);
int aprs_rx_no_mem(void);               /* the last use found not the room in the heap for the task */
/* A listener in the aprs task (one, set once: the BBS). @frame gets each
 * good frame's TNC2 text (@len bytes, NUL-ended) inside the library's
 * frame callback, on top of its ~17 kB frame: it must be small on the
 * stack and must not call the library. @poll runs every 100 ms while the
 * task runs (decoding or not); library calls are allowed there (the
 * library keeps one state, this task's alone). */
struct aprs_rx_hook {
    void (*frame)(const char *tnc2, int len);
    void (*poll)(void);
    /* every pass of the task's loop (about every 20 ms), as @poll: the
     * packet link's frames handed to the modulator (pkt_link.h); 0 none */
    void (*fast)(void);
};
void aprs_rx_hook(const struct aprs_rx_hook *h);
/* the radar's window, pixels, and scale, metres a pixel (aprs_scale_step) */
void aprs_rx_view(uint16_t w, uint16_t h, uint32_t m_per_px);
uint32_t aprs_rx_seq(void);             /* the copy's number: a new one to draw */
void aprs_rx_snap(struct aprs_snap *out);

/* A D-STAR caller's own position (D-PRS or GPS data, modes/dprs.h), from
 * world_feed.c, which watches them all the time: the last APRS_DSTAR_N
 * callers are kept, and put with the APRS stations while the APRS page is
 * open, their path "D-STAR". Receive only. */
#define APRS_DSTAR_N 16
struct dprs_pos;
void aprs_rx_dstar(const struct dprs_pos *p);

/* The positions heard, for the world map (world_feed.c): each station
 * (not object) the library's table shows heard since the last frame,
 * with its position, a ring of APRS_POS_N read like ft8_rx_line's while
 * the task runs. Any task reads them. */
#define APRS_POS_N 16
struct aprs_pos {
    char call[APRS_CALL];
    int32_t lat_e6, lon_e6;             /* degrees x 10^6, north and east positive */
};
uint32_t aprs_rx_pos_seq(void);         /* positions put so far */
int aprs_rx_pos(uint32_t i, struct aprs_pos *out);     /* position @i: 0, or -1 gone or not yet */

#endif
