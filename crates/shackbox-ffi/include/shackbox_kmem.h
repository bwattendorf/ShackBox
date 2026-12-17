/* CW keyer memories for ShackBox's contest mode (shackbox-modes,
 * crates/kmem and crates/shackbox-ffi/src/kmem_if.rs).
 *
 * Eight message templates (64 bytes each) with fields filled in from the
 * contact: {MYCALL} {CALL} {RST} {NR} {EXCH} {NAME} {CLASS} {SECT}
 * {GRID}; cut numbers for {RST} and {NR}. The result is text for
 * sbx_cw_send: this keys nothing itself; the CW keyer's transmit path
 * (switch, power cap, watchdog) decides. An empty field, an unknown field
 * or a character the keyer cannot send gives an error, never half a
 * message. Tested on the PC only. Integers and pointers only; one task. */
#ifndef SHACKBOX_KMEM_H
#define SHACKBOX_KMEM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sbx_kmem_ctx {
    const char *mycall, *call, *rst;
    uint32_t serial;
    const char *exch, *name, *class_, *section, *grid;   /* any may be NULL */
};

#define SBX_KMEM_CUT_NONE 0
#define SBX_KMEM_CUT_TN   1   /* 0 as T, 9 as N */
#define SBX_KMEM_CUT_ALL  2   /* 1..9, 0 as A U V 4 E 6 B D N T */

void sbx_kmem_defaults(void);
/* 0, or -1 unknown field, -2 brace, -5 too long / no such memory. */
int  sbx_kmem_set(int i, const char *text);
int  sbx_kmem_get(int i, char *out, int cap);
/* Length, or -1 unknown field, -2 brace, -3 empty field, -4 not
 * sendable, -5 too long. */
int  sbx_kmem_expand(int i, const struct sbx_kmem_ctx *ctx, int cut, char *out, int cap);

#ifdef __cplusplus
}
#endif

#endif
