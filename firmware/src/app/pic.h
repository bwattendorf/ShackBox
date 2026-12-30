/* PICTURE (pic.c): D-STAR calls with data kept on the card, the pictures
 * in \IC-705\PICTURE listed and shown, and one of them made ready to be
 * sent. The files and what is known of the data: picfile.h.
 *
 * The D-STAR receiver (modes/dstar.c, dstar_tap) hands each call's
 * header and frames to pic_tap() in the vocoders' task; they wait in a
 * ring of whole records. The remote task, the card's owner, takes them
 * in its turn (pic_poll, main.c card_poll): the slow and fast data read
 * (picfile.c) as they come, and the last PRE_FRAMES frames kept. A call
 * whose data says it carries fast data (or, with PIC_CAP_ANY, any simple
 * data too) becomes RAWnnnnn.BIN from its start, written 64 KB at a time
 * (fat_stream_add, a buffer from the FreeRTOS heap while it lasts), and
 * at its end named, with its sidecar RAWnnnnn.TXT. A call without data
 * never touches the card. The ring, the frames kept and the list are
 * from the heap too, once (pic_init): the program image has no room.
 *
 * An Icom picture in that data (dvpic.h), with voice or in fast data, is
 * put together as its parts come and kept at the call's end as
 * DVPnnnnn.JPG, whatever CAPTURE is but OFF; parts not heard are grey.
 * One with parts missing stays in the heap a while (PICT_KEEP): the same
 * picture in a later call, the rest of one cut in two or one sent again,
 * fills them in, in the same file.
 *
 * The page has one picture buffer (PIC_W x PIC_H pixels, RGB565, from the
 * heap while the page is open) and asks what is drawn in it:
 *   PIC_LIVE    the picture coming in, a tile as soon as it is heard, in
 *               the first LIVE_W x LIVE_H; none coming in: the last one
 *   PIC_THUMBS  the list's files from pic_ask_thumbs()'s, small
 *   PIC_VIEW    a file: a RAW one's sidecar as text, or a baseline JPEG
 *               decoded by TJpgDec (LVGL's copy, MIT compatible) straight
 *               to what is shown of it, never the whole picture in RAM
 *   PIC_SEND    a JPEG made into a picture to send, of the size and the
 *               quality asked for: all its packets in memory, then what
 *               the other end will see of it, read back from them, in the
 *               first LIVE_W x LIVE_H. pic_send_start(), on the operator's
 *               touch, has app/dv_send.c send it, which does the asking
 *   PIC_CLOSE   the buffer given back
 * All in the remote task; pic_status().mode says what the buffer holds. */
#ifndef PIC_PAGE_H
#define PIC_PAGE_H

#include <stdint.h>
#include "picfile.h"

enum { PIC_NONE, PIC_LOOK, PIC_LIVE, PIC_THUMBS, PIC_VIEW, PIC_CLOSE, PIC_SEND };
enum { PIC_CAP_OFF, PIC_CAP_FAST, PIC_CAP_ANY };        /* what makes a call kept */
enum { PIC_V_NONE, PIC_V_BUSY, PIC_V_IMAGE, PIC_V_TEXT, PIC_V_FAILED };
/* the picture to send: being made, ready, or why not: more data than
 * there is room for, no callsign of our own (SET > My Station), the rest */
enum { PIC_S_NONE, PIC_S_BUSY, PIC_S_READY, PIC_S_LONG, PIC_S_CALL, PIC_S_FAILED };

#define PIC_LIST   24                   /* listed: the pictures received and the RAW files, newest first, then other JPEGs */
#define PIC_W      400                  /* the buffer, and the viewer's box */
#define PIC_H      224
#define PIC_LIVE_W 320                  /* the live picture: 160 x 120 twice as big, 640 x 480 half */
#define PIC_LIVE_H 240
#define PIC_SMALL_W 80                  /* the one of the main screen (pic_alert_ui.h) */
#define PIC_SMALL_H 60
#define PIC_THUMB_N 6                   /* the history's */
#define PIC_THUMB_W 120
#define PIC_THUMB_H 90
#define PIC_TEXT   1024                 /* a sidecar shown, at most */

struct pic_file {
    char name[13];
    uint32_t bytes;
    int jpg;                            /* 1 a JPEG, 0 a RAW capture */
};

/* a picture received: from its data, or its file's comment */
struct pic_about {
    char my[9], to[9], when[24];        /* "2026-12-29 14:01 UTC"; "" not known */
    int got, all;                       /* tiles; all 0: nothing known */
};

struct pic_thumb {
    char name[13];                      /* "" none here */
    uint32_t bytes;
    int w, h;                           /* the pixels' size (0: none, a RAW file or not read) */
    int done;                           /* read, w x h or not */
    struct pic_about about;
};

