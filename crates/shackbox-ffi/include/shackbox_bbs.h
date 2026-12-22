/* Personal packet BBS for ShackBox, in Rust (shackbox-modes, crates/bbs and
 * crates/shackbox-ffi/src/bbs_if.rs). It runs on the AX.25 link
 * (shackbox_ax25.h): the link's callsign is the BBS's, set it first. Call
 * from the task that runs the modes, never from an interrupt.
 *
 * Built-in safety: it answers connections only while the dial frequency is
 * inside the allowed list (default: 6 m and up; unknown frequency counts as
 * not allowed), drops a caller if the radio moves out of it, and sends a
 * station ID at the end of each contact and at least every 9 minutes while
 * transmitting. Adding HF ranges is the operator's responsibility: read the
 * rules for your licence and country first. */
#ifndef SHACKBOX_BBS_H
#define SHACKBOX_BBS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int  sbx_bbs_enable(const char *owner);       /* owner "W1BAW" reads all mail; 0 or -1 */
void sbx_bbs_disable(void);
void sbx_bbs_set_frequency(uint32_t hz);      /* dial frequency; 0 = unknown = not allowed */
void sbx_bbs_allow_clear(void);               /* nothing allowed until added */
int  sbx_bbs_allow_add(uint32_t low_hz, uint32_t high_hz);   /* 0 or -1 */
int  sbx_bbs_allow_hf_automatic(void);   /* add the HF segments 97.221(b) names (docs/PART97.md); off by default; 0 or -1 */
int  sbx_bbs_busy(void);                      /* callers connected (0 or 1; up to 4 on the switch) */
int  sbx_bbs_use_switch(int on);              /* serve callers on shackbox_axsw.h's four links, one session each (lend the switch its work area first); only while the BBS is off; 0 or -1 */
int  sbx_bbs_allowed(void);                   /* the frequency is allowed */
void sbx_bbs_poll(int dt_ms);                 /* every 100 ms or so */

/* ---- message storage (the SD card). Without it, 16 messages are kept in
 * RAM and lost at power-off. ---- */
typedef struct {
    uint16_t number;        /* set by add */
    uint8_t  read;
    char     from[10];      /* NUL-terminated */
    char     to[10];        /* base call, no SSID */
    char     subject[41];
    char     body[513];     /* lines end in CR (0x0D) */
} sbx_bbs_msg;

typedef struct {
    void *ctx;
    int (*count)(void *ctx);                           /* messages held */
    int (*load)(void *ctx, int i, sbx_bbs_msg *out);  /* message i, oldest first; 0 = ok */
    int (*add)(void *ctx, sbx_bbs_msg *m);            /* store it, set m->number; 0 = ok */
    int (*remove)(void *ctx, int i);                   /* 0 = ok */
    int (*set_read)(void *ctx, int i);                 /* 0 = ok */
} sbx_bbs_store_ops;

int  sbx_bbs_set_store(const sbx_bbs_store_ops *ops);   /* NULL: back to RAM; 0 or -1 */

#ifdef __cplusplus
}
#endif
#endif
