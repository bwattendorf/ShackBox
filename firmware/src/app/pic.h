/* PICTURE (pic.c): D-STAR calls with data kept on the card, and the
 * pictures in \IC-705\PICTURE listed and shown. Receive only: nothing
 * here transmits. The files and what is known of the data: picfile.h.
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
 * The viewer (PIC_VIEW, in the remote task too): a RAW file's sidecar
 * as text, or a baseline JPEG decoded by TJpgDec (LVGL's copy, MIT
 * compatible) straight to the size shown, never the whole picture in RAM:
 * the pixels in a buffer from the heap, given back with PIC_UNVIEW. */
#ifndef PIC_H
#define PIC_H

#include <stdint.h>
#include "picfile.h"

enum { PIC_NONE, PIC_LOOK, PIC_VIEW, PIC_UNVIEW };
enum { PIC_CAP_OFF, PIC_CAP_FAST, PIC_CAP_ANY };        /* what makes a call kept */
enum { PIC_V_NONE, PIC_V_BUSY, PIC_V_IMAGE, PIC_V_TEXT, PIC_V_FAILED };

#define PIC_LIST   24                   /* listed: the pictures received and the RAW files, newest first, then other JPEGs */
#define PIC_VIEW_W 400                  /* the viewer's box */
#define PIC_VIEW_H 224
#define PIC_TEXT   1024                 /* a sidecar shown, at most */

struct pic_file {
    char name[13];
    uint32_t bytes;
    int jpg;                            /* 1 a JPEG, 0 a RAW capture */
};

struct pic_status {
    unsigned list_seq;                  /* moves on when the list changes */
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
    unsigned view_seq;                  /* moves on with each PIC_VIEW / PIC_UNVIEW done */
    int view;                           /* PIC_V_* */
    int view_w, view_h;                 /* PIC_V_IMAGE: the pixels' size */
    int pic_w, pic_h;                   /* ... and the picture's */
    char view_name[13];
};

void pic_init(void);                    /* before the radio runs: the tap set */
/* the vocoders' task: dstar_tap's records (dstar.h) into the ring */
void pic_tap(int what, const uint8_t *p, int n);
void pic_set_capture(int mode);         /* any task; PIC_CAP_FAST at the start */
/* any task: @job, with @name for PIC_VIEW; one asked while one waits
 * replaces it */
void pic_ask(int job, const char *name);
void pic_status(struct pic_status *out);        /* any task */
int pic_list(int i, struct pic_file *out);      /* the @i-th: 0, or -1 */
/* PIC_V_IMAGE: the pixels (RGB565, view_w x view_h); valid until the
 * next PIC_VIEW or PIC_UNVIEW is asked. PIC_V_TEXT: the text. */
const uint16_t *pic_view_pixels(void);
const char *pic_view_text(void);
void pic_poll(void);                    /* the remote task */
void pic_flush(void);                   /* switching off: a capture ended and kept */

#endif
