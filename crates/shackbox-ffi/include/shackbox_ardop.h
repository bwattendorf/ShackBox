/* ARDOP ARQ for ShackBox (shackbox-modes, crates/ardop and
 * crates/shackbox-ffi/src/ardop_if.rs).
 *
 * One ARQ session at a time: connect to or be called by another ARDOP
 * station, then send and receive data with automatic repeats and speed
 * changes. 4FSK, 4PSK, 8PSK and 16QAM frames at 200, 500, 1000 and 2000 Hz
 * bandwidth (600 baud FM frames are not supported).
 *
 * Audio is 12 kHz both ways, centred on 1500 Hz: feed the SSB receiver's
 * audio to sbx_ardop_rx_push(); when sbx_ardop_tx_poll() returns 1, key the
 * transmitter, send the samples from sbx_ardop_tx_audio() through the SSB
 * audio transmit path, unkey, then call sbx_ardop_tx_done(). Nothing here
 * keys a radio. Times are a free-running millisecond clock.
 *
 * Tested only against itself on a PC: never against another ARDOP program
 * or station, and not on a radio. The Reed-Solomon conventions are
 * assumed (see crates/ardop/src/rs.rs), so even matching frames may not
 * decode at another station. Integers and pointers only; one task. */
#ifndef SHACKBOX_ARDOP_H
#define SHACKBOX_ARDOP_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    SBX_ARDOP_ST_DISC = 0,
    SBX_ARDOP_ST_CONREQ = 1,       /* calling */
    SBX_ARDOP_ST_ISS_CONACK = 2,
    SBX_ARDOP_ST_IRS_CONACK = 3,   /* being called */
    SBX_ARDOP_ST_ISS = 4,          /* connected, sending data */
    SBX_ARDOP_ST_IDLE = 5,         /* connected, sending side, nothing to send */
    SBX_ARDOP_ST_IRS = 6,          /* connected, receiving */
    SBX_ARDOP_ST_IRS_TO_ISS = 7,   /* receiving side asking to send */
    SBX_ARDOP_ST_DISCONNECTING = 8
};

enum {
    SBX_ARDOP_EV_NONE = 0,
    SBX_ARDOP_EV_CONNECTED = 1,
    SBX_ARDOP_EV_CONNECT_FAILED = 2,
    SBX_ARDOP_EV_REJECTED = 3,
    SBX_ARDOP_EV_DISCONNECTED = 4,
    SBX_ARDOP_EV_TIMED_OUT = 5,
    SBX_ARDOP_EV_NOW_ISS = 6,
    SBX_ARDOP_EV_NOW_IRS = 7
};

int  sbx_ardop_init(const char *mycall, int bandwidth_hz, int forced); /* 200/500/1000/2000; 0, or -1 */
void sbx_ardop_listen(int on);                  /* answer calls (on after init) */
void sbx_ardop_timeout(int seconds);            /* 10..600, default 120 */
void sbx_ardop_leader(int ms);                  /* 120..2000, default 240 */

int  sbx_ardop_connect(const char *target, uint32_t now_ms); /* 0, or -1 */
void sbx_ardop_disconnect(uint32_t now_ms);
void sbx_ardop_abort(void);

int  sbx_ardop_send(const uint8_t *data, int n); /* bytes taken (queue 4096) */
int  sbx_ardop_read(uint8_t *out, int max);      /* bytes received */
int  sbx_ardop_tx_pending(void);                 /* bytes not yet acknowledged */

int  sbx_ardop_state(void);                      /* SBX_ARDOP_ST_*, -1 before init */
int  sbx_ardop_event(void);                      /* next SBX_ARDOP_EV_*, 0 if none */
int  sbx_ardop_remote(char *out, int max);       /* other station's call; length */
int  sbx_ardop_bandwidth(void);                  /* Hz */
int  sbx_ardop_mode(void);                       /* ARDOP data frame type in use */
int  sbx_ardop_speed(void);                      /* bits a second on the air of the data frames in use, 0 none */

void sbx_ardop_rx_push(const int16_t *x, int n, uint32_t now_ms); /* 12 kHz audio */
int  sbx_ardop_rx_frames(void);                  /* frames heard since init */
void sbx_ardop_rx_last(int *frame_type, int *quality, int *snr_db, int *offset_dhz);

int  sbx_ardop_tx_poll(uint32_t now_ms);         /* 1: a frame is ready, key and send it */
int  sbx_ardop_tx_audio(int16_t *out, int n);    /* 12 kHz samples; < n at the end */
int  sbx_ardop_tx_samples(void);                 /* length of the frame being sent */
void sbx_ardop_tx_done(uint32_t now_ms);         /* unkeyed: listen again */

#ifdef __cplusplus
}
#endif
#endif
