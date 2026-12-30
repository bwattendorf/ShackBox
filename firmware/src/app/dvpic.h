/* Icom's D-STAR pictures (Share Pictures) taken out of a call's data
 * (dvpic.c): the pure parts, without the card, the radio or LVGL, so the
 * host tests run them (tests/test_dvpic.c).
 *
 * The format is not published. What is here was worked out from our own
 * recordings of an ID-52 (issue #157; tests/data/dvpic) and from public
 * standards: JARL's for the data channel (picfile.h), ITU-T T.81 for JPEG.
 *
 * The data bytes of a call in order, simple data for a picture sent with
 * voice and fast data for TX ALL, are the same stream of packets:
 *
 *   $$Pic,<my>,<receiver>,<nn><cc><binary><CR>
 *
 *   nn  two characters, the same in all packets of a picture, also when
 *       the same picture is sent again; the next picture has the next one
 *   cc  two hex digits: the sum of the bytes of "<my>,<receiver>,<nn>"
 *   the binary part, escaped (0xEF, x is the byte x ^ 0x80):
 *     0     the format: bits 0-1 the quality (0: 25, 1: 50, 2: 75),
 *           bits 3-4 the size (0: 160x120, 1: 320x240, 2: 640x480)
 *     1, 2  the tile's column and row
 *     ..    the tile, 16 x 16 pixels: one baseline JPEG MCU, 4:2:0, with
 *           T.81 Annex K's Huffman tables, the DC prediction from 0, a 0
 *           stuffed after each 0xFF, filled up with 1 bits
 *     last  the sum of the bytes before it
 *
 * So a tile is what JPEG calls a restart interval of one MCU, and the
 * file is made without decoding: headers, the tiles with RST0..7 between
 * them, EOI. A tile that did not come is grey. */
#ifndef DVPIC_H
#define DVPIC_H

#include <stdint.h>

#define DVP_CALL     8                  /* a callsign's characters, at most */
#define DVP_PACKET   1200               /* a packet's bytes, at most (the longest recorded: 190) */
#define DVP_TILES    (40 * 30)          /* 640 x 480 */
#define DVP_NOTE     96                 /* the JPEG's comment, at most, its 0 with it */
#define DVP_HEAD     (640 + 4 + DVP_NOTE)       /* the JPEG's headers, at most */

/* a packet put together from the call's bytes */
struct dvp_rx {
    int n;                              /* bytes in buf; -1: none begun */
    uint8_t buf[DVP_PACKET];
    uint32_t good, bad;                 /* packets */
};

/* what a good packet carries; @data inside the dvp_rx, until its next byte */
struct dvp_tile {
    char my[DVP_CALL + 1], to[DVP_CALL + 1], nn[3];
    uint8_t format, x, y;
    const uint8_t *data;
    int len;
};

/* a picture being received */
struct dvp_pic {
    char my[DVP_CALL + 1], to[DVP_CALL + 1], nn[3];
    uint8_t format;
    int w, h, cols, rows, quality;
    int got;                            /* tiles here */
    uint32_t no_room;                   /* tiles the store had no room for */
    uint8_t *store;                     /* the caller's */
    uint32_t size, used;
    uint32_t at[DVP_TILES];             /* each tile's place << 12 | its length; 0: not here */
    char note[DVP_NOTE];                /* the file's comment (dvp_note); "" none */
    /* the file being given out */
    int piece, head_n;
    uint32_t off;
    uint8_t head[DVP_HEAD];
};

void dvp_rx_reset(struct dvp_rx *r);
/* The next data byte of the call: 1 and *@t when it ends a good packet
 * (both sums right, a format and a place that exist, a whole MCU), else 0 */
int dvp_rx_byte(struct dvp_rx *r, uint8_t c, struct dvp_tile *t);

/* a format's sides and quality: 0, or -1 not known */
int dvp_format(int format, int *w, int *h, int *quality);
/* a picture begun with @t's names and format, its tiles to be kept in
 * @store (@size bytes, below 1 MB); the tile itself is not put */
void dvp_begin(struct dvp_pic *p, const struct dvp_tile *t, uint8_t *store, uint32_t size);
/* 1 if @t belongs to this picture */
int dvp_same(const struct dvp_pic *p, const struct dvp_tile *t);
/* the tile kept: 1; 0 it was here already; -1 no room */
int dvp_put(struct dvp_pic *p, const struct dvp_tile *t);
/* The tiles @from has and @p has not, put into @p: the same picture heard
 * in an earlier call. How many, or -1 and nothing changed: another
 * picture (its names, number or format, or more than one in four of the
 * tiles both have differ: a sender may begin its numbers again) */
int dvp_merge(struct dvp_pic *p, const struct dvp_pic *from);
/* Tile @i (row by row) as 16 x 16 pixels, red, green, blue: 1; 0 if it is
 * not here. What the viewer makes of the file, but for the rounding */
int dvp_pixels(const struct dvp_pic *p, int i, uint8_t rgb[16 * 16 * 3]);

/* -- sending */
/* 16 x 16 pixels, red, green, blue, as a tile's MCU for @quality into
 * @out: its length, or 0 when @max is not enough */
int dvp_encode(const uint8_t rgb[16 * 16 * 3], int quality, uint8_t *out, int max);
/* @t's packet into @out, as an ID-52 makes it, byte for byte (the test
 * compares them): its length, or 0 when @max is not enough */
int dvp_packet(const struct dvp_tile *t, uint8_t *out, int max);

/* What a JPEG of ours says of itself, in a comment (COM) right after its
 * first segment: "D-STAR picture from N0CALL to CQCQCQ, 76 of 80 parts,
 * 2026-12-29 14:01 UTC", the time left out if it is not known */
struct dvp_said {
    char my[DVP_CALL + 1], to[DVP_CALL + 1];
    int got, all;
    char when[24];                      /* "2026-12-29 14:01 UTC" or "" */
};
/* the comment for @p as it is now; @when "" not known */
void dvp_note(struct dvp_pic *p, const char *when);
/* the comment read from a file's first @n bytes: 1, or 0 none of ours */
int dvp_read_note(const uint8_t *file, int n, struct dvp_said *s);

/* the JPEG file in parts: dvp_file(), then dvp_read() until it gives 0 */
void dvp_file(struct dvp_pic *p);
uint32_t dvp_size(const struct dvp_pic *p);     /* the file's bytes, after dvp_file() */
int dvp_read(struct dvp_pic *p, uint8_t *out, int max);

#endif
