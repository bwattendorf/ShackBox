/* A D-STAR voice stream from the network (dvstream.c): the DSVT header and
 * voice frames (dextra.h's dextra_parse) in, the AMBE frames out at the
 * D-STAR rate, one every 20 ms, with what the call display shows. No OS,
 * no network.
 *
 *   - One stream at a time: the first; another stream ID while one plays
 *     is ignored until that one has ended (its last frame, or nothing of
 *     it for DVS_IDLE_MS), even after the first is over.
 *   - A stream starts with its header, or late with a voice frame (as the
 *     radio takes a call it hears late: no callsigns until a header).
 *   - The frames wait in a ring of DVS_RING; play starts DVS_PREBUF frames
 *     (or DVS_PREBUF x 20 ms) after the first, so network jitter does not
 *     starve the vocoder. Frames are put in order by their counter
 *     (0..20); one arriving after its turn is dropped.
 *   - A frame lost on the way: the one before played again, at most
 *     DVS_FILL_MAX times in a row (the decoder's own repeat on a bad
 *     frame does the same on the air); after that, silence (the frame is
 *     not played) until frames come again.
 *   - The end: the frame with the last flag (its AMBE not played: on the
 *     air the end is a pattern, not a voice frame); or nothing for
 *     DVS_IDLE_MS (a stream that never ends); or the stream running for
 *     DVS_MAX_MS, after which it is ignored until it ends.
 *   - The slow data's 20-character message (frames 1..20 of a superframe
 *     in pairs: a mini header 0x40..0x43, then 5 characters; scrambled
 *     but for frame 0, the sync), as [K] in dextra.h describes it. */
#ifndef DVSTREAM_H
#define DVSTREAM_H

#include <stdint.h>

#define DVS_RING     32                 /* frames: 640 ms */
#define DVS_PREBUF   3                  /* frames before play starts */
#define DVS_FILL_MAX 2
#define DVS_IDLE_MS  600                /* the D-STAR receiver's own is 300 ms (15 frames) */
#define DVS_MAX_MS   (4 * 60 * 1000)    /* hs_net.h HS_NET_CALL_MAX_MS is the same */
#define DVS_FRAME_MS 20

struct dvs_call {
    char my[9], sfx[5], ur[9], rpt1[9], rpt2[9];        /* trailing spaces cut; "" unknown */
    char msg[21];
};

enum dvs_end { DVS_ENDED = 1, DVS_TIMED_OUT, DVS_TOO_LONG };

struct dvstream {
    int active;
    uint16_t id;
    int have_header;
    struct dvs_call call;
    uint32_t start_ms, rx_ms;           /* the first packet, the last */
    /* the frames: frame k (counted from the first) in slot k % DVS_RING */
    uint8_t ambe[DVS_RING][9];
    uint32_t slot_k[DVS_RING];          /* which k is in the slot; ~0 none */
    uint32_t top;                       /* frames counted so far (the newest k + 1); 0 none */
    int last_seq;                       /* the newest frame's counter */
    uint32_t end_k;                     /* the last frame's k; ~0 not yet */
    int playing;
    uint32_t play_k;                    /* the next frame to play */
    uint32_t play_t0;                   /* when frame play_k0 was due */
    uint32_t play_k0;
    uint8_t prev[9];                    /* the last frame played */
    int have_prev, fills;
    /* the slow data */
    uint8_t block[6];
    int half_seq;                       /* the counter of the block's first half; -1 none */
    uint8_t msg_buf[20];
    uint8_t msg_have;
    /* the other stream being ignored, and the one that just ended (its
     * stray packets do not start it again); each until DVS_IDLE_MS
     * without a packet of it */
    int ignoring;
    uint16_t ignored_id;
    uint32_t ignored_ms;
    int was;
    uint16_t was_id;
    uint32_t was_ms;
    /* what happened since the caller last cleared these */
    int started, changed;               /* a stream began; its call's text changed */
    enum dvs_end ended;                 /* 0, or how it ended */
    /* counters */
    uint32_t streams, frames, late, lost, filled, muted, ignored, dups;
};

void dvs_init(struct dvstream *s);
/* a DSVT header (41 bytes) of stream @id */
void dvs_header(struct dvstream *s, uint32_t now, uint16_t id, const uint8_t *hdr41);
/* a DSVT voice frame: @seq 0..20, @last its flag */
void dvs_voice(struct dvstream *s, uint32_t now, uint16_t id, int seq, int last, const uint8_t *ambe9,
               const uint8_t *slow3);

/* what to play now: DVS_PLAY (out9 the frame), DVS_FILL (out9 the one before
 * again), DVS_MUTE (a frame's time of silence: nothing to play), or
 * DVS_NOTHING (nothing due). Call until DVS_NOTHING, every few ms. */
enum dvs_out { DVS_NOTHING, DVS_PLAY, DVS_FILL, DVS_MUTE };
enum dvs_out dvs_tick(struct dvstream *s, uint32_t now, uint8_t out9[9]);

/* the stream dropped now and ignored until it ends (another receiver has
 * the call display) */
void dvs_drop(struct dvstream *s, uint32_t now);

#endif
