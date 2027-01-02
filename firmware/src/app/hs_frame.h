/* The hotspot's framing (hs_frame.c): voice frames into each network's
 * packets and back, and a jitter buffer that plays network frames at the
 * vocoder's 20 ms. No OS, no network; the hotspot task and the host tests
 * call it.
 *
 * The voice frame is the one the radio's own vocoder takes (call_rx.h
 * CI_FRAME, hs_core.h HSC_*): AMBE+2 in DMR's 72-bit form, 9 bytes (DMR,
 * YSF V/D, NXDN: the same frame in all three, so cross-mode between them
 * is framing only); D-STAR's AMBE, 9 bytes; Codec 2 3200, 8 bytes; P25's
 * IMBE without its error correction, 11 bytes (hs_refl.h).
 *
 *   DMR  (hbp.h DMRD): a voice LC header burst, then voice bursts A..F
 *        of 3 frames each (A the voice sync, B..E the embedded LC's four
 *        fragments, F a null one), and a terminator with LC, all built by
 *        the radio's own DMR layer 2 (modes/dmr_l2.h, ETSI TS 102 361-1)
 *        with the base station's sync words, as a repeater sends them.
 *   YSF  (ysfnet.h YSFD): a header frame, V/D mode 2 frames of 5 frames
 *        each (their data channel the callsigns, frame numbers 0..6), a
 *        terminator frame, built by the radio's own YSF layer 2
 *        (modes/ysf_core.h, Yaesu's standard rev 1.02), and read back by
 *        its own receiver.
 *   M17  (m17net.h): a stream packet every 40 ms, two Codec 2 frames, the
 *        LSF (without its CRC) as the LICH.
 *   D-STAR (dextra.h DSVT): a header, then a voice packet every 20 ms,
 *        its slow data made as the radio's D-STAR transmitter makes it
 *        (modes/dstar_core.h dstar_tx_slow_data). */
#ifndef HS_FRAME_H
#define HS_FRAME_H

#include <stdint.h>
#include "../modes/dmr_l2.h"

#define HS_FRAME_MAX 11                 /* the largest voice frame, bytes (P25's IMBE, hs_refl.h) */

/* ------------------------------------------------------------ jitter buffer
 * Frames from the network, played one every HSJ_FRAME_MS once HSJ_PREBUF
 * are in (or HSJ_PREBUF_MS passed since the first); an empty buffer while
 * playing: silence for that frame (HSJ_MUTE); nothing for HSJ_IDLE_MS:
 * the call is over (hsj_tick says HSJ_ENDED once). */
#define HSJ_N        40                 /* 800 ms */
#define HSJ_PREBUF   6                  /* 120 ms: a YSF packet carries 100 ms */
#define HSJ_PREBUF_MS 200
#define HSJ_FRAME_MS 20
#define HSJ_IDLE_MS  1000

struct hs_jb {
    uint8_t f[HSJ_N][HS_FRAME_MAX];
    uint8_t len;                        /* bytes a frame */
    int rd, n;
    int playing, active, ended_flag;
    uint32_t first_ms, last_in_ms, next_ms;
    uint32_t in, out, muted, dropped;
    uint32_t gap, gaps;                 /* silences since the last frame played; those between two frames */
};
/* of a call's frames, how many were not there in time, in percent: the
 * silences between two frames played (not the quiet after the last one);
 * -1 under a second of voice, too few to say */
int hsj_gaps(const struct hs_jb *j);
void hsj_init(struct hs_jb *j, int frame_len);
/* a frame in at @now (dropped when full) */
void hsj_put(struct hs_jb *j, const uint8_t *frame, uint32_t now);
/* the network said the call ended: what is in still plays, then HSJ_ENDED */
void hsj_end(struct hs_jb *j);
enum hsj_out { HSJ_NOTHING, HSJ_PLAY, HSJ_MUTE, HSJ_ENDED };
/* call until HSJ_NOTHING: what is due at @now */
enum hsj_out hsj_tick(struct hs_jb *j, uint32_t now, uint8_t *frame);

