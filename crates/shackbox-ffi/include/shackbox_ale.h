/* 2G ALE (Automatic Link Establishment) receive for ShackBox
 * (shackbox-modes, crates/ale and crates/shackbox-ffi/src/ale_if.rs).
 *
 * MIL-STD-188-141 Appendix A, the waveform of the public Federal Standard
 * FED-STD-1045A: 8-ary FSK, eight tones 750..2500 Hz spaced 250 Hz, each
 * 8 ms (125 symbols/s, 3 bits a tone, 375 bit/s). An ALE word is 24 bits
 * (a 3-bit preamble word type, then three 7-bit characters); each half is
 * extended-Golay (24,12) coded, interleaved with one stuff bit into 49 bits,
 * and sent three times for a bit-by-bit 2-of-3 majority vote. One word is
 * 49 tones = 392 ms.
 *
 * Push SSB audio (a multiple of 125 Hz: 8000, 12000, 16000 or 24000, signed
 * 16-bit mono); read the heard-stations list, the counts and the last word.
 * Receive only: nothing here transmits. Tested on synthetic audio only
 * (never a real ALE station). Integers and pointers only; one task. */
#ifndef SHACKBOX_ALE_H
#define SHACKBOX_ALE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ALE word-type preamble codes (FED-STD-1045A / NTIA 96-327). */
#define SBX_ALE_DATA 0
#define SBX_ALE_THRU 1
#define SBX_ALE_TO   2
#define SBX_ALE_TWAS 3
#define SBX_ALE_FROM 4
#define SBX_ALE_TIS  5
#define SBX_ALE_CMD  6
#define SBX_ALE_REP  7

struct sbx_ale_heard {
    uint8_t kind;          /* word type that carried the address (SBX_ALE_*) */
    uint8_t sounding;      /* 1: identified with no call to anyone */
    uint8_t quality;       /* 0..31, higher is a cleaner copy */
    uint8_t reserved;
    uint16_t count;        /* times this address was heard */
    uint16_t reserved2;
    uint32_t last_seconds; /* seconds since rx_init when last heard */
};

/* The ALE state lives in memory the caller lends, not a static:
 * sbx_ale_work_init(mem, sbx_ale_work_size()) before the calls below,
 * sbx_ale_work_done() before freeing it. With no area lent every call does
 * nothing; the type-name helper works either way. */
uint32_t sbx_ale_work_size(void);                /* bytes; any alignment */
int  sbx_ale_work_init(void *mem, uint32_t len); /* 0; -1 NULL, -2 small, -3 already lent */
void sbx_ale_work_done(void);

int  sbx_ale_rx_init(int rate_hz);               /* 0, or -1; forgets everything */
void sbx_ale_rx_push(const int16_t *x, int n);
void sbx_ale_flush(void);                        /* flush the last section now */

uint32_t sbx_ale_words(void);                    /* words decoded */
uint32_t sbx_ale_soundings(void);
uint32_t sbx_ale_sections(void);
uint32_t sbx_ale_seconds(void);                  /* audio processed */

int  sbx_ale_heard_count(void);
/* station i into *out, its call NUL-terminated (cut to cap - 1) into call;
 * 1, or 0 when there is no such station */
int  sbx_ale_heard_get(int i, struct sbx_ale_heard *out, char *call, int cap);
/* the last decoded word: its type (SBX_ALE_*) into *kind, its three
 * characters into chars[3]; 1, or 0 when nothing has decoded */
int  sbx_ale_last_word(int *kind, char *chars);
int  sbx_ale_type_name(int kind, char *out, int cap); /* length */

#ifdef __cplusplus
}
#endif
#endif
