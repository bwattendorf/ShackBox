/* APRS for ShackBox, in Rust (shackbox-modes, crates/shackbox-ffi).
 *
 * The first five functions have the shapes of struct dv_mode
 * (src/modes/modes.h), so c/aprs_mode.c makes a mode of them. The rest is
 * for the APRS screens. Call everything from the task that runs the modes,
 * never from an interrupt.
 *
 * Rates are Open705's link rates: the discriminator at 24 kHz, 5 units a
 * Hz (LINK_RATE, LINK_DISC_PER_HZ); the transmitter's frequency at 24 kHz,
 * LINK_TX_PER (3) samples per 8 kHz mic sample, full scale 4000 Hz
 * (LINK_DEV_FULL).
 *
 * No function passes a float or double by value: the library is built
 * hard-float and Open705 calls with the soft-float convention; with
 * integers and pointers only, the two agree. */
#ifndef SHACKBOX_APRS_H
#define SHACKBOX_APRS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- struct dv_mode ---- */
void sbx_aprs_rx_start(void);
void sbx_aprs_rx_samples(const int16_t *x, int n);
void sbx_aprs_tx_start(void);
/* 0 once the queued frame and its tail are sent: drop the transmitter */
int  sbx_aprs_tx_sample(int16_t mic, int16_t out[3]);
void sbx_aprs_tx_stop(void);

/* ---- station setup and sending ---- */
int  sbx_aprs_set_call(const char *call);          /* "W1BAW-9"; 0 or -1 */
int  sbx_aprs_set_path(const char *path);          /* "WIDE1-1,WIDE2-1"; 0 or -1 */
void sbx_aprs_set_deviation(int hz);               /* tone peak deviation, default 3000 */
void sbx_aprs_set_txdelay(int flags);              /* default 30 flags = 200 ms */
/* Queue a beacon; position in millionths of a degree, north and east
 * positive. Symbol '/' '>' car, '/' 'R' RV. 0 or -1 (busy, bad input) */
int  sbx_aprs_send_position(int32_t lat_udeg, int32_t lon_udeg, char table,
                             char code, const char *comment);
/* Queue a message; returns its number (1..999) or -1 */
int  sbx_aprs_send_message(const char *to, const char *text);
/* Queue an info field (e.g. from sbx_aprs_msg_tick) as a UI frame from your
 * call over your path. 0 or -1 (busy, empty, over 256 bytes) */
int  sbx_aprs_send_info(const uint8_t *info, int len);
/* 1 while a frame waits or goes out: key the transmitter */
int  sbx_aprs_tx_pending(void);

/* ---- what was heard ---- */
typedef void (*sbx_aprs_frame_cb)(const char *tnc2, int len);
void sbx_aprs_on_frame(sbx_aprs_frame_cb cb);     /* TNC2 text of each good frame */

typedef struct {
    char     name[10];          /* "W1BAW-9" or an object's name */
    double   lat, lon;          /* degrees, north and east positive */
    char     symbol_table, symbol_code;
    int16_t  course;            /* degrees, -1 unknown */
    float    speed_knots;       /* -1 unknown */
    float    altitude_ft;       /* NaN unknown */
    uint32_t heard;             /* sbx_aprs_seconds() when last heard */
    uint32_t packets;
    uint8_t  is_object;
} sbx_aprs_station;

int      sbx_aprs_station_count(void);
int      sbx_aprs_station_get(int i, sbx_aprs_station *out);  /* 0 or -1 */
/* The comment of the i-th station (printable ASCII, up to 40 bytes, not NUL-terminated),
 * cut to cap. Returns the length, or -1 for a bad index. */
int sbx_aprs_station_comment(int i, char *out, uint32_t cap);
/* A station by a position it gave outside APRS (D-STAR's D-PRS): degrees x
 * 10^6, the symbol's table and code, heard @age_s seconds ago. 0; -1 not a
 * place, or newer news is there. */
int sbx_aprs_station_place(const char *name, int32_t lat_udeg, int32_t lon_udeg, char table, char code, uint32_t age_s);
void     sbx_aprs_stations_clear(void);
uint32_t sbx_aprs_seconds(void);
uint32_t sbx_aprs_frames_ok(void);

#ifdef __cplusplus
}
#endif
#endif
