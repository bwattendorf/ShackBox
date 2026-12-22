/* NAVTEX (SITOR-B: CCIR 476 Mode B, FEC) receive for ShackBox
 * (shackbox-modes, crates/navtex and crates/shackbox-ffi/src/navtex_if.rs).
 *
 * 100 baud FSK, 170 Hz shift, B the higher tone (ITU-R M.476-5); messages
 * framed ZCZC B1B2B3B4 ... NNNN (ITU-R M.540-2). Sent on 518 kHz
 * (international), 490 kHz (national) and 4209.5 kHz. With the radio in USB
 * 1 kHz below the frequency, the tones are 915 and 1085 Hz: centre 1000.
 *
 * Push SSB audio (8000, 12000 or 16000 Hz, signed 16-bit mono); read the
 * live text, and take each finished message with its header. The tones may
 * be either way round (found by the decoder). Receive only: nothing here
 * transmits. Tested on synthetic audio only. Integers and pointers only;
 * one task. */
#ifndef SHACKBOX_NAVTEX_H
#define SHACKBOX_NAVTEX_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sbx_navtex_msg {
    uint8_t station;        /* B1: the station's letter, 'A'..'Z' */
    uint8_t subject;        /* B2: the kind of message, 'A'..'Z' */
    uint8_t serial;         /* B3B4: 0..99 (00: always shown) */
    uint8_t complete;       /* 1: ended with NNNN; 0: cut short */
    uint8_t repeat;         /* 1: the same B1-B4 was received well before */
    uint8_t truncated;      /* 1: longer than the 4096 bytes kept */
    uint16_t len;           /* text bytes */
    uint16_t errors;        /* characters lost, shown as '*' */
    uint16_t reserved;
    uint32_t seq;           /* counts finished messages since rx_init */
};

struct sbx_navtex_counts {
    uint32_t both;          /* characters with both copies good */
    uint32_t one;           /* characters repaired from the other copy */
    uint32_t none;          /* characters lost */
    uint32_t syncs;         /* times phased */
    uint32_t bad_headers;   /* ZCZC then no good B1B2B3B4 */
    uint32_t msgs_lost;     /* finished messages overwritten before taken */
    uint32_t chars_lost;    /* live text dropped: the 512-byte ring full */
};

#define SBX_NAVTEX_PHASED   1   /* sbx_navtex_rx_state() bits */
#define SBX_NAVTEX_IN_MSG   2
#define SBX_NAVTEX_REVERSED 4
#define SBX_NAVTEX_TEXT_MAX 4096

/* The NAVTEX state (about 12 kB, mostly the receiver) lives in memory the
 * caller lends, not a static: sbx_navtex_work_init(mem,
 * sbx_navtex_work_size()) before the calls below, sbx_navtex_work_done()
 * before freeing it. With no area lent every call does nothing (returns 0 or
 * nothing); the message filter and name helpers work either way. */
uint32_t sbx_navtex_work_size(void);             /* bytes; any alignment */
int  sbx_navtex_work_init(void *mem, uint32_t len); /* 0; -1 NULL, -2 small, -3 already lent */
void sbx_navtex_work_done(void);                 /* every call does nothing until the next init */

int  sbx_navtex_rx_init(int rate_hz, int center_hz);   /* 0, or -1; forgets everything */
int  sbx_navtex_rx_retune(int center_hz);              /* 0, or -1; keeps the repeat list */
void sbx_navtex_rx_push(const int16_t *x, int n);
int  sbx_navtex_rx_read(char *out, int cap);           /* live text: LF new line, '*' lost */
int  sbx_navtex_rx_state(void);                        /* SBX_NAVTEX_* bits */
int  sbx_navtex_rx_afc(void);                          /* AFC correction, Hz */
void sbx_navtex_rx_counts(struct sbx_navtex_counts *out);
/* 1 and the message (text NUL-terminated, cut to cap - 1), or 0: none */
int  sbx_navtex_msg_take(struct sbx_navtex_msg *m, char *text, int cap);

/* the page's filter: bit 0 = 'A' .. bit 25 = 'Z'; serial 00 and kinds
 * A, B, D, L always pass */
int  sbx_navtex_shows(int station, int subject, int serial, uint32_t stations, uint32_t subjects);
int  sbx_navtex_mandatory(int subject);
int  sbx_navtex_subject_name(int subject, char *out, int cap);   /* length; 0 not a letter */

#ifdef __cplusplus
}
#endif
#endif
