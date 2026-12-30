/* PICTURE's pure parts (picfile.c), without the card, the radio or LVGL,
 * so the host tests run them (tests/test_picfile.c).
 *
 * What is known, and from where. The D-STAR transport is JARL's
 * "Digitalization Technology Standard for Amateur Radio" (STD 6.0, the
 * English edition, jarl.org/English/7_dstar/STD6_0_E.pdf):
 *   6.1   the slow data: two 24-bit data frames joined into a 6-byte
 *         block, its first byte a mini header: 0x3X simple data (X bytes,
 *         1..5), 0x4X the message (part X), 0x5X the header resent,
 *         0x66 no data, 0x8X fast data of X bytes (1..15), 0x9X fast data
 *         of 16 + X bytes (X 0..C), 0xCX code squelch;
 *   7.1-7.3 fast data: blocks 1..10 a 420 ms superframe, block 1 frames
 *         1 (its voice only, the one sent with the sync) to 3, the others
 *         frames 2k-1 and 2k (k = 2..10, the frame numbers here 0..20 as
 *         dstar_core.h's voice_n); a block's bytes: the mini header, 2
 *         data, a guard byte, 2 data (the two data frames), then of each
 *         voice frame 4 data, a "mitigation" byte (0x02), 4 data: block 1
 *         voices 2, 3, 1 (28 bytes), the others 2k-1, 2k (20 bytes);
 *   7.4, Ap1 the scrambler x^7 + x^4 + 1, all ones at the start of each
 *         data frame and of each voice frame that carries fast data.
 * The bit order (bit i of a frame on the air = byte i / 8, bit i % 8)
 * and the 24-bit slow data's scrambling are dstar_core.c's; that the
 * voice frame's 72 bits are scrambled the same way, from bit 0 of the
 * frame, is our reading of 7.4's figure and is to be checked against a
 * real transfer.
 *
 * How Icom's Picture function puts a picture into that data is not in
 * JARL's standard; it was worked out from recordings, dvpic.h has it.
 * The call is kept as it came too (a RAW file below).
 *
 * Files, all in \IC-705\PICTURE:
 *   RAWnnnnn.BIN  a call with data, frame by frame as received (below);
 *                 nnnnn 00001..99999, the next after the highest there
 *   RAWnnnnn.TXT  its sidecar: the callsigns, the time, the counts
 *   DVPnnnnn.JPG  a picture received (dvpic.c), numbered like the RAW files
 *   *.JPG         pictures (copied there; listed, and shown if baseline)
 *
 * RAWnnnnn.BIN: PIC_RAW_MAGIC (16 bytes), then records, each a type byte,
 * a length byte and that many bytes:
 *   'B' 4   the call began: the radio's uptime in ms, little endian
 *   'H' 42  the radio header: 1 if its P_FCS was right, then its 41 bytes
 *           (flags 3, RPT2 8, RPT1 8, YOUR 8, MY1 8, MY2 4, P_FCS 2)
 *   'F' 13  a frame: its number 0..20 (0 the one with the data sync),
 *           then its 96 bits as on the air (not descrambled), 12 bytes
 *   'L' 4   frames lost here (the card too slow), little endian
 *   'E' 0   the call ended
 */
#ifndef PICFILE_H
#define PICFILE_H

#include <stdint.h>
#include "sd_paths.h"

#define PIC_MAX_NO     99999
#define PIC_RAW_MAGIC  "OPEN705 DVRAW 1\n"
#define PIC_MAGIC_LEN  16

/* the records' types and lengths */
#define PIC_R_BEGIN  'B'
#define PIC_R_HEADER 'H'
#define PIC_R_FRAME  'F'
#define PIC_R_LOST   'L'
#define PIC_R_END    'E'
#define PIC_HEADER_BYTES 41
#define PIC_REC_MAX  (2 + 1 + PIC_HEADER_BYTES)   /* the longest record */

/* ------------------------------------------------------------ names */

/* @name's number if it is "RAWnnnnn.BIN" (any case), else -1 */
int pic_raw_number(const char *name);
/* "RAWnnnnn.BIN" / "RAWnnnnn.TXT" for @n into @out (13 bytes) */
void pic_raw_name(char *out, int n);
void pic_side_name(char *out, int n);
/* the same for a picture received, "DVPnnnnn.JPG" */
int pic_dvp_number(const char *name);
void pic_dvp_name(char *out, int n);
/* 1 if @name (8.3) ends in ".JPG" (any case) */
int pic_is_jpg(const char *name);

/* ------------------------------------------------------------ the data */

enum { PIC_D_NONE, PIC_D_FAST, PIC_D_SIMPLE, PIC_D_OTHER, PIC_D_BAD };

/* The slow and fast data of a call, a frame at a time */
struct pic_data {
    int next;                           /* the frame expected; -1 none yet */
    uint8_t v0[9], va[9];               /* voice 0 (block 1's last), the block's first voice */
    uint8_t slow[6];                    /* the block's two data frames, descrambled */
    int have_v0;                        /* voice 0 of this superframe seen */
    /* the last block done */
    uint8_t out[28];
    int out_n, out_block;
    /* counts */
    uint32_t frames, fast_blocks, fast_bytes, simple_bytes, bad_blocks, other_blocks;
};