/* ------------------------------------------------------------ DMR */
#define HS_DMR_BURST 33

struct hs_dmr_tx {
    uint32_t src, dst;
    uint8_t priv, cc;
    uint8_t lc[9], frags[4][4];
    uint8_t q[3][9];
    int q_n;
    int seq;                            /* voice bursts sent: A..F is seq % 6 */
    uint8_t last[9];
    int have_last;
};
/* the call's start: the voice LC header burst into @out */
void hs_dmr_tx_begin(struct hs_dmr_tx *t, uint32_t src, uint32_t dst, int priv, int cc, uint8_t out[HS_DMR_BURST]);
/* a frame in; 1 when a voice burst is ready in @out (*vseq its letter,
 * 0 A .. 5 F), else 0 */
int hs_dmr_tx_frame(struct hs_dmr_tx *t, const uint8_t ambe[9], uint8_t out[HS_DMR_BURST], int *vseq);
/* the call's end: the last frames padded into a burst (1, *vseq) or none
 * (0) into @voice; the terminator into @term */
int hs_dmr_tx_end(struct hs_dmr_tx *t, uint8_t voice[HS_DMR_BURST], int *vseq, uint8_t term[HS_DMR_BURST]);

/* a received burst: its 3 frames (voice bursts), or what it is */
enum hs_dmr_kind { HSD_OTHER, HSD_VOICE, HSD_HEADER, HSD_TERM, HSD_PI };    /* PI: only hs_dg_in's */
/* @frame_type and @dtype as DMRD carries them (hbp.h); for a header or
 * terminator, its LC (checked) gives *src, *dst, *group */
enum hs_dmr_kind hs_dmr_rx(const uint8_t burst[HS_DMR_BURST], int frame_type, int dtype, uint8_t frames[3][9],
                           uint32_t *src, uint32_t *dst, int *group);

/* A DMR network's call: encrypted or not. Its voice is given out only once
 * its own data say it is clear, and never when they say it is encrypted:
 * the service options' privacy bit of its voice LC header, or of the
 * embedded LC (whole with burst E of each superframe), or a PI header.
 *   - from its header: known before its first voice burst, no delay;
 *   - joined late, or its header lost: its voice is held, the last
 *     superframe of it, until the first whole embedded LC (3 to 8 bursts
 *     after the first one received, 180 to 480 ms);
 *   - clear must be said again for another stream, talker or destination and
 *     at a header; with a server that numbers no streams (ID 0) also after
 *     200 ms without a packet, and when a voice burst is not the next of the
 *     superframe (one to five missing, or a multiple of six more);
 *   - in a numbered stream packets lost cost themselves alone, and after a
 *     stall of 200 ms what comes waits for three bursts at most. That the voice
 *     is not another call's of the same talker, number and all, encrypted, is
 *     seen in each embedded LC as it comes: its second fragment (burst C) has
 *     the privacy bit; from there on it is held until the LC is whole. The
 *     two bursts before it, A and B, are out by then;
 *   - encrypted stays so to the stream's end;
 *   - a terminator, whose voice is over, says "encrypted" or nothing. */
#define HS_DG_HOLD   18                 /* frames */
#define HS_DG_GAP_MS 200
#define HS_DG_SHOW   12                 /* voice bursts with no word of it: shown, without sound */