struct pic_status {
    unsigned list_seq;                  /* moves on when the list changes */
    unsigned deleted;                   /* moves on when a deletion has ended */
    int open;                           /* \IC-705 open (card_open) */
    int looked;                         /* the folder read */
    int capture;                        /* PIC_CAP_* */
    int in_call;                        /* a D-STAR call being received */
    int capturing;                      /* ... and being kept, in name[] */
    char from[16];                      /* "N0CALL /705", "" not heard */
    char name[13];                      /* being kept, or the last kept */
    uint32_t frames, fast_bytes, simple_bytes, bad_blocks, lost, file_bytes;
    int parts, parts_all;               /* of the picture coming in; parts_all 0: none */
    int error;                          /* the last job's E_ code, 0 none */
    char note[64];                      /* what the last job came to */
    int n;                              /* files listed */
    int mode;                           /* what the buffer holds: PIC_LIVE, PIC_THUMBS, PIC_VIEW; PIC_NONE nothing yet */
    int no_buffer;                      /* no memory for it */
    unsigned draw_seq;                  /* moves on when something is drawn */
    /* the picture coming in, or the last one */
    struct pic_about live;
    int live_on;                        /* 1 coming in */
    int live_w, live_h, live_quality;
    int live_x, live_y;                 /* the tile last heard */
    char live_name[13];                 /* its file, once kept */
    unsigned live_id;                   /* moves on with each one begun, also the rest of one */
    unsigned small_seq;                 /* moves on when pic_small() is drawn in */
    /* PIC_VIEW */
    unsigned view_seq;                  /* moves on with each one done */
    int view;                           /* PIC_V_* */
    int view_w, view_h;                 /* PIC_V_IMAGE: the pixels drawn, amid the buffer */
    int pic_w, pic_h;                   /* the picture's */
    int view_zoom;                      /* as asked */
    int view_x, view_y, view_sw, view_sh;       /* the part of the picture shown */
    struct pic_about view_about;
    char view_name[13];
    /* PIC_SEND */
    int send;                           /* PIC_S_* */
    int send_s;                         /* PIC_S_READY: the seconds it takes, all of it */
    uint32_t send_bytes;
    char send_my[9];
};

void pic_init(void);                    /* before the radio runs: the tap set */
/* the vocoders' task: dstar_tap's records (dstar.h) into the ring */
void pic_tap(int what, const uint8_t *p, int n);
void pic_set_capture(int mode);         /* any task; PIC_CAP_FAST at the start */
/* any task: @job, with @name for PIC_VIEW (fitted); one asked while one
 * waits replaces it */
void pic_ask(int job, const char *name);
/* PIC_VIEW with @zoom 0 (fitted, never bigger than it is), 1, 2 or 4 and
 * the picture's point @cx, @cy in the middle, as far as its edges allow */
void pic_ask_view(const char *name, int zoom, int cx, int cy);
void pic_ask_thumbs(int top);           /* PIC_THUMBS, the list's files from @top on */
/* PIC_SEND of the JPEG @name in @format (dvpic.h: its size and quality) */
void pic_ask_send(const char *name, int format);
/* the gui task, in the operator's touch: the one ready sent from its byte
 * @from on (0, or pic_send_rest()'s), as many whole packets as one
 * transmission takes. TXG_* as dv_send_pic_start (dv_send.h);
 * TXG_NO_MODE: none ready, or nothing left */
int pic_send_start(uint32_t from);
/* what is left once @at bytes of it have gone out: from the packet cut
 * there on; at its end (send_bytes) nothing is */
uint32_t pic_send_rest(uint32_t at);
/* off the card, from any task: @name (a RAW file with its sidecar), or
 * every RAW file. One being received stays. st.deleted moves on at the end,
 * st.error and st.note say what came of it */
void pic_delete(const char *name);
void pic_delete_raw(void);
int pic_thumb(int i, struct pic_thumb *out);    /* the @i-th: 0, or -1 */
void pic_status(struct pic_status *out);        /* any task */
int pic_list(int i, struct pic_file *out);      /* the @i-th: 0, or -1 */
/* the buffer, or 0; valid until PIC_CLOSE is asked. PIC_VIEW: rows of
 * PIC_W, the picture amid them; PIC_LIVE: rows of PIC_LIVE_W */
const uint16_t *pic_pixels(void);
/* the picture coming in, or the last one, PIC_SMALL_W x PIC_SMALL_H: always there */
const uint16_t *pic_small(void);
const uint16_t *pic_thumb_pixels(int i);        /* PIC_THUMBS: rows of PIC_THUMB_W */
const char *pic_view_text(void);        /* PIC_V_TEXT, PIC_V_FAILED */
void pic_poll(void);                    /* the remote task */
void pic_flush(void);                   /* switching off: a capture ended and kept */

#endif