void pic_data_reset(struct pic_data *d);
/* Frame @n (0..20, 0 the one with the data sync) of a call, its 96 bits
 * as on the air in @raw (12 bytes). When it ends a block (an even @n,
 * frames n - 1 and n both in): PIC_D_FAST or PIC_D_SIMPLE with the
 * block's bytes in d->out (d->out_n, block d->out_block 1..10),
 * PIC_D_OTHER (the message, the header resent, no data, ...), PIC_D_BAD
 * (a fast data length that does not fit); else PIC_D_NONE. Any @n and
 * any bytes are taken. */
int pic_data_frame(struct pic_data *d, int n, const uint8_t raw[12]);

/* the scrambler's first @bits bits (x^7 + x^4 + 1, all ones), packed as
 * the frames are (bit i: byte i / 8, bit i % 8), into @out */
void pic_pn(uint8_t *out, int bits);

/* ------------------------------------------------------------ sending */

/* Data as a call's frames, the way an ID-52 sends a picture without voice
 * (TX ALL; its recordings, tests/data/dvpic): 20 bytes in every block,
 * block 1's too, whose third voice frame (the one with the sync) goes out
 * before it and stays filler; after each 21 of them, about once a second,
 * three blocks without data, their voice frames two of the ID-52's own
 * (idle in picfile.c), two of silence, the rest the ID-52's again. Past
 * the end: blocks without data, silence, as long as it is asked.
 *
 * With voice (its PTT held meanwhile; its recordings too): @talk set, from
 * the next block on, wherever in a packet, the voice frames are the
 * caller's and the data goes as simple data, 5 bytes a block, a block that
 * ends a packet shorter; @talk cleared, fast data again the same way. */
#define PIC_TX_VOICE_BYTES 5            /* a block's, with voice */
struct pic_tx {
    const uint8_t *p;
    uint32_t n;                         /* its bytes */
    volatile uint32_t at;               /* sent so far */
    volatile int done;                  /* all sent, and a block without data after it */
    int talk;                           /* the caller's, before each frame: voice with it */
    int over;                           /* a superframe begun with nothing left to send */
    int k;                              /* the frame, 0..20 */
    int kind;                           /* the block being sent */
    int run, rest, idle;                /* blocks of data since the pause; its blocks to come, voice frames so far */
    uint8_t slow[6], va[9], vb[9];
};
void pic_tx_begin(struct pic_tx *t, const uint8_t *p, uint32_t n);
/* the next frame's 96 bits as on the air into @f; @voice AMBE's: the next
 * voice frame with @talk, else silence. May be @f itself */
void pic_tx_frame(struct pic_tx *t, const uint8_t voice[9], uint8_t f[12]);
/* how many frames @n bytes take without voice, until done */
uint32_t pic_tx_frames(uint32_t n);

/* ------------------------------------------------------------ the ring */

/* Whole records from the radio's task (one writer) to the card's (one
 * reader). @n a power of two. A record that does not fit is dropped and
 * counted, never cut. */
struct pic_ring {
    uint8_t *buf;
    uint32_t n;
    volatile uint32_t wr, rd;           /* bytes put, taken, ever */
    volatile uint32_t lost;             /* records dropped */
};
/* a record: @type, @len bytes of @p (@len <= 255); 0, or -1 dropped */
int pic_ring_put(struct pic_ring *r, int type, const uint8_t *p, int len);
/* the oldest record whole into @out (@max bytes): its size (2 + its
 * length), or 0 if none waits */
int pic_ring_take(struct pic_ring *r, uint8_t *out, int max);
void pic_ring_skip(struct pic_ring *r); /* all waiting dropped (the reader's) */

/* ------------------------------------------------------------ the sidecar */

struct pic_side {
    char file[13];                      /* RAWnnnnn.BIN */
    char my[9], sfx[5], your[9], rpt1[9], rpt2[9];      /* "" if no header was heard */
    char when[32];                      /* "2026-12-15 12:34:56 UTC", or "" unknown */
    uint32_t uptime_ms;                 /* the call's start */
    uint32_t frames, fast_blocks, fast_bytes, simple_bytes, bad_blocks, lost;
};
/* the callsigns from a radio header (41 bytes; anything not printable a
 * '?', trailing spaces cut) into @s */
void pic_side_header(struct pic_side *s, const uint8_t *h);
/* RAWnnnnn.TXT's text into @out (@size): its length */
int pic_side_text(char *out, int size, const struct pic_side *s);

/* ------------------------------------------------------------ the viewer */

/* A @w x @h picture into a @vw x @vh box, never enlarged: the size shown
 * (*ow, *oh, at least 1 each); 0, or -1 for a size not taken (0, or over
 * 4096) */
int pic_fit(int w, int h, int vw, int vh, int *ow, int *oh);
/* RGB888 to RGB565 */
static inline uint16_t pic_565(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

#endif
