/* XARA modem for ShackBox (shackbox-modes, crates/xara-phy, crates/xara-arq
 * and crates/shackbox-ffi/src/xara_if.rs): a VARA-compatible ARQ session
 * as a byte link, ported from XARA (x0rro, MIT; see docs/XARA_PORT.md).
 *
 * One session at a time. HF: 500, 2300 or 2750 Hz bandwidth; audio is
 * 12 kHz both ways: feed the SSB receiver's audio to sbx_xara_hf_process()
 * and send what it returns through the SSB audio transmit path while
 * sbx_xara_ptt() is 1. FM: narrow or wide; sbx_xara_fm_process() takes
 * the 24 kHz discriminator (5 units a Hz) and returns 24 kHz frequency
 * (Q15 of 4000 Hz) for Open705's dv_mode paths. The samples are the
 * clock: call the process function all the time the mode is on, keyed or
 * not, with blocks of any length.
 *
 * Nothing here keys a radio: sbx_xara_ptt() says when the modem wants to
 * transmit, and the firmware decides (transmit switch, power cap, SWR
 * trip, watchdog). VARA's paid (registered) speed levels are not ported:
 * HF stays at levels 1-4, FM at 1-2.
 *
 * XARA allocates memory: on the PC one modem's high-water mark is about
 * 1.6 MB on HF 2300/2750, 3.0 MB on HF 500 and 7.2 MB on FM.
 * On the radio, lend it a heap first with sbx_xara_heap() or
 * sbx_xara_heap2() (at least sbx_xara_heap_min() bytes, now 2 MiB, for
 * good); sbx_xara_init() refuses a mode that needs more than was lent
 * (sbx_xara_heap_need(mode): 2 MiB for HF 2300/2750, 3.5 MiB for HF 500,
 * 7.5 MiB for FM). Running out of it stops the library (the panic
 * handler). On
 * a PC the system heap is used. See docs/XARA_PORT.md before wiring this
 * into the firmware.
 *
 * Tested only on a PC, against itself (two modems joined by audio) and
 * against XARA's own test vectors. Never tried against VARA or a Winlink
 * gateway, and not on a radio. Integers and pointers only; one task. */
#ifndef SHACKBOX_XARA_H
#define SHACKBOX_XARA_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    SBX_XARA_FM_NARROW = 1,        /* modes besides 500/2300/2750 (HF Hz) */
    SBX_XARA_FM_WIDE = 2
};

enum {
    SBX_XARA_ST_LISTEN = 0,
    SBX_XARA_ST_CONNECTING = 1,    /* calling or being called */
    SBX_XARA_ST_CONNECTED = 2,
    SBX_XARA_ST_CLOSING = 3
};

enum {
    SBX_XARA_EV_NONE = 0,
    SBX_XARA_EV_CONNECTED = 1,
    SBX_XARA_EV_DISCONNECTED = 2,
    SBX_XARA_EV_CONNECT_FAILED = 3,
    SBX_XARA_EV_TIMED_OUT = 4,
    SBX_XARA_EV_PTT_ON = 5,
    SBX_XARA_EV_PTT_OFF = 6
};

int      sbx_xara_heap(void *mem, uint32_t len);   /* radio: lend the heap once; 0 or -1 */
/* Or two spans that need not touch (e.g. the upload staging area and the
 * FPGA image buffer): together at least sbx_xara_heap_min(), not
 * overlapping; mem2 NULL with len2 0 for one. One allocation must fit in
 * one span. 0 or -1. */
int      sbx_xara_heap2(void *mem, uint32_t len, void *mem2, uint32_t len2);
/* Then more RAM elsewhere, one span at a time (XARA.BIN lends several
 * pieces), up to four spans in all; each at least 4096 bytes, not
 * overlapping one lent. sbx_xara_init() checks the total against
 * sbx_xara_heap_need(mode). 0 or -1. */
int      sbx_xara_heap_add(void *mem, uint32_t len);
uint32_t sbx_xara_heap_min(void);
uint32_t sbx_xara_heap_need(int mode);             /* bytes sbx_xara_init(mode) needs lent; 0 bad mode */
uint32_t sbx_xara_heap_used(uint32_t *peak);       /* 0 on a PC */

int  sbx_xara_init(const char *mycall, int mode);  /* 500/2300/2750 or SBX_XARA_FM_*; 0 or -1 */
void sbx_xara_stop(void);                          /* frees the session */
void sbx_xara_listen(int on);                      /* answer calls (on after init) */

int  sbx_xara_connect(const char *target);         /* 0, or -1 */
void sbx_xara_disconnect(void);
void sbx_xara_abort(void);

int  sbx_xara_send(const uint8_t *data, int n);    /* bytes taken */
int  sbx_xara_read(uint8_t *out, int max);         /* bytes received */
int  sbx_xara_tx_pending(void);                    /* bytes not yet acknowledged */

int  sbx_xara_state(void);                         /* SBX_XARA_ST_*, -1 before init */
int  sbx_xara_event(void);                         /* next SBX_XARA_EV_*, 0 if none */
int  sbx_xara_remote(char *out, int max);          /* other station's call; length */
int  sbx_xara_level(void);                         /* speed level in use */
int  sbx_xara_snr_db10(void);                      /* last S/N report, 0.1 dB */
uint32_t sbx_xara_rx_frames(void);                 /* data frames decoded */

int  sbx_xara_ptt(void);                           /* 1: the modem wants to transmit */
int  sbx_xara_hf_process(const int16_t *rx, int16_t *tx, int n);   /* 12 kHz; 0 or -1 */
int  sbx_xara_fm_process(const int16_t *disc, int16_t *freq, int n); /* 24 kHz; 0 or -1 */
void sbx_xara_fm_deviation(int hz);                /* 500..3800, default 3000 */

#ifdef __cplusplus
}
#endif
#endif
