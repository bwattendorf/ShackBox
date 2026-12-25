/* SELCAL (aeronautical selective calling) receive for ShackBox
 * (shackbox-modes, crates/selcal and crates/shackbox-ffi/src/selcal_if.rs).
 *
 * SELCAL alerts an aircraft crew that a ground station is calling them:
 * the station sends two tone pulses of two tones each, which spell the
 * aircraft's four-character code (e.g. AB-CD). Push the radio's AM
 * receive audio at 12000 Hz (signed 16-bit mono) and take each decoded
 * code; set one code as the alert target.
 *
 * Two tone sets: SELCAL-16 (tones = 16, designations A..S) and SELCAL-32
 * (tones = 32, adding T..Z and the digits 1..9). Tone frequencies and
 * the format are from ICAO Annex 10 Volume III (Amendment 91 for the
 * expansion); see docs/PROVENANCE.md. No decoder source was read.
 *
 * Receive only: nothing here transmits or keys a radio. Airband
 * listening is allowed in the US; in the UK (Wireless Telegraphy Act 2006
 * s.48) and Germany it is an offence, and Japan forbids divulging or
 * using what is heard (the same note as ACARS). Integers and pointers
 * only; one task. */
#ifndef SHACKBOX_SELCAL_H
#define SHACKBOX_SELCAL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sbx_selcal_code {
    char code[5];       /* the four designation characters then a NUL */
    uint8_t tones[4];   /* tone indices into the alphabet, same order as code */
    uint8_t is_target;  /* 1 if code equals the alert target, else 0 */
    uint8_t reserved;
    uint32_t seq;       /* counts codes since sbx_selcal_init */
};

struct sbx_selcal_counts {
    uint32_t pulses;    /* two-tone pulses that reached full length */
    uint32_t codes;     /* codes decoded (pulse, gap, pulse) */
    uint32_t targets;   /* decoded codes that matched the target */
    uint32_t lost;      /* codes dropped: the queue (8) was full */
};

/* tones = 16 (SELCAL-16) or 32 (SELCAL-32); rate_hz 4000..96000 (12000
 * for the firmware feed). 0, or -1 for a bad alphabet or rate. Forgets
 * everything, including the target. */
int  sbx_selcal_init(int tones, int rate_hz);
/* Set the alert target to the four characters at code (NOT
 * NUL-terminated; exactly four read), or clear it when code is NULL.
 * Lower-case letters are taken as their upper-case designation. 0, or -1
 * if not started or a character is not a tone of the current alphabet. */
int  sbx_selcal_set_target(const char *code);
void sbx_selcal_push(const int16_t *x, int n);
void sbx_selcal_flush(void);   /* give a code ending on the last tone */
void sbx_selcal_counts(struct sbx_selcal_counts *out);
/* 1 and the oldest waiting code into out, or 0: none. Given once each. */
int  sbx_selcal_take(struct sbx_selcal_code *out);

#ifdef __cplusplus
}
#endif
#endif