struct hs_dgate {
    uint32_t stream, src, dst, last_ms;
    uint8_t on, priv;
    int8_t crypt;                       /* 1 encrypted, 0 its data said clear, -1 not said */
    int8_t next;                        /* the superframe place due, -1 any */
    uint8_t bursts;                     /* voice bursts since its start, to 255 */
    uint8_t n;                          /* frames held */
    uint8_t f[HS_DG_HOLD][9];
    dmr_emb_lc emb;
    uint8_t sus;                        /* it said clear, then a stall or a fragment that looks encrypted: 1 since
                                           this superframe, 2 longer */
    uint8_t sus_priv;                   /* a fragment did look so */
    uint8_t lc[9];                      /* the LC that said clear */
    dmr_emb_cmp cmp;                    /* this superframe's fragments against it */
};
void hs_dg_reset(struct hs_dgate *g);
/* a burst of the link's timeslot, as hs_dmr_rx, with the stream it came in
 * (@stream 0: the server gave none) and the packet's IDs: a voice burst's
 * frames are in g->f, after those held; the caller takes them out (g->n = 0)
 * when g->crypt is 0 */
enum hs_dmr_kind hs_dg_in(struct hs_dgate *g, const uint8_t burst[HS_DMR_BURST], int frame_type, int dtype,
                          uint32_t stream, uint32_t src, uint32_t dst, int priv, uint32_t now);

/* ------------------------------------------------------------ YSF */
#define HS_YSF_FRAME 120

struct hs_ysf_tx {
    char src[11], dst[11];
    uint8_t q[5][9];
    int q_n;
    int fn;                             /* the next V/D frame's number, 0..6 */
    uint8_t last[9];
};
/* the header frame into @out */
void hs_ysf_tx_begin(struct hs_ysf_tx *t, const char *src, const char *dst, uint8_t out[HS_YSF_FRAME]);
/* a frame in; 1 when a V/D mode 2 frame is ready in @out */
int hs_ysf_tx_frame(struct hs_ysf_tx *t, const uint8_t ambe[9], uint8_t out[HS_YSF_FRAME]);
/* the end: the last frames padded (1) or none (0), then the terminator */
int hs_ysf_tx_end(struct hs_ysf_tx *t, uint8_t voice[HS_YSF_FRAME], uint8_t term[HS_YSF_FRAME]);

/* a YSF frame from the network through the radio's own receiver: its
 * voice frames (0, or 5 for a V/D frame), the source callsign when this
 * frame carried it (header, or V/D FN 1) */
struct hs_ysf_rx;                       /* hs_frame.c: the receiver, large */
struct hs_ysf_rx *hs_ysf_rx_get(void);  /* the one the hotspot uses */
void hs_ysf_rx_reset(struct hs_ysf_rx *r);
int hs_ysf_rx(struct hs_ysf_rx *r, const uint8_t frame[HS_YSF_FRAME], uint8_t voice[5][9], char src[11],
              int *header, int *term);

/* ------------------------------------------------------------ M17 */
struct hs_m17_tx {
    uint8_t lich[28];
    uint8_t half[8];
    int have_half;
    uint16_t fn;
};
/* from @dst ("" ALL) and @src, CAN 0 */
void hs_m17_tx_begin(struct hs_m17_tx *t, const char *dst, const char *src);
/* a Codec 2 frame in (8 bytes); 1 when a 16-byte payload is ready (*fn its number) */
int hs_m17_tx_frame(struct hs_m17_tx *t, const uint8_t c2[8], uint8_t payload[16], uint16_t *fn);
/* the end: the last payload (a lone frame padded with Codec 2's silence: a repeat of it) */
int hs_m17_tx_end(struct hs_m17_tx *t, uint8_t payload[16], uint16_t *fn);
/* the source callsign out of a LICH (28 bytes) */
void hs_m17_src(const uint8_t lich[28], char out[10]);

/* ------------------------------------------------------------ D-STAR */
struct hs_dstar_tx {
    uint8_t hdr[41];
    char msg[21];
    uint32_t n;                         /* voice frames sent */
};
void hs_dstar_tx_begin(struct hs_dstar_tx *t, const uint8_t hdr41[41], const char *msg);
/* the next voice frame's counter (0..20) and slow data */
int hs_dstar_tx_frame(struct hs_dstar_tx *t, uint8_t slow[3]);

#endif
