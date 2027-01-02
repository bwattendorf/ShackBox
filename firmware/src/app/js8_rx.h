/* JS8 receive (js8_rx.c), for the JS8 screen (js8_ui.c) of the card app
 * JS8.BIN (apps/js8/js8_app.c): shackbox-modes' JS8 receiver
 * (shackbox_js8.h sbx_js8_*, ported from JS8Core, MIT) run by the app's
 * js8 task, which has the VFP context, the 16 kHz feed and its conversion
 * to 12 kHz. The receiver lives in memory the task lends once
 * (js8_rx_lend: the app's free RAM, megabytes): every speed over 100..3100
 * Hz with the slot's audio kept for three passes (Slow needs 1.6 MB); less
 * memory keeps less (one pass, then a narrower band).
 *
 * Slots: on the UTC clock (js8_utc_ms: rtos/ontime.h's rule), the submode's 15, 10,
 * 6 or 30 s from the start of each minute; each slot's audio is fed, then
 * decoded (sbx_js8_finish) in the ft8 task, and its frames put in the
 * page's list, a message's last frame with the whole message.
 *
 * JSC text is read with the dictionary (js8_dict.h: \IC-705\JS8JSC.BIN,
 * in RAM once its CRC is right; taken from the next decode on); without it
 * such frames show as "[JSC text: dictionary not loaded]". Heartbeats, CQs,
 * directed commands, compound calls and Huffman text read in full either
 * way.
 *
 * Receive only: nothing here keys or transmits (js8_tx.h sends). Decodes
 * our own frames on a PC (synthetic audio, also checked against JS8Core's
 * decoder); NOT tried on a radio or on real stations yet. */
#ifndef JS8_RX_H
#define JS8_RX_H

#include <stdint.h>

/* the submodes offered (shackbox_js8.h's numbers in .lib) */
#define JS8_SUBS 4
struct js8_sub {
    uint8_t lib;                        /* SBX_JS8_NORMAL .. */
    uint8_t slot_s;                     /* the slot */
    uint16_t start_ms;                  /* a frame's start into its slot */
    uint16_t sym;                       /* samples a symbol at 12 kHz */
    const char *name;
};
extern const struct js8_sub js8_subs[JS8_SUBS];

/* the receiver's biggest need, sbx_js8_size of Slow, 100..3100 Hz, the
 * audio kept, and some over: the app's room is checked against it at the
 * link (src/Makefile, JS8.BIN), and it against the library in
 * tests/test_js8_dict.c */
#define JS8_RX_MOST   1640000u

#define JS8_LINES     12                /* the page's list: the newest kept */
#define JS8_LINE_TEXT 112

struct js8_line {
    uint32_t slot_s;                    /* the slot's start, UTC seconds of the day */
    int16_t snr_db;
    int16_t dt_cs;                      /* start vs nominal, hundredths of a second */
    uint16_t hz;                        /* tone 0, audio Hz */
    uint8_t kind;                       /* frame type bits (SBX_JS8_FIRST ..) */
    uint8_t message;                    /* struct sbx_js8_decode's */
    uint8_t complete;                   /* text is a whole message (its last frame heard) */
    char text[JS8_LINE_TEXT];           /* NUL-ended */
};

/* the gui task: receive in submode @sub_i (js8_subs), or stop (@on 0); a
 * change starts a new receiver */
void js8_rx_on(int on, int sub_i);
/* the list's line @i (0 the newest) into *@out: 0, or -1 no such line */
int js8_rx_line(int i, struct js8_line *out);
uint32_t js8_rx_seq(void);              /* changes with each line put or the list cleared */
uint32_t js8_rx_total(void);            /* lines ever put (absolute); the last JS8_LINES are kept */
void js8_rx_clear(void);

struct js8_rx_status {
    int on;                             /* the task feeds the receiver */
    int bad;                            /* the receiver refused (the area too small) */
    int no_time;                        /* no UTC time (the GPS's): no slots */
    int keep;                           /* the slot's audio kept (three passes) */
    int lo_hz, hi_hz;                   /* the band searched */
    int listening;                      /* inside a slot, feeding it */
    uint32_t slots;                     /* slots decoded */
    int last_n;                         /* frames in the last slot, -1 none yet */
    uint32_t lost;                      /* audio dropped: the task fell behind, samples */
};
void js8_rx_status(struct js8_rx_status *out);

/* UTC ms of the day by the one rule for what must be on time (rtos/ontime.h:
 * the GPS's, else the network's or a PC's while good: ontime.h), -1 not known: the
 * app's (js8_app.c) */
int32_t js8_utc_ms(void);

/* the js8 task (js8_app.c) only */
void js8_rx_lend(void *at, uint32_t len);   /* the receiver's memory, once */
int js8_rx_wanted(void);                /* the screen asks */
/* feed the receiver from the task's 16 kHz ring (@ring, @ring_n samples,
 * @w written so far) from *@r on, at UTC @utc_ms of the day (-1 unknown):
 * the work area claimed first, the receiver (re)started as asked, each
 * slot decoded at its end */
void js8_rx_step(const int16_t *ring, uint32_t ring_n, uint32_t w, uint32_t *r, int32_t utc_ms);
void js8_rx_push(const int16_t *x, int n);  /* the 12 kHz conversion's output */
void js8_rx_let_go(void);               /* the receiver stopped (started again when asked) */

#endif
