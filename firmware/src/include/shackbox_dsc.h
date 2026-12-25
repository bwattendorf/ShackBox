/* Marine Digital Selective Calling (DSC) receive, ITU-R M.493. Receive
 * only: nothing here transmits. The state lives in memory the caller lends
 * while the DSC page is open. One task. Integers and pointers only. */
#ifndef SHACKBOX_DSC_H
#define SHACKBOX_DSC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Channel for sbx_dsc_rx_init. */
#define SBX_DSC_MF  0  /* MF/HF, 100 Bd, 170 Hz shift */
#define SBX_DSC_VHF 1  /* VHF channel 70, 1200 Bd, 1300/2100 Hz */

/* No valid telecommand/category/nature is 255. */
#define SBX_DSC_NONE 255

/* Longest raw message kept (must match the Rust MESSAGE_MAX). */
#define SBX_DSC_MESSAGE_MAX 16

/* A finished call (error check passed). Digit arrays hold values 0..=9. */
struct sbx_dsc_call {
    uint8_t format;       /* 112 distress, 116 all ships, 114 group,
                             102 area, 120 individual, 123 individual auto */
    uint8_t category;     /* 100/106/108/110/112, or 255 */
    uint8_t has_address;  /* 1 if address[] is valid */
    uint8_t address[9];   /* called MMSI, nine digits */
    uint8_t has_self_id;  /* 1 if self_id[] is valid */
    uint8_t self_id[9];   /* sender MMSI, nine digits */
    uint8_t nature;       /* distress: nature of distress, or 255 */
    uint8_t position;     /* 1 valid, 2 "no position sent", 0 none */
    uint8_t quadrant;     /* 0 NE, 1 NW, 2 SE, 3 SW */
    uint8_t lat_deg;
    uint8_t lat_min;
    uint16_t lon_deg;
    uint8_t lon_min;
    uint8_t have_time;    /* 1 valid, 2 "no time sent", 0 none */
    uint8_t hour;
    uint8_t minute;
    uint8_t telecommand1; /* or 255 */
    uint8_t telecommand2; /* or 255 */
    uint8_t eos;          /* 117 RQ, 122 BQ, 127 EOS */
    uint8_t ecc_ok;       /* 1: error check passed */
    uint8_t repaired;     /* body characters repaired from the RX copy */
    uint8_t lost;         /* body characters lost (both copies mutilated) */
    uint8_t message_len;
    uint8_t message[SBX_DSC_MESSAGE_MAX];
    uint8_t area[5];      /* geographic-area characters, else zero */
    uint32_t seq;         /* counts calls since rx_init */
};

/* Bytes sbx_dsc_work_init needs for the state (any alignment). */
uint32_t sbx_dsc_work_size(void);

/* Lend mem (len bytes) for the DSC state. 0; -1 NULL, -2 too small,
 * -3 an area is lent already. */
int sbx_dsc_work_init(void *mem, uint32_t len);

/* Take the work area back; later calls do nothing until the next init. */
void sbx_dsc_work_done(void);

/* Start/restart the receiver. channel SBX_DSC_MF or SBX_DSC_VHF;
 * rate_hz 8000/12000/16000; center_hz the audio frequency half-way
 * between the tones (1700 for standard DSC). 0, or -1. */
int sbx_dsc_rx_init(int channel, int rate_hz, int center_hz);

/* Audio in (n samples at x). */
void sbx_dsc_rx_push(const int16_t *x, int n);

/* Take the oldest waiting call into out; 1 if one was copied, 0 if none. */
int sbx_dsc_rx_poll(struct sbx_dsc_call *out);

/* Bit 0: in step with a DSC grid. 0 before rx_init. */
int sbx_dsc_rx_state(void);

/* AFC correction, Hz (positive: signal higher than the centre). */
int sbx_dsc_rx_afc(void);

/* Phasing locks since rx_init. */
int sbx_dsc_rx_syncs(void);

/* Calls decoded (error check passed) since rx_init. */
int sbx_dsc_rx_calls(void);

#ifdef __cplusplus
}
#endif

#endif
