/* Shared text macros for ShackBox's keyboard modes: RTTY, PSK31/63/125,
 * CW, Feld Hell and Olivia (shackbox-modes, crates/macros and
 * crates/shackbox-ffi/src/macro_if.rs).
 *
 * Eight macros a mode with tokens filled in from the station and contact:
 *   <MYCALL> <MYNAME> <QTH> <GRID>   your call, name, location, grid
 *   <CALL> <NAME> <RST>              their call and name, the report you give
 *   <SERIAL>                         contest serial, at least 3 digits
 *   <UTC> <DATE>                     HHMM and YYYY-MM-DD, UTC
 *   <NL>                             line break (not in CW or Hell)
 * any case; << and >> for a literal < and >; in CW the prosigns <AR> <SK>
 * <BT> <KN> <BK> <AS> <SOS> pass through. Each mode has its character set
 * (what Baudot, the Morse table, the Hell font can send) and a length
 * limit (sbx_macro_max_len). The file (\SHACKBOX\CONFIG\MACROS.TXT is the
 * planned name) is one MODE;SLOT;LABEL;TEXT line a macro, slot 1..8.
 *
 * TEXT ONLY: nothing here keys the radio or calls a mode. Pass the result
 * to the mode's own send call (sbx_rtty_tx_send, sbx_psk_tx_send, sbx_cw_send,
 * sbx_hell_tx_send, sbx_olivia_tx_send), whose transmit switch, power cap
 * and watchdog decide. Tested on the PC only. Integers and pointers only;
 * one task.
 *
 * MEMORY THE CALLER LENDS: the macros live in a "work" area the caller
 * gives (sbx_macro_work_size() bytes, about 6.8 kB, any alignment; from
 * its heap while a page with macro keys is open, say), not in this
 * library's static. sbx_macro_work_init makes the shipped macros there (0,
 * -1 mem NULL, -2 len short); load the file over them with
 * sbx_macro_load_in; sbx_macro_work_done before freeing it. Every *_in call
 * names the work; a work not made by init, or after done, is refused with
 * SBX_MACRO_E_WORK (expand's out is "" then). */
#ifndef SHACKBOX_MACRO_H
#define SHACKBOX_MACRO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_MACRO_RTTY   0
#define SBX_MACRO_PSK    1   /* PSK31, PSK63 and PSK125 share one set */
#define SBX_MACRO_CW     2
#define SBX_MACRO_HELL   3
#define SBX_MACRO_OLIVIA 4
#define SBX_MACRO_SLOTS  8
#define SBX_MACRO_LABEL_MAX 8
#define SBX_MACRO_TEXT_MAX  160

/* Results (negative). `at`, where asked for, gets the byte offset in the
 * template (or -1). */
#define SBX_MACRO_E_TOKEN    (-1)   /* <...> names no token */
#define SBX_MACRO_E_BRACKET  (-2)   /* < without >, or a lone > */
#define SBX_MACRO_E_EMPTY    (-3)   /* a token it uses has no value */
#define SBX_MACRO_E_SEND     (-4)   /* a character the mode cannot send */
#define SBX_MACRO_E_LONG     (-5)   /* over the mode's limit or the buffer */
#define SBX_MACRO_E_RANGE    (-6)   /* no such mode or slot */
#define SBX_MACRO_E_LABEL    (-7)   /* label over 8, not printable, or ';' */
#define SBX_MACRO_E_FIELDS   (-8)   /* file line: fewer than 4 fields */
#define SBX_MACRO_E_MODE     (-9)   /* file line: not a mode name */
#define SBX_MACRO_E_DUP      (-10)  /* file line: mode and slot again */
#define SBX_MACRO_E_UNSET    (-11)  /* the slot is empty */
#define SBX_MACRO_E_WORK     (-12)  /* not a work made by sbx_macro_work_init */

struct sbx_macro_ctx {
    const char *mycall, *myname, *qth, *grid;   /* any may be NULL */
    const char *call, *name, *rst;
    uint32_t serial;                            /* 0: none */
    uint16_t year;                              /* 0: no clock */
    uint8_t month, day, hour, minute;           /* UTC */
};

struct sbx_macro_bad {
    int line;   /* from 1 */
    int code;   /* SBX_MACRO_E_* */
    int at;     /* offset in the line's TEXT, or -1 */
};

uint32_t sbx_macro_work_size(void);
int  sbx_macro_work_init(void *mem, uint32_t len);
void sbx_macro_work_done(void *work);
int  sbx_macro_defaults_in(void *work);
int  sbx_macro_max_len(int mode);
/* Over the defaults; returns lines applied, *n_bad = lines refused. */
int  sbx_macro_load_in(void *work, const char *file, int len, struct sbx_macro_bad *bad, int cap, int *n_bad);
int  sbx_macro_file_max(void);
int  sbx_macro_save_in(void *work, char *out, int cap);
int  sbx_macro_get_in(void *work, int mode, int slot, char *label, int label_cap, char *text, int text_cap);
int  sbx_macro_set_in(void *work, int mode, int slot, const char *label, const char *text, int *at);
int  sbx_macro_check(int mode, const char *text, int *at);
/* Length of the NUL-terminated text, or SBX_MACRO_E_*; out is "" on error. */
int  sbx_macro_expand_in(void *work, int mode, int slot, const struct sbx_macro_ctx *ctx, char *out, int cap, int *at);
int  sbx_macro_expand_text(int mode, const char *text, const struct sbx_macro_ctx *ctx, char *out, int cap, int *at);

#ifdef __cplusplus
}
#endif

#endif
